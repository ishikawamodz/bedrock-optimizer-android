/*
 * Copyright 2026 ishikawamodz
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define BO_EXPORT __attribute__((visibility("default")))

enum {
    BO_BRIDGE_STATE_PREBIND = 0,
    BO_BRIDGE_STATE_BOUND_MIMALLOC = 1,
    BO_BRIDGE_STATE_PASSTHROUGH_LIBC = 2
};

typedef void* (*bo_malloc_fn)(size_t);
typedef int (*bo_posix_memalign_fn)(void**, size_t, size_t);
typedef void (*bo_free_fn)(void*);

_Static_assert(sizeof(void*) == sizeof(bo_malloc_fn), "POSIX dlsym pointer size");
_Static_assert(sizeof(void*) == sizeof(bo_posix_memalign_fn), "POSIX dlsym pointer size");
_Static_assert(sizeof(void*) == sizeof(bo_free_fn), "POSIX dlsym pointer size");

/* 8 KB lock-free atomic Bloom filter (65,536 bits). */
#define BO_BLOOM_WORDS 1024u
#define BO_BLOOM_BITS (BO_BLOOM_WORDS * 64u)
#define BO_BLOOM_MASK (BO_BLOOM_BITS - 1u)

#define BO_HT_EMPTY ((uintptr_t)0u)
#define BO_HT_TOMBSTONE ((uintptr_t)1u)
#define BO_HT_INITIAL_CAP 1024u

static _Atomic int g_state = BO_BRIDGE_STATE_PREBIND;
static _Atomic size_t g_prebind_live_count = 0u;
static _Atomic uint64_t g_bloom[BO_BLOOM_WORDS];

_Static_assert(sizeof(g_bloom) == 8192u, "Bloom filter must be exactly 8 KB");

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static bo_malloc_fn g_mr_malloc = NULL;
static bo_posix_memalign_fn g_mr_posix_memalign = NULL;
static bo_free_fn g_mr_free = NULL;

static uintptr_t* g_ht_entries = NULL;
static size_t g_ht_cap = 0u;
static size_t g_ht_count = 0u;
static size_t g_ht_tombstones = 0u;

static uint64_t mix_ptr(uintptr_t ptr) {
    uint64_t h = (uint64_t)ptr;
    h ^= h >> 33;
    h *= UINT64_C(0xff51afd7ed558ccd);
    h ^= h >> 33;
    h *= UINT64_C(0xc4ceb9fe1a85ec53);
    h ^= h >> 33;
    return h;
}

static void bloom_add(uintptr_t ptr) {
    uint64_t h = mix_ptr(ptr);
    uint32_t b0 = (uint32_t)(h & BO_BLOOM_MASK);
    uint32_t b1 = (uint32_t)((h >> 16) & BO_BLOOM_MASK);
    uint32_t b2 = (uint32_t)((h >> 32) & BO_BLOOM_MASK);

    atomic_fetch_or_explicit(&g_bloom[b0 >> 6], UINT64_C(1) << (b0 & 63u), memory_order_release);
    atomic_fetch_or_explicit(&g_bloom[b1 >> 6], UINT64_C(1) << (b1 & 63u), memory_order_release);
    atomic_fetch_or_explicit(&g_bloom[b2 >> 6], UINT64_C(1) << (b2 & 63u), memory_order_release);
}

static bool bloom_might_contain(uintptr_t ptr) {
    uint64_t h = mix_ptr(ptr);
    uint32_t b0 = (uint32_t)(h & BO_BLOOM_MASK);
    if ((atomic_load_explicit(&g_bloom[b0 >> 6], memory_order_acquire) &
         (UINT64_C(1) << (b0 & 63u))) == 0u) {
        return false;
    }
    uint32_t b1 = (uint32_t)((h >> 16) & BO_BLOOM_MASK);
    if ((atomic_load_explicit(&g_bloom[b1 >> 6], memory_order_acquire) &
         (UINT64_C(1) << (b1 & 63u))) == 0u) {
        return false;
    }
    uint32_t b2 = (uint32_t)((h >> 32) & BO_BLOOM_MASK);
    return (atomic_load_explicit(&g_bloom[b2 >> 6], memory_order_acquire) &
            (UINT64_C(1) << (b2 & 63u))) != 0u;
}

/* Open-addressing hash set helpers (caller must hold g_lock). */
static bool ht_rehash(size_t new_cap) {
    uintptr_t* new_entries = (uintptr_t*)calloc(new_cap, sizeof(uintptr_t));
    if (new_entries == NULL) {
        return false;
    }
    size_t mask = new_cap - 1u;
    for (size_t i = 0u; i < g_ht_cap; ++i) {
        uintptr_t entry = g_ht_entries[i];
        if (entry == BO_HT_EMPTY || entry == BO_HT_TOMBSTONE) {
            continue;
        }
        size_t idx = (size_t)(mix_ptr(entry) & mask);
        while (new_entries[idx] != BO_HT_EMPTY) {
            idx = (idx + 1u) & mask;
        }
        new_entries[idx] = entry;
    }
    free(g_ht_entries);
    g_ht_entries = new_entries;
    g_ht_cap = new_cap;
    g_ht_tombstones = 0u;
    return true;
}

static bool ht_insert(uintptr_t key) {
    if (key == BO_HT_EMPTY || key == BO_HT_TOMBSTONE) {
        return false;
    }
    if (g_ht_cap == 0u) {
        if (!ht_rehash(BO_HT_INITIAL_CAP)) {
            return false;
        }
    } else if ((g_ht_count + g_ht_tombstones + 1u) * 10u >= g_ht_cap * 7u) {
        size_t new_cap = (g_ht_count * 4u < g_ht_cap) ? g_ht_cap : (g_ht_cap * 2u);
        if (new_cap < g_ht_cap || !ht_rehash(new_cap)) {
            return false;
        }
    }

    size_t mask = g_ht_cap - 1u;
    size_t idx = (size_t)(mix_ptr(key) & mask);
    size_t first_tombstone = g_ht_cap;

    for (size_t probes = 0u; probes < g_ht_cap; ++probes) {
        uintptr_t entry = g_ht_entries[idx];
        if (entry == key) {
            return false;
        }
        if (entry == BO_HT_TOMBSTONE) {
            if (first_tombstone == g_ht_cap) {
                first_tombstone = idx;
            }
        } else if (entry == BO_HT_EMPTY) {
            if (first_tombstone != g_ht_cap) {
                g_ht_entries[first_tombstone] = key;
                --g_ht_tombstones;
            } else {
                g_ht_entries[idx] = key;
            }
            ++g_ht_count;
            return true;
        }
        idx = (idx + 1u) & mask;
    }

    if (first_tombstone != g_ht_cap) {
        g_ht_entries[first_tombstone] = key;
        --g_ht_tombstones;
        ++g_ht_count;
        return true;
    }
    return false;
}

static bool ht_remove(uintptr_t key) {
    if (g_ht_entries == NULL || g_ht_cap == 0u || g_ht_count == 0u ||
        key == BO_HT_EMPTY || key == BO_HT_TOMBSTONE) {
        return false;
    }

    size_t mask = g_ht_cap - 1u;
    size_t idx = (size_t)(mix_ptr(key) & mask);

    for (size_t probes = 0u; probes < g_ht_cap; ++probes) {
        uintptr_t entry = g_ht_entries[idx];
        if (entry == BO_HT_EMPTY) {
            return false;
        }
        if (entry == key) {
            g_ht_entries[idx] = BO_HT_TOMBSTONE;
            --g_ht_count;
            ++g_ht_tombstones;
            return true;
        }
        idx = (idx + 1u) & mask;
    }
    return false;
}

static void ht_clear_and_free(void) {
    free(g_ht_entries);
    g_ht_entries = NULL;
    g_ht_cap = 0u;
    g_ht_count = 0u;
    g_ht_tombstones = 0u;
}

static size_t normalize_size(size_t size) {
    return (size == 0u) ? 1u : size;
}

static size_t normalize_alignment(size_t align) {
    const size_t min_align = sizeof(void*);
    if (align <= min_align) {
        return min_align;
    }
    if ((align & (align - 1u)) == 0u) {
        return align;
    }
    const size_t max_pow2 = ((size_t)1u) << (sizeof(size_t) * 8u - 1u);
    if (align >= max_pow2) {
        return max_pow2;
    }
    size_t pow2 = min_align;
    while (pow2 < align) {
        pow2 <<= 1u;
    }
    return pow2;
}

static void track_prebind_ptr(void* ptr) {
    pthread_mutex_lock(&g_lock);
    if (atomic_load_explicit(&g_state, memory_order_relaxed) != BO_BRIDGE_STATE_PASSTHROUGH_LIBC) {
        if (ht_insert((uintptr_t)ptr)) {
            bloom_add((uintptr_t)ptr);
            atomic_fetch_add_explicit(&g_prebind_live_count, 1u, memory_order_release);
        }
    }
    pthread_mutex_unlock(&g_lock);
}

static void* bridge_alloc(size_t size, size_t align, bool aligned) {
    size = normalize_size(size);
    if (aligned) {
        align = normalize_alignment(align);
    }

    int state = atomic_load_explicit(&g_state, memory_order_acquire);
    if (state == BO_BRIDGE_STATE_BOUND_MIMALLOC) {
        if (!aligned) {
            return g_mr_malloc(size);
        }
        void* ptr = NULL;
        if (g_mr_posix_memalign(&ptr, align, size) != 0) {
            return NULL;
        }
        return ptr;
    }

    void* ptr = NULL;
    if (!aligned) {
        ptr = malloc(size);
    } else if (posix_memalign(&ptr, align, size) != 0) {
        ptr = NULL;
    }

    if (ptr != NULL && state == BO_BRIDGE_STATE_PREBIND) {
        track_prebind_ptr(ptr);
    }
    return ptr;
}

static void* bridge_alloc_throw(size_t size, size_t align, bool aligned) {
    void* ptr = bridge_alloc(size, align, aligned);
    if (ptr == NULL) {
        abort();
    }
    return ptr;
}

static void bridge_free(void* ptr) {
    if (ptr == NULL) {
        return;
    }

    int state = atomic_load_explicit(&g_state, memory_order_acquire);
    if (state == BO_BRIDGE_STATE_BOUND_MIMALLOC) {
        if (atomic_load_explicit(&g_prebind_live_count, memory_order_acquire) == 0u ||
            !bloom_might_contain((uintptr_t)ptr)) {
            g_mr_free(ptr);
            return;
        }

        bool was_prebind = false;
        pthread_mutex_lock(&g_lock);
        if (ht_remove((uintptr_t)ptr)) {
            was_prebind = true;
            atomic_fetch_sub_explicit(&g_prebind_live_count, 1u, memory_order_release);
        }
        pthread_mutex_unlock(&g_lock);

        if (was_prebind) {
            free(ptr);
        } else {
            g_mr_free(ptr);
        }
        return;
    }

    if (state == BO_BRIDGE_STATE_PASSTHROUGH_LIBC) {
        free(ptr);
        return;
    }

    /* BO_BRIDGE_STATE_PREBIND */
    if (atomic_load_explicit(&g_prebind_live_count, memory_order_acquire) != 0u &&
        bloom_might_contain((uintptr_t)ptr)) {
        pthread_mutex_lock(&g_lock);
        if (ht_remove((uintptr_t)ptr)) {
            atomic_fetch_sub_explicit(&g_prebind_live_count, 1u, memory_order_release);
        }
        pthread_mutex_unlock(&g_lock);
    }
    free(ptr);
}

/* Bridge control API */
BO_EXPORT const char* bo_alloc_bridge_bind(const char* malloc_redirect_path) {
    pthread_mutex_lock(&g_lock);

    int current = atomic_load_explicit(&g_state, memory_order_relaxed);
    if (current == BO_BRIDGE_STATE_BOUND_MIMALLOC) {
        pthread_mutex_unlock(&g_lock);
        return NULL;
    }
    if (current == BO_BRIDGE_STATE_PASSTHROUGH_LIBC) {
        pthread_mutex_unlock(&g_lock);
        return "alloc bridge tracking already disabled";
    }

    void* handle = NULL;
    if (malloc_redirect_path != NULL && malloc_redirect_path[0] != '\0') {
        dlerror();
        handle = dlopen(malloc_redirect_path, RTLD_NOLOAD | RTLD_NOW);
    }
    if (handle == NULL) {
        dlerror();
        handle = dlopen("libMallocRedirect.so", RTLD_NOLOAD | RTLD_NOW);
    }
    if (handle == NULL) {
        pthread_mutex_unlock(&g_lock);
        return "libMallocRedirect.so is not loaded (RTLD_NOLOAD returned NULL)";
    }

    dlerror();
    void* sym_malloc = dlsym(handle, "malloc");
    void* sym_posix_memalign = dlsym(handle, "posix_memalign");
    void* sym_free = dlsym(handle, "free");

    if (sym_malloc == NULL || sym_posix_memalign == NULL || sym_free == NULL) {
        dlclose(handle);
        pthread_mutex_unlock(&g_lock);
        return "libMallocRedirect.so missing required malloc/posix_memalign/free symbol";
    }

    bo_malloc_fn mr_malloc = NULL;
    bo_posix_memalign_fn mr_posix_memalign = NULL;
    bo_free_fn mr_free = NULL;
    memcpy(&mr_malloc, &sym_malloc, sizeof(mr_malloc));
    memcpy(&mr_posix_memalign, &sym_posix_memalign, sizeof(mr_posix_memalign));
    memcpy(&mr_free, &sym_free, sizeof(mr_free));

    bo_malloc_fn libc_malloc = malloc;
    bo_free_fn libc_free = free;
    if (mr_malloc == libc_malloc || mr_free == libc_free) {
        dlclose(handle);
        pthread_mutex_unlock(&g_lock);
        return "libMallocRedirect.so symbols alias libc malloc/free";
    }

    /* Keep handle refcount pinned for process lifetime. */
    (void)handle;
    g_mr_malloc = mr_malloc;
    g_mr_posix_memalign = mr_posix_memalign;
    g_mr_free = mr_free;
    atomic_store_explicit(&g_state, BO_BRIDGE_STATE_BOUND_MIMALLOC, memory_order_release);

    pthread_mutex_unlock(&g_lock);
    return NULL;
}

BO_EXPORT void bo_alloc_bridge_disable_tracking(void) {
    pthread_mutex_lock(&g_lock);
    if (atomic_load_explicit(&g_state, memory_order_relaxed) == BO_BRIDGE_STATE_PREBIND) {
        atomic_store_explicit(&g_state, BO_BRIDGE_STATE_PASSTHROUGH_LIBC, memory_order_release);
        ht_clear_and_free();
        atomic_store_explicit(&g_prebind_live_count, 0u, memory_order_release);
    }
    pthread_mutex_unlock(&g_lock);
}

BO_EXPORT int bo_alloc_bridge_get_state(void) {
    return atomic_load_explicit(&g_state, memory_order_acquire);
}

/* 20 Itanium C++ ABI operator new / operator delete exports (LP64 AArch64). */
BO_EXPORT void* _Znwm(size_t size) {
    return bridge_alloc_throw(size, 0u, false);
}

BO_EXPORT void* _ZnwmRKSt9nothrow_t(size_t size, const void* nothrow) {
    (void)nothrow;
    return bridge_alloc(size, 0u, false);
}

BO_EXPORT void* _ZnwmSt11align_val_t(size_t size, size_t align) {
    return bridge_alloc_throw(size, align, true);
}

BO_EXPORT void* _ZnwmSt11align_val_tRKSt9nothrow_t(size_t size, size_t align, const void* nothrow) {
    (void)nothrow;
    return bridge_alloc(size, align, true);
}

BO_EXPORT void* _Znam(size_t size) {
    return bridge_alloc_throw(size, 0u, false);
}

BO_EXPORT void* _ZnamRKSt9nothrow_t(size_t size, const void* nothrow) {
    (void)nothrow;
    return bridge_alloc(size, 0u, false);
}

BO_EXPORT void* _ZnamSt11align_val_t(size_t size, size_t align) {
    return bridge_alloc_throw(size, align, true);
}

BO_EXPORT void* _ZnamSt11align_val_tRKSt9nothrow_t(size_t size, size_t align, const void* nothrow) {
    (void)nothrow;
    return bridge_alloc(size, align, true);
}

BO_EXPORT void _ZdlPv(void* ptr) {
    bridge_free(ptr);
}

BO_EXPORT void _ZdlPvRKSt9nothrow_t(void* ptr, const void* nothrow) {
    (void)nothrow;
    bridge_free(ptr);
}

BO_EXPORT void _ZdlPvm(void* ptr, size_t size) {
    (void)size;
    bridge_free(ptr);
}

BO_EXPORT void _ZdlPvSt11align_val_t(void* ptr, size_t align) {
    (void)align;
    bridge_free(ptr);
}

BO_EXPORT void _ZdlPvSt11align_val_tRKSt9nothrow_t(void* ptr, size_t align, const void* nothrow) {
    (void)align;
    (void)nothrow;
    bridge_free(ptr);
}

BO_EXPORT void _ZdlPvmSt11align_val_t(void* ptr, size_t size, size_t align) {
    (void)size;
    (void)align;
    bridge_free(ptr);
}

BO_EXPORT void _ZdaPv(void* ptr) {
    bridge_free(ptr);
}

BO_EXPORT void _ZdaPvRKSt9nothrow_t(void* ptr, const void* nothrow) {
    (void)nothrow;
    bridge_free(ptr);
}

BO_EXPORT void _ZdaPvm(void* ptr, size_t size) {
    (void)size;
    bridge_free(ptr);
}

BO_EXPORT void _ZdaPvSt11align_val_t(void* ptr, size_t align) {
    (void)align;
    bridge_free(ptr);
}

BO_EXPORT void _ZdaPvSt11align_val_tRKSt9nothrow_t(void* ptr, size_t align, const void* nothrow) {
    (void)align;
    (void)nothrow;
    bridge_free(ptr);
}

BO_EXPORT void _ZdaPvmSt11align_val_t(void* ptr, size_t size, size_t align) {
    (void)size;
    (void)align;
    bridge_free(ptr);
}
