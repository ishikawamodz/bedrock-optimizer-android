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
#include <jni.h>
#include <pthread.h>
#include <stddef.h>
#include <string.h>

typedef const char* (*bo_alloc_bridge_bind_fn)(const char*);
typedef void (*bo_alloc_bridge_disable_tracking_fn)(void);

_Static_assert(sizeof(void*) == sizeof(bo_alloc_bridge_bind_fn), "POSIX dlsym pointer size");
_Static_assert(sizeof(void*) == sizeof(bo_alloc_bridge_disable_tracking_fn), "POSIX dlsym pointer size");

static pthread_mutex_t g_alloc_bridge_lock = PTHREAD_MUTEX_INITIALIZER;
static void* g_alloc_bridge_handle = NULL;

static void* get_alloc_bridge_handle_locked(void) {
    if (g_alloc_bridge_handle != NULL) {
        return g_alloc_bridge_handle;
    }
    dlerror();
    void* handle = dlopen("libbo_alloc_bridge.so", RTLD_NOLOAD | RTLD_NOW);
    if (handle != NULL) {
        g_alloc_bridge_handle = handle;
    }
    return g_alloc_bridge_handle;
}

JNIEXPORT jstring JNICALL
Java_org_levimc_launcher_util_NativeBridgeHelper_nativeDlopenGlobal(
    JNIEnv* env,
    jclass clazz,
    jstring jpath) {
    (void)clazz;
    if (jpath == NULL) {
        return (*env)->NewStringUTF(env, "null path");
    }

    const char* path = (*env)->GetStringUTFChars(env, jpath, NULL);
    if (path == NULL) {
        return (*env)->NewStringUTF(env, "GetStringUTFChars failed");
    }

    dlerror();
    void* handle = dlopen(path, RTLD_NOW | RTLD_GLOBAL);

    jstring result = NULL;
    if (!handle) {
        const char* err = dlerror();
        result = (*env)->NewStringUTF(env, err ? err : "dlopen failed (unknown error)");
    }

    (*env)->ReleaseStringUTFChars(env, jpath, path);
    return result;
}

JNIEXPORT jstring JNICALL
Java_org_levimc_launcher_util_NativeBridgeHelper_nativeLoadAllocBridge(
    JNIEnv* env,
    jclass clazz,
    jstring jpath) {
    (void)clazz;
    if (jpath == NULL) {
        return (*env)->NewStringUTF(env, "null path");
    }

    const char* path = (*env)->GetStringUTFChars(env, jpath, NULL);
    if (path == NULL) {
        return (*env)->NewStringUTF(env, "GetStringUTFChars failed");
    }

    jstring result = NULL;
    pthread_mutex_lock(&g_alloc_bridge_lock);
    if (g_alloc_bridge_handle == NULL) {
        dlerror();
        void* handle = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
        if (handle != NULL) {
            g_alloc_bridge_handle = handle;
        } else {
            const char* err = dlerror();
            result = (*env)->NewStringUTF(env, err ? err : "dlopen libbo_alloc_bridge.so failed");
        }
    }
    pthread_mutex_unlock(&g_alloc_bridge_lock);

    (*env)->ReleaseStringUTFChars(env, jpath, path);
    return result;
}

JNIEXPORT jstring JNICALL
Java_org_levimc_launcher_util_NativeBridgeHelper_nativeBindAllocBridge(
    JNIEnv* env,
    jclass clazz,
    jstring jmallocRedirectPath) {
    (void)clazz;
    if (jmallocRedirectPath == NULL) {
        return (*env)->NewStringUTF(env, "null mallocRedirectPath");
    }

    const char* path = (*env)->GetStringUTFChars(env, jmallocRedirectPath, NULL);
    if (path == NULL) {
        return (*env)->NewStringUTF(env, "GetStringUTFChars failed");
    }

    pthread_mutex_lock(&g_alloc_bridge_lock);
    void* handle = get_alloc_bridge_handle_locked();
    pthread_mutex_unlock(&g_alloc_bridge_lock);

    jstring result = NULL;
    if (handle == NULL) {
        result = (*env)->NewStringUTF(env, "libbo_alloc_bridge.so is not loaded");
    } else {
        dlerror();
        void* sym = dlsym(handle, "bo_alloc_bridge_bind");
        if (sym == NULL) {
            const char* err = dlerror();
            result = (*env)->NewStringUTF(env, err ? err : "dlsym bo_alloc_bridge_bind failed");
        } else {
            bo_alloc_bridge_bind_fn bind_fn = NULL;
            memcpy(&bind_fn, &sym, sizeof(bind_fn));
            const char* bind_err = bind_fn(path);
            if (bind_err != NULL) {
                result = (*env)->NewStringUTF(env, bind_err);
            }
        }
    }

    (*env)->ReleaseStringUTFChars(env, jmallocRedirectPath, path);
    return result;
}

JNIEXPORT void JNICALL
Java_org_levimc_launcher_util_NativeBridgeHelper_nativeDisableAllocBridgeTracking(
    JNIEnv* env,
    jclass clazz) {
    (void)env;
    (void)clazz;

    pthread_mutex_lock(&g_alloc_bridge_lock);
    void* handle = get_alloc_bridge_handle_locked();
    pthread_mutex_unlock(&g_alloc_bridge_lock);

    if (handle == NULL) {
        return;
    }

    dlerror();
    void* sym = dlsym(handle, "bo_alloc_bridge_disable_tracking");
    if (sym == NULL) {
        return;
    }

    bo_alloc_bridge_disable_tracking_fn disable_fn = NULL;
    memcpy(&disable_fn, &sym, sizeof(disable_fn));
    disable_fn();
}
