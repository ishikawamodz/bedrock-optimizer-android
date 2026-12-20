#include "hooks/GraphicsHooks.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <dlfcn.h>
#include <sys/prctl.h>
#include <thread>
#include <unistd.h>

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan.h>

namespace bo {

namespace {

// ISO C++20 strict-aliasing / -Wpedantic-safe conversion between void* and function pointers.
template <typename Fn>
[[nodiscard]] pl::memory::FuncPtr toFuncPtr(Fn fn) noexcept {
    static_assert(sizeof(Fn) == sizeof(pl::memory::FuncPtr),
                  "Function pointer size must match void* on Android arm64-v8a");
    pl::memory::FuncPtr raw = nullptr;
    std::memcpy(&raw, &fn, sizeof(raw));
    return raw;
}

template <typename Fn>
[[nodiscard]] Fn fromFuncPtr(pl::memory::FuncPtr raw) noexcept {
    static_assert(sizeof(Fn) == sizeof(pl::memory::FuncPtr),
                  "Function pointer size must match void* on Android arm64-v8a");
    Fn fn = nullptr;
    std::memcpy(&fn, &raw, sizeof(fn));
    return fn;
}

template <typename Fn>
[[nodiscard]] PFN_vkVoidFunction toVkVoidFn(Fn fn) noexcept {
    static_assert(sizeof(Fn) == sizeof(PFN_vkVoidFunction));
    PFN_vkVoidFunction out = nullptr;
    std::memcpy(&out, &fn, sizeof(out));
    return out;
}

template <typename Fn>
[[nodiscard]] Fn fromVkVoidFn(PFN_vkVoidFunction raw) noexcept {
    static_assert(sizeof(Fn) == sizeof(PFN_vkVoidFunction));
    Fn fn = nullptr;
    std::memcpy(&fn, &raw, sizeof(fn));
    return fn;
}

[[nodiscard]] uint64_t renderPassKey(VkRenderPass rp) noexcept {
    static_assert(sizeof(VkRenderPass) == sizeof(uint64_t));
    uint64_t key = 0;
    std::memcpy(&key, &rp, sizeof(key));
    return key;
}

struct ThreadEligibilityInfo {
    bool initialized = false;
    bool eligible = false;
    std::array<char, 16> name{};
    uint32_t drawRefreshCounter = 0;
};

thread_local ThreadEligibilityInfo gThreadEligibility{};

void refreshThreadEligibility(ThreadEligibilityInfo& info) noexcept {
    const int pid = static_cast<int>(getpid());
    const int tid = static_cast<int>(gettid());
    info.name.fill('\0');
    if (prctl(PR_GET_NAME, info.name.data(), 0, 0, 0) != 0) {
        info.name[0] = '\0';
    }
    info.name.back() = '\0';
    info.eligible = isRenderThreadEligible(tid, pid, std::string_view(info.name.data()));
    info.initialized = true;
    info.drawRefreshCounter = 0;
}

[[nodiscard]] bool isCurrentThreadEligibleForPresent(std::string_view& outName) noexcept {
    refreshThreadEligibility(gThreadEligibility);
    outName = std::string_view(gThreadEligibility.name.data());
    return gThreadEligibility.eligible;
}

[[nodiscard]] bool isCurrentThreadEligibleFast() noexcept {
    if (!gThreadEligibility.initialized || (++gThreadEligibility.drawRefreshCounter >= 1024U)) {
        refreshThreadEligibility(gThreadEligibility);
    }
    return gThreadEligibility.eligible;
}

struct ScopedInFlightGuard {
    explicit ScopedInFlightGuard(std::atomic<int>& counter) noexcept : mCounter(counter) {
        mCounter.fetch_add(1, std::memory_order_acq_rel);
    }
    ~ScopedInFlightGuard() { mCounter.fetch_sub(1, std::memory_order_acq_rel); }

    ScopedInFlightGuard(const ScopedInFlightGuard&) = delete;
    ScopedInFlightGuard& operator=(const ScopedInFlightGuard&) = delete;

  private:
    std::atomic<int>& mCounter;
};

struct ScopedThreadFlag {
    explicit ScopedThreadFlag(bool& flag) noexcept : mFlag(flag) { mFlag = true; }
    ~ScopedThreadFlag() { mFlag = false; }

    ScopedThreadFlag(const ScopedThreadFlag&) = delete;
    ScopedThreadFlag& operator=(const ScopedThreadFlag&) = delete;

  private:
    bool& mFlag;
};

// EGL / GLES function pointer typedefs (resolved via dlsym only; zero DT_NEEDED).
using PfnEglSwapBuffers = EGLBoolean (*)(EGLDisplay, EGLSurface);
using PfnEglGetCurrentContext = EGLContext (*)();
using PfnEglGetCurrentSurface = EGLSurface (*)(EGLint);

using PfnGlGetIntegerv = void (*)(GLenum, GLint*);
using PfnGlGetFloatv = void (*)(GLenum, GLfloat*);
using PfnGlGetBooleanv = void (*)(GLenum, GLboolean*);
using PfnGlIsEnabled = GLboolean (*)(GLenum);
using PfnGlBindFramebuffer = void (*)(GLenum, GLuint);
using PfnGlClearColor = void (*)(GLfloat, GLfloat, GLfloat, GLfloat);
using PfnGlColorMask = void (*)(GLboolean, GLboolean, GLboolean, GLboolean);
using PfnGlDisable = void (*)(GLenum);
using PfnGlEnable = void (*)(GLenum);
using PfnGlClear = void (*)(GLbitfield);

using PfnGlDrawElements = void (*)(GLenum, GLsizei, GLenum, const void*);
using PfnGlDrawArrays = void (*)(GLenum, GLint, GLsizei);
using PfnGlDrawElementsInstanced = void (*)(GLenum, GLsizei, GLenum, const void*, GLsizei);
using PfnGlDrawArraysInstanced = void (*)(GLenum, GLint, GLsizei, GLsizei);

// Stored original/helper pointers. Never cleared after install so any cached
// dispatch table pointer remains a safe pass-through after uninstall().
struct ResolvedGlesFunctions {
    std::atomic<PfnEglSwapBuffers> origEglSwapBuffers{nullptr};
    std::atomic<PfnEglGetCurrentContext> eglGetCurrentContext{nullptr};
    std::atomic<PfnEglGetCurrentSurface> eglGetCurrentSurface{nullptr};

    std::atomic<PfnGlGetIntegerv> glGetIntegerv{nullptr};
    std::atomic<PfnGlGetFloatv> glGetFloatv{nullptr};
    std::atomic<PfnGlGetBooleanv> glGetBooleanv{nullptr};
    std::atomic<PfnGlIsEnabled> glIsEnabled{nullptr};
    std::atomic<PfnGlBindFramebuffer> glBindFramebuffer{nullptr};
    std::atomic<PfnGlClearColor> glClearColor{nullptr};
    std::atomic<PfnGlColorMask> glColorMask{nullptr};
    std::atomic<PfnGlDisable> glDisable{nullptr};
    std::atomic<PfnGlEnable> glEnable{nullptr};
    std::atomic<PfnGlClear> glClear{nullptr};

    // Slot 0 = libGLESv2.so, Slot 1 = libGLESv3.so (when distinct addresses).
    std::array<std::atomic<PfnGlDrawElements>, 2> origGlDrawElements{};
    std::array<std::atomic<PfnGlDrawArrays>, 2> origGlDrawArrays{};
    std::array<std::atomic<PfnGlDrawElementsInstanced>, 2> origGlDrawElementsInstanced{};
    std::array<std::atomic<PfnGlDrawArraysInstanced>, 2> origGlDrawArraysInstanced{};

    [[nodiscard]] bool canPerformBlackoutClear() const noexcept {
        return eglGetCurrentContext.load(std::memory_order_acquire) != nullptr &&
               eglGetCurrentSurface.load(std::memory_order_acquire) != nullptr &&
               glGetIntegerv.load(std::memory_order_acquire) != nullptr &&
               glGetFloatv.load(std::memory_order_acquire) != nullptr &&
               glGetBooleanv.load(std::memory_order_acquire) != nullptr &&
               glIsEnabled.load(std::memory_order_acquire) != nullptr &&
               glBindFramebuffer.load(std::memory_order_acquire) != nullptr &&
               glClearColor.load(std::memory_order_acquire) != nullptr &&
               glColorMask.load(std::memory_order_acquire) != nullptr &&
               glDisable.load(std::memory_order_acquire) != nullptr &&
               glEnable.load(std::memory_order_acquire) != nullptr &&
               glClear.load(std::memory_order_acquire) != nullptr;
    }
};

struct ResolvedVulkanFunctions {
    std::atomic<PFN_vkGetDeviceProcAddr> origVkGetDeviceProcAddr{nullptr};
    std::atomic<PFN_vkGetInstanceProcAddr> origVkGetInstanceProcAddr{nullptr};
    std::atomic<PFN_vkQueuePresentKHR> origExportedVkQueuePresentKHR{nullptr};

    std::atomic<PFN_vkQueuePresentKHR> realVkQueuePresentKHR{nullptr};
    std::atomic<PFN_vkCmdDraw> realVkCmdDraw{nullptr};
    std::atomic<PFN_vkCmdDrawIndexed> realVkCmdDrawIndexed{nullptr};
    std::atomic<PFN_vkCmdDrawIndirect> realVkCmdDrawIndirect{nullptr};
    std::atomic<PFN_vkCmdDrawIndexedIndirect> realVkCmdDrawIndexedIndirect{nullptr};
    std::atomic<PFN_vkCreateRenderPass> realVkCreateRenderPass{nullptr};
    std::atomic<PFN_vkCreateRenderPass2> realVkCreateRenderPass2{nullptr};
    std::atomic<PFN_vkCreateRenderPass2KHR> realVkCreateRenderPass2KHR{nullptr};
    std::atomic<PFN_vkDestroyRenderPass> realVkDestroyRenderPass{nullptr};
    std::atomic<PFN_vkCmdBeginRenderPass> realVkCmdBeginRenderPass{nullptr};
    std::atomic<PFN_vkCmdBeginRenderPass2> realVkCmdBeginRenderPass2{nullptr};
    std::atomic<PFN_vkCmdBeginRenderPass2KHR> realVkCmdBeginRenderPass2KHR{nullptr};
    std::atomic<PFN_vkCmdClearAttachments> realVkCmdClearAttachments{nullptr};
};

ResolvedGlesFunctions gGlesFns{};
ResolvedVulkanFunctions gVulkanFns{};

constexpr std::size_t kMaxTrackedRenderPasses = 16384;

inline void cpuRelax() noexcept {
#if defined(__aarch64__)
    __asm__ __volatile__("yield" ::: "memory");
#elif defined(__x86_64__) || defined(__i386__)
    __asm__ __volatile__("pause" ::: "memory");
#else
    std::this_thread::yield();
#endif
}

template <typename CreateInfoT>
bool renderPassHasSubpass0ColorAttachment(const CreateInfoT* createInfo) noexcept {
    if (createInfo == nullptr || createInfo->subpassCount == 0 ||
        createInfo->pSubpasses == nullptr) {
        return false;
    }
    const auto& subpass0 = createInfo->pSubpasses[0];
    if (subpass0.colorAttachmentCount == 0 || subpass0.pColorAttachments == nullptr) {
        return false;
    }
    const uint32_t colorIdx = subpass0.pColorAttachments[0].attachment;
    return colorIdx != VK_ATTACHMENT_UNUSED && colorIdx < createInfo->attachmentCount;
}

} // namespace

struct GraphicsHookDetours {
    // -------------------------------------------------------------------------
    // OpenGL ES / EGL Detours
    // -------------------------------------------------------------------------
    static void performSafeGlesBlackout(EGLSurface surface) noexcept {
        if (GraphicsHooks::instance().mGlesHooksYielded.load(std::memory_order_acquire)) {
            return;
        }
        if (!gGlesFns.canPerformBlackoutClear()) {
            return;
        }
        const auto getCtx = gGlesFns.eglGetCurrentContext.load(std::memory_order_acquire);
        const auto getSurf = gGlesFns.eglGetCurrentSurface.load(std::memory_order_acquire);
        if (getCtx() == EGL_NO_CONTEXT || getSurf(EGL_DRAW) != surface) {
            return;
        }

        const auto fnGetInt = gGlesFns.glGetIntegerv.load(std::memory_order_acquire);
        const auto fnGetFloat = gGlesFns.glGetFloatv.load(std::memory_order_acquire);
        const auto fnGetBool = gGlesFns.glGetBooleanv.load(std::memory_order_acquire);
        const auto fnIsEnabled = gGlesFns.glIsEnabled.load(std::memory_order_acquire);
        const auto fnBindFbo = gGlesFns.glBindFramebuffer.load(std::memory_order_acquire);
        const auto fnClearColor = gGlesFns.glClearColor.load(std::memory_order_acquire);
        const auto fnColorMask = gGlesFns.glColorMask.load(std::memory_order_acquire);
        const auto fnDisable = gGlesFns.glDisable.load(std::memory_order_acquire);
        const auto fnEnable = gGlesFns.glEnable.load(std::memory_order_acquire);
        const auto fnClear = gGlesFns.glClear.load(std::memory_order_acquire);

        // Save all 4 required GL states before touching FBO 0.
        GLint prevDrawFbo = 0;
        GLfloat prevClearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        GLboolean prevColorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
        fnGetInt(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);
        fnGetFloat(GL_COLOR_CLEAR_VALUE, prevClearColor);
        fnGetBool(GL_COLOR_WRITEMASK, prevColorMask);
        const GLboolean prevScissor = fnIsEnabled(GL_SCISSOR_TEST);

        fnBindFbo(GL_DRAW_FRAMEBUFFER, 0);
        if (prevScissor == GL_TRUE) {
            fnDisable(GL_SCISSOR_TEST);
        }
        fnColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        fnClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        fnClear(GL_COLOR_BUFFER_BIT);

        // Restore all 4 GL states cleanly.
        fnClearColor(prevClearColor[0], prevClearColor[1], prevClearColor[2], prevClearColor[3]);
        fnColorMask(prevColorMask[0], prevColorMask[1], prevColorMask[2], prevColorMask[3]);
        if (prevScissor == GL_TRUE) {
            fnEnable(GL_SCISSOR_TEST);
        }
        fnBindFbo(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDrawFbo));
    }

    static EGLBoolean detourEglSwapBuffers(EGLDisplay dpy, EGLSurface surface) noexcept {
        const auto orig = gGlesFns.origEglSwapBuffers.load(std::memory_order_acquire);
        if (orig == nullptr) {
            return EGL_FALSE;
        }

        auto& hooks = GraphicsHooks::instance();
        if (!hooks.mHooksActive.load(std::memory_order_acquire)) {
            return orig(dpy, surface);
        }

        thread_local bool inSwap = false;
        if (inSwap) {
            return orig(dpy, surface);
        }

        try {
            ScopedThreadFlag swapGuard(inSwap);
            ScopedInFlightGuard inFlight(hooks.mInFlightDetours);

            std::string_view threadName;
            if (!isCurrentThreadEligibleForPresent(threadName)) {
                return orig(dpy, surface);
            }

            // In two-tier coexistence (glDraw* yielded to Sodium+/BedrockTools),
            // eglSwapBuffers runs strictly as read-only telemetry + client pacing:
            // never mutate GL state or perform blackout clears.
            const bool glesYielded = hooks.mGlesHooksYielded.load(std::memory_order_acquire);
            const bool performBlackout =
                !glesYielded && hooks.mBlackoutClearActive.load(std::memory_order_acquire);
            const bool completedWasPreview =
                !glesYielded && hooks.mCurrentFrameIsPreview.load(std::memory_order_acquire);

            if (performBlackout) {
                performSafeGlesBlackout(surface);
            }

            const EGLBoolean swapped = orig(dpy, surface);

            if (!glesYielded) {
                uint64_t completedIdx = 0;
                (void)hooks.advanceFrameActionForPresent(completedIdx);
            }

            // Capture wakeEpoch BEFORE reading target FPS so a concurrent setManualBlackout(false)
            // either zeroes paceHostFps or bumps mWakeEpoch, guaranteeing < 1 ms instant wake.
            const uint64_t wakeEpoch = hooks.mWakeEpoch.load(std::memory_order_acquire);
            const int paceHostFps =
                glesYielded ? 0 : hooks.mCurrentFrameTargetFps.load(std::memory_order_acquire);

            int targetFps = 0;
            bool preciseSpin = false;
            if (paceHostFps > 0) {
                targetFps = paceHostFps;
                preciseSpin = false;
            } else {
                std::lock_guard<std::mutex> policyLock(hooks.mPolicyMutex);
                targetFps = hooks.mClientConfig.target_fps;
                preciseSpin = hooks.mClientConfig.precise_pacing;
            }

            const int64_t pacedWaitNs = hooks.paceCurrentFrame(targetFps, preciseSpin, wakeEpoch);
            hooks.mTelemetry.recordPresent(GraphicsHooks::monotonicNowNs(),
                                           GraphicsBackend::OpenGLES, threadName, pacedWaitNs,
                                           completedWasPreview);
            return swapped;
        } catch (...) {
            return orig(dpy, surface);
        }
    }

    template <int Slot>
    static void detourGlDrawElements(GLenum mode, GLsizei count, GLenum type,
                                     const void* indices) noexcept {
        const auto orig = gGlesFns.origGlDrawElements[Slot].load(std::memory_order_acquire);
        auto& hooks = GraphicsHooks::instance();
        if (!hooks.mGlesHooksYielded.load(std::memory_order_relaxed) &&
            hooks.mBypassDrawsActive.load(std::memory_order_relaxed) &&
            hooks.mHooksActive.load(std::memory_order_relaxed) && isCurrentThreadEligibleFast()) {
            hooks.mTelemetry.recordSkippedDrawCall(1);
            return;
        }
        if (orig != nullptr) {
            orig(mode, count, type, indices);
        }
    }

    template <int Slot>
    static void detourGlDrawArrays(GLenum mode, GLint first, GLsizei count) noexcept {
        const auto orig = gGlesFns.origGlDrawArrays[Slot].load(std::memory_order_acquire);
        auto& hooks = GraphicsHooks::instance();
        if (!hooks.mGlesHooksYielded.load(std::memory_order_relaxed) &&
            hooks.mBypassDrawsActive.load(std::memory_order_relaxed) &&
            hooks.mHooksActive.load(std::memory_order_relaxed) && isCurrentThreadEligibleFast()) {
            hooks.mTelemetry.recordSkippedDrawCall(1);
            return;
        }
        if (orig != nullptr) {
            orig(mode, first, count);
        }
    }

    template <int Slot>
    static void detourGlDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type,
                                              const void* indices, GLsizei instanceCount) noexcept {
        const auto orig =
            gGlesFns.origGlDrawElementsInstanced[Slot].load(std::memory_order_acquire);
        auto& hooks = GraphicsHooks::instance();
        if (!hooks.mGlesHooksYielded.load(std::memory_order_relaxed) &&
            hooks.mBypassDrawsActive.load(std::memory_order_relaxed) &&
            hooks.mHooksActive.load(std::memory_order_relaxed) && isCurrentThreadEligibleFast()) {
            hooks.mTelemetry.recordSkippedDrawCall(1);
            return;
        }
        if (orig != nullptr) {
            orig(mode, count, type, indices, instanceCount);
        }
    }

    template <int Slot>
    static void detourGlDrawArraysInstanced(GLenum mode, GLint first, GLsizei count,
                                            GLsizei instanceCount) noexcept {
        const auto orig = gGlesFns.origGlDrawArraysInstanced[Slot].load(std::memory_order_acquire);
        auto& hooks = GraphicsHooks::instance();
        if (!hooks.mGlesHooksYielded.load(std::memory_order_relaxed) &&
            hooks.mBypassDrawsActive.load(std::memory_order_relaxed) &&
            hooks.mHooksActive.load(std::memory_order_relaxed) && isCurrentThreadEligibleFast()) {
            hooks.mTelemetry.recordSkippedDrawCall(1);
            return;
        }
        if (orig != nullptr) {
            orig(mode, first, count, instanceCount);
        }
    }

    // -------------------------------------------------------------------------
    // Vulkan Detours & Wrappers
    // -------------------------------------------------------------------------
    static void recordRenderPass(VkRenderPass rp, bool hasColor) noexcept {
        if (rp == VK_NULL_HANDLE) {
            return;
        }
        try {
            auto& hooks = GraphicsHooks::instance();
            std::lock_guard<std::mutex> lock(hooks.mRenderPassMutex);
            if (hooks.mRenderPassHasColor.size() >= kMaxTrackedRenderPasses) {
                hooks.mRenderPassHasColor.clear();
            }
            hooks.mRenderPassHasColor[renderPassKey(rp)] = hasColor;
        } catch (...) {
        }
    }

    static void eraseRenderPass(VkRenderPass rp) noexcept {
        if (rp == VK_NULL_HANDLE) {
            return;
        }
        try {
            auto& hooks = GraphicsHooks::instance();
            std::lock_guard<std::mutex> lock(hooks.mRenderPassMutex);
            hooks.mRenderPassHasColor.erase(renderPassKey(rp));
        } catch (...) {
        }
    }

    static bool isTrackedColorRenderPass(VkRenderPass rp) noexcept {
        if (rp == VK_NULL_HANDLE) {
            return false;
        }
        try {
            auto& hooks = GraphicsHooks::instance();
            std::lock_guard<std::mutex> lock(hooks.mRenderPassMutex);
            const auto it = hooks.mRenderPassHasColor.find(renderPassKey(rp));
            return it != hooks.mRenderPassHasColor.end() && it->second;
        } catch (...) {
            return false;
        }
    }

    static void maybeClearVulkanRenderPass(VkCommandBuffer commandBuffer,
                                           const VkRenderPassBeginInfo* pRenderPassBegin,
                                           VkSubpassContents contents) noexcept {
        if (contents != VK_SUBPASS_CONTENTS_INLINE) {
            return;
        }
        auto& hooks = GraphicsHooks::instance();
        if (!hooks.mHooksActive.load(std::memory_order_acquire) ||
            !hooks.mBypassDrawsActive.load(std::memory_order_acquire) ||
            !hooks.mBlackoutClearActive.load(std::memory_order_acquire)) {
            return;
        }
        if (pRenderPassBegin == nullptr || pRenderPassBegin->renderArea.extent.width == 0 ||
            pRenderPassBegin->renderArea.extent.height == 0) {
            return;
        }
        if (!isCurrentThreadEligibleFast()) {
            return;
        }
        if (!isTrackedColorRenderPass(pRenderPassBegin->renderPass)) {
            return;
        }

        const auto fnClear = gVulkanFns.realVkCmdClearAttachments.load(std::memory_order_acquire);
        if (fnClear == nullptr) {
            return;
        }

        VkClearAttachment attachment{};
        attachment.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        attachment.colorAttachment = 0;
        attachment.clearValue.color.float32[0] = 0.0f;
        attachment.clearValue.color.float32[1] = 0.0f;
        attachment.clearValue.color.float32[2] = 0.0f;
        attachment.clearValue.color.float32[3] = 1.0f;

        VkClearRect rect{};
        rect.rect = pRenderPassBegin->renderArea;
        rect.baseArrayLayer = 0;
        rect.layerCount = 1;

        fnClear(commandBuffer, 1, &attachment, 1, &rect);
    }

    static VkResult VKAPI_CALL wrapVkCreateRenderPass(VkDevice device,
                                                      const VkRenderPassCreateInfo* pCreateInfo,
                                                      const VkAllocationCallbacks* pAllocator,
                                                      VkRenderPass* pRenderPass) noexcept {
        const auto real = gVulkanFns.realVkCreateRenderPass.load(std::memory_order_acquire);
        if (real == nullptr) {
            return VK_ERROR_INITIALIZATION_FAILED;
        }
        const VkResult res = real(device, pCreateInfo, pAllocator, pRenderPass);
        if (res == VK_SUCCESS && pRenderPass != nullptr) {
            recordRenderPass(*pRenderPass, renderPassHasSubpass0ColorAttachment(pCreateInfo));
        }
        return res;
    }

    static VkResult VKAPI_CALL wrapVkCreateRenderPass2(VkDevice device,
                                                       const VkRenderPassCreateInfo2* pCreateInfo,
                                                       const VkAllocationCallbacks* pAllocator,
                                                       VkRenderPass* pRenderPass) noexcept {
        const auto real = gVulkanFns.realVkCreateRenderPass2.load(std::memory_order_acquire);
        if (real == nullptr) {
            return VK_ERROR_INITIALIZATION_FAILED;
        }
        const VkResult res = real(device, pCreateInfo, pAllocator, pRenderPass);
        if (res == VK_SUCCESS && pRenderPass != nullptr) {
            recordRenderPass(*pRenderPass, renderPassHasSubpass0ColorAttachment(pCreateInfo));
        }
        return res;
    }

    static VkResult VKAPI_CALL wrapVkCreateRenderPass2KHR(
        VkDevice device, const VkRenderPassCreateInfo2* pCreateInfo,
        const VkAllocationCallbacks* pAllocator, VkRenderPass* pRenderPass) noexcept {
        const auto real = gVulkanFns.realVkCreateRenderPass2KHR.load(std::memory_order_acquire);
        if (real == nullptr) {
            return VK_ERROR_INITIALIZATION_FAILED;
        }
        const VkResult res = real(device, pCreateInfo, pAllocator, pRenderPass);
        if (res == VK_SUCCESS && pRenderPass != nullptr) {
            recordRenderPass(*pRenderPass, renderPassHasSubpass0ColorAttachment(pCreateInfo));
        }
        return res;
    }

    static void VKAPI_CALL wrapVkDestroyRenderPass(VkDevice device, VkRenderPass renderPass,
                                                   const VkAllocationCallbacks* pAllocator) noexcept {
        eraseRenderPass(renderPass);
        const auto real = gVulkanFns.realVkDestroyRenderPass.load(std::memory_order_acquire);
        if (real != nullptr) {
            real(device, renderPass, pAllocator);
        }
    }

    static void VKAPI_CALL wrapVkCmdBeginRenderPass(VkCommandBuffer commandBuffer,
                                                    const VkRenderPassBeginInfo* pRenderPassBegin,
                                                    VkSubpassContents contents) noexcept {
        const auto real = gVulkanFns.realVkCmdBeginRenderPass.load(std::memory_order_acquire);
        if (real == nullptr) {
            return;
        }
        real(commandBuffer, pRenderPassBegin, contents);
        try {
            ScopedInFlightGuard inFlight(GraphicsHooks::instance().mInFlightDetours);
            maybeClearVulkanRenderPass(commandBuffer, pRenderPassBegin, contents);
        } catch (...) {
        }
    }

    static void VKAPI_CALL wrapVkCmdBeginRenderPass2(VkCommandBuffer commandBuffer,
                                                     const VkRenderPassBeginInfo* pRenderPassBegin,
                                                     const VkSubpassBeginInfo* pSubpassBeginInfo) noexcept {
        const auto real = gVulkanFns.realVkCmdBeginRenderPass2.load(std::memory_order_acquire);
        if (real == nullptr) {
            return;
        }
        real(commandBuffer, pRenderPassBegin, pSubpassBeginInfo);
        try {
            if (pSubpassBeginInfo != nullptr) {
                ScopedInFlightGuard inFlight(GraphicsHooks::instance().mInFlightDetours);
                maybeClearVulkanRenderPass(commandBuffer, pRenderPassBegin,
                                           pSubpassBeginInfo->contents);
            }
        } catch (...) {
        }
    }

    static void VKAPI_CALL wrapVkCmdBeginRenderPass2KHR(
        VkCommandBuffer commandBuffer, const VkRenderPassBeginInfo* pRenderPassBegin,
        const VkSubpassBeginInfo* pSubpassBeginInfo) noexcept {
        const auto real = gVulkanFns.realVkCmdBeginRenderPass2KHR.load(std::memory_order_acquire);
        if (real == nullptr) {
            return;
        }
        real(commandBuffer, pRenderPassBegin, pSubpassBeginInfo);
        try {
            if (pSubpassBeginInfo != nullptr) {
                ScopedInFlightGuard inFlight(GraphicsHooks::instance().mInFlightDetours);
                maybeClearVulkanRenderPass(commandBuffer, pRenderPassBegin,
                                           pSubpassBeginInfo->contents);
            }
        } catch (...) {
        }
    }

    static void VKAPI_CALL wrapVkCmdDraw(VkCommandBuffer commandBuffer, uint32_t vertexCount,
                                         uint32_t instanceCount, uint32_t firstVertex,
                                         uint32_t firstInstance) noexcept {
        auto& hooks = GraphicsHooks::instance();
        if (hooks.mBypassDrawsActive.load(std::memory_order_relaxed) &&
            hooks.mHooksActive.load(std::memory_order_relaxed) && isCurrentThreadEligibleFast()) {
            hooks.mTelemetry.recordSkippedDrawCall(1);
            return;
        }
        const auto real = gVulkanFns.realVkCmdDraw.load(std::memory_order_acquire);
        if (real != nullptr) {
            real(commandBuffer, vertexCount, instanceCount, firstVertex, firstInstance);
        }
    }

    static void VKAPI_CALL wrapVkCmdDrawIndexed(VkCommandBuffer commandBuffer, uint32_t indexCount,
                                                uint32_t instanceCount, uint32_t firstIndex,
                                                int32_t vertexOffset,
                                                uint32_t firstInstance) noexcept {
        auto& hooks = GraphicsHooks::instance();
        if (hooks.mBypassDrawsActive.load(std::memory_order_relaxed) &&
            hooks.mHooksActive.load(std::memory_order_relaxed) && isCurrentThreadEligibleFast()) {
            hooks.mTelemetry.recordSkippedDrawCall(1);
            return;
        }
        const auto real = gVulkanFns.realVkCmdDrawIndexed.load(std::memory_order_acquire);
        if (real != nullptr) {
            real(commandBuffer, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
        }
    }

    static void VKAPI_CALL wrapVkCmdDrawIndirect(VkCommandBuffer commandBuffer, VkBuffer buffer,
                                                 VkDeviceSize offset, uint32_t drawCount,
                                                 uint32_t stride) noexcept {
        auto& hooks = GraphicsHooks::instance();
        if (hooks.mBypassDrawsActive.load(std::memory_order_relaxed) &&
            hooks.mHooksActive.load(std::memory_order_relaxed) && isCurrentThreadEligibleFast()) {
            hooks.mTelemetry.recordSkippedDrawCall(1);
            return;
        }
        const auto real = gVulkanFns.realVkCmdDrawIndirect.load(std::memory_order_acquire);
        if (real != nullptr) {
            real(commandBuffer, buffer, offset, drawCount, stride);
        }
    }

    static void VKAPI_CALL wrapVkCmdDrawIndexedIndirect(VkCommandBuffer commandBuffer,
                                                        VkBuffer buffer, VkDeviceSize offset,
                                                        uint32_t drawCount,
                                                        uint32_t stride) noexcept {
        auto& hooks = GraphicsHooks::instance();
        if (hooks.mBypassDrawsActive.load(std::memory_order_relaxed) &&
            hooks.mHooksActive.load(std::memory_order_relaxed) && isCurrentThreadEligibleFast()) {
            hooks.mTelemetry.recordSkippedDrawCall(1);
            return;
        }
        const auto real = gVulkanFns.realVkCmdDrawIndexedIndirect.load(std::memory_order_acquire);
        if (real != nullptr) {
            real(commandBuffer, buffer, offset, drawCount, stride);
        }
    }

    static VkResult handleVkQueuePresent(PFN_vkQueuePresentKHR realFn, VkQueue queue,
                                         const VkPresentInfoKHR* pPresentInfo) noexcept {
        if (realFn == nullptr) {
            return VK_ERROR_INITIALIZATION_FAILED;
        }

        auto& hooks = GraphicsHooks::instance();
        if (!hooks.mHooksActive.load(std::memory_order_acquire)) {
            return realFn(queue, pPresentInfo);
        }

        // Guard prevents double-counting if both device-proc wrapper and exported symbol run.
        thread_local bool inVkPresent = false;
        if (inVkPresent) {
            return realFn(queue, pPresentInfo);
        }

        try {
            ScopedThreadFlag presentGuard(inVkPresent);
            ScopedInFlightGuard inFlight(hooks.mInFlightDetours);

            std::string_view threadName;
            if (!isCurrentThreadEligibleForPresent(threadName)) {
                return realFn(queue, pPresentInfo);
            }

            const bool completedWasPreview =
                hooks.mCurrentFrameIsPreview.load(std::memory_order_acquire);

            const VkResult result = realFn(queue, pPresentInfo);

            uint64_t completedIdx = 0;
            (void)hooks.advanceFrameActionForPresent(completedIdx);

            // Capture wakeEpoch BEFORE reading target FPS so a concurrent setManualBlackout(false)
            // either zeroes paceHostFps or bumps mWakeEpoch, guaranteeing < 1 ms instant wake.
            const uint64_t wakeEpoch = hooks.mWakeEpoch.load(std::memory_order_acquire);
            const int paceHostFps = hooks.mCurrentFrameTargetFps.load(std::memory_order_acquire);

            int targetFps = 0;
            bool preciseSpin = false;
            if (paceHostFps > 0) {
                targetFps = paceHostFps;
                preciseSpin = false;
            } else {
                std::lock_guard<std::mutex> policyLock(hooks.mPolicyMutex);
                targetFps = hooks.mClientConfig.target_fps;
                preciseSpin = hooks.mClientConfig.precise_pacing;
            }

            const int64_t pacedWaitNs = hooks.paceCurrentFrame(targetFps, preciseSpin, wakeEpoch);
            hooks.mTelemetry.recordPresent(GraphicsHooks::monotonicNowNs(), GraphicsBackend::Vulkan,
                                           threadName, pacedWaitNs, completedWasPreview);
            return result;
        } catch (...) {
            return realFn(queue, pPresentInfo);
        }
    }

    static VkResult VKAPI_CALL wrapVkQueuePresentKHR(VkQueue queue,
                                                     const VkPresentInfoKHR* pPresentInfo) noexcept {
        const auto real = gVulkanFns.realVkQueuePresentKHR.load(std::memory_order_acquire);
        return handleVkQueuePresent(real, queue, pPresentInfo);
    }

    static VkResult VKAPI_CALL detourExportedVkQueuePresentKHR(
        VkQueue queue, const VkPresentInfoKHR* pPresentInfo) noexcept {
        const auto orig = gVulkanFns.origExportedVkQueuePresentKHR.load(std::memory_order_acquire);
        return handleVkQueuePresent(orig, queue, pPresentInfo);
    }

    static PFN_vkVoidFunction interceptVulkanProc(const char* pName,
                                                  PFN_vkVoidFunction realFn) noexcept {
        if (pName == nullptr || realFn == nullptr) {
            return realFn;
        }
        auto& hooks = GraphicsHooks::instance();
        if (!hooks.mHooksActive.load(std::memory_order_acquire)) {
            return realFn;
        }

        const std::string_view name(pName);

        if (name == "vkCmdClearAttachments") {
            gVulkanFns.realVkCmdClearAttachments.store(
                fromVkVoidFn<PFN_vkCmdClearAttachments>(realFn), std::memory_order_release);
            return realFn;
        }

        auto bindWrapper = [&](auto& slot, auto wrapperFn) -> PFN_vkVoidFunction {
            const PFN_vkVoidFunction wrapped = toVkVoidFn(wrapperFn);
            if (realFn == wrapped) {
                return realFn;
            }
            using RealT = decltype(slot.load());
            slot.store(fromVkVoidFn<RealT>(realFn), std::memory_order_release);
            return wrapped;
        };

        if (name == "vkQueuePresentKHR") {
            return bindWrapper(gVulkanFns.realVkQueuePresentKHR, &wrapVkQueuePresentKHR);
        }
        if (name == "vkCmdDraw") {
            return bindWrapper(gVulkanFns.realVkCmdDraw, &wrapVkCmdDraw);
        }
        if (name == "vkCmdDrawIndexed") {
            return bindWrapper(gVulkanFns.realVkCmdDrawIndexed, &wrapVkCmdDrawIndexed);
        }
        if (name == "vkCmdDrawIndirect") {
            return bindWrapper(gVulkanFns.realVkCmdDrawIndirect, &wrapVkCmdDrawIndirect);
        }
        if (name == "vkCmdDrawIndexedIndirect") {
            return bindWrapper(gVulkanFns.realVkCmdDrawIndexedIndirect,
                               &wrapVkCmdDrawIndexedIndirect);
        }
        if (name == "vkCreateRenderPass") {
            return bindWrapper(gVulkanFns.realVkCreateRenderPass, &wrapVkCreateRenderPass);
        }
        if (name == "vkCreateRenderPass2") {
            return bindWrapper(gVulkanFns.realVkCreateRenderPass2, &wrapVkCreateRenderPass2);
        }
        if (name == "vkCreateRenderPass2KHR") {
            return bindWrapper(gVulkanFns.realVkCreateRenderPass2KHR, &wrapVkCreateRenderPass2KHR);
        }
        if (name == "vkDestroyRenderPass") {
            return bindWrapper(gVulkanFns.realVkDestroyRenderPass, &wrapVkDestroyRenderPass);
        }
        if (name == "vkCmdBeginRenderPass") {
            return bindWrapper(gVulkanFns.realVkCmdBeginRenderPass, &wrapVkCmdBeginRenderPass);
        }
        if (name == "vkCmdBeginRenderPass2") {
            return bindWrapper(gVulkanFns.realVkCmdBeginRenderPass2, &wrapVkCmdBeginRenderPass2);
        }
        if (name == "vkCmdBeginRenderPass2KHR") {
            return bindWrapper(gVulkanFns.realVkCmdBeginRenderPass2KHR,
                               &wrapVkCmdBeginRenderPass2KHR);
        }

        return realFn;
    }

    static PFN_vkVoidFunction VKAPI_CALL detourVkGetDeviceProcAddr(VkDevice device,
                                                                   const char* pName) noexcept {
        const auto orig = gVulkanFns.origVkGetDeviceProcAddr.load(std::memory_order_acquire);
        if (orig == nullptr) {
            return nullptr;
        }
        const PFN_vkVoidFunction realFn = orig(device, pName);

        thread_local bool inGetDeviceProc = false;
        if (inGetDeviceProc) {
            return realFn;
        }

        try {
            ScopedThreadFlag procGuard(inGetDeviceProc);
            if (device != VK_NULL_HANDLE &&
                gVulkanFns.realVkCmdClearAttachments.load(std::memory_order_acquire) == nullptr) {
                const PFN_vkVoidFunction clearFn = orig(device, "vkCmdClearAttachments");
                if (clearFn != nullptr) {
                    gVulkanFns.realVkCmdClearAttachments.store(
                        fromVkVoidFn<PFN_vkCmdClearAttachments>(clearFn),
                        std::memory_order_release);
                }
            }
            return interceptVulkanProc(pName, realFn);
        } catch (...) {
            return realFn;
        }
    }

    static PFN_vkVoidFunction VKAPI_CALL detourVkGetInstanceProcAddr(VkInstance instance,
                                                                     const char* pName) noexcept {
        const auto orig = gVulkanFns.origVkGetInstanceProcAddr.load(std::memory_order_acquire);
        if (orig == nullptr) {
            return nullptr;
        }
        const PFN_vkVoidFunction realFn = orig(instance, pName);

        thread_local bool inGetInstanceProc = false;
        if (inGetInstanceProc) {
            return realFn;
        }

        try {
            ScopedThreadFlag procGuard(inGetInstanceProc);
            return interceptVulkanProc(pName, realFn);
        } catch (...) {
            return realFn;
        }
    }
};

GraphicsHooks& GraphicsHooks::instance() noexcept {
    static GraphicsHooks singleton;
    return singleton;
}

int64_t GraphicsHooks::monotonicNowNs() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
}

void GraphicsHooks::configureRuntimePolicyLocked(const OptimizerConfig& config,
                                                 const MapsProbeResult& probe) {
    const std::string effectiveProfile(resolveEffectiveProfile(config.profile));
    {
        std::lock_guard<std::mutex> policyLock(mPolicyMutex);
        mEffectiveProfile = effectiveProfile;
        mClientConfig = config.client;
        mHostConfig = config.host;
    }

    mPresentCounter.store(0, std::memory_order_relaxed);
    mFirstEligiblePresentNs.store(0, std::memory_order_release);
    mManualBlackoutRequested.store(false, std::memory_order_release);

    // Evaluate Frame 0 with elapsed = -1 and manualBlackout = false so startup menus stay visible.
    const FrameAction initialAction =
        decideFrameAction(effectiveProfile, config.host, 0, -1, false);
    const bool initialEngaged =
        (effectiveProfile == "host") && config.host.headless_render_bypass &&
        !initialAction.delay_active &&
        (initialAction.bypass_draws || initialAction.is_preview_frame ||
         initialAction.target_present_fps > 0);
    mBypassDrawsActive.store(initialAction.bypass_draws, std::memory_order_release);
    mBlackoutClearActive.store(initialAction.perform_blackout_clear, std::memory_order_release);
    mCurrentFrameIsPreview.store(initialAction.is_preview_frame, std::memory_order_release);
    mCurrentFrameTargetFps.store(initialAction.target_present_fps, std::memory_order_release);
    mHeadlessDelayActive.store(initialAction.delay_active, std::memory_order_release);
    mHeadlessDelayRemainingSeconds.store(initialAction.delay_remaining_seconds,
                                         std::memory_order_release);
    mHeadlessBypassEngaged.store(initialEngaged, std::memory_order_release);

    {
        std::lock_guard<std::mutex> pacerLock(mPacerMutex);
        mFramePacer.reset();
    }

    mGlesHooksYielded.store(probe.coexistence.yield_gles_hooks, std::memory_order_release);
    syncTelemetryContextLocked();
}

void GraphicsHooks::syncTelemetryContextLocked() {
    std::string effectiveProfile;
    std::string triggerMode = "manual";
    bool hostBypassEnabled = false;
    {
        std::lock_guard<std::mutex> policyLock(mPolicyMutex);
        effectiveProfile = mEffectiveProfile;
        triggerMode = mHostConfig.trigger_mode;
        hostBypassEnabled = (effectiveProfile == "host") && mHostConfig.headless_render_bypass;
    }

    const bool vulkanActive = mVulkanHooksInstalled.load(std::memory_order_acquire);
    const bool eglSwapActive = mEglSwapHookInstalled.load(std::memory_order_acquire);
    const bool glesDrawActive = mGlesDrawHooksInstalled.load(std::memory_order_acquire);
    const bool glesYielded = mGlesHooksYielded.load(std::memory_order_acquire);
    const bool canBypassDraws = vulkanActive || glesDrawActive;
    const bool manualRequested = mManualBlackoutRequested.load(std::memory_order_acquire);

    const bool headlessActive =
        hostBypassEnabled && canBypassDraws && mHeadlessBypassEngaged.load(std::memory_order_acquire);
    const int delayRemainingSeconds =
        (hostBypassEnabled && canBypassDraws)
            ? mHeadlessDelayRemainingSeconds.load(std::memory_order_acquire)
            : 0;

    mTelemetry.setRuntimeContext(effectiveProfile, headlessActive, glesYielded, vulkanActive,
                                 eglSwapActive, glesDrawActive, delayRemainingSeconds,
                                 manualRequested, triggerMode);
}

void GraphicsHooks::installVulkanHooksLocked(pl::log::Logger& logger) {
    if (mVulkanHooksInstalled.load(std::memory_order_acquire)) {
        return;
    }

    void* vkHandle = dlopen("libvulkan.so", RTLD_NOLOAD | RTLD_LAZY);
    if (vkHandle == nullptr) {
        logger.info("GraphicsHooks [Vulkan]: libvulkan.so not loaded; skipping Vulkan hooks");
        return;
    }

    bool anyInstalled = false;

    void* symGetDeviceProc = dlsym(vkHandle, "vkGetDeviceProcAddr");
    if (symGetDeviceProc != nullptr) {
        pl::memory::FuncPtr origRaw = nullptr;
        pl::memory::HookHandle handle(symGetDeviceProc,
                                      toFuncPtr(&GraphicsHookDetours::detourVkGetDeviceProcAddr),
                                      &origRaw, pl::memory::HookPriority::Normal);
        if (handle.installed() && origRaw != nullptr) {
            gVulkanFns.origVkGetDeviceProcAddr.store(
                fromFuncPtr<PFN_vkGetDeviceProcAddr>(origRaw), std::memory_order_release);
            mHandles.push_back(std::move(handle));
            anyInstalled = true;
        } else {
            logger.warn("GraphicsHooks [Vulkan]: failed to hook vkGetDeviceProcAddr");
        }
    }

    void* symGetInstanceProc = dlsym(vkHandle, "vkGetInstanceProcAddr");
    if (symGetInstanceProc != nullptr && symGetInstanceProc != symGetDeviceProc) {
        pl::memory::FuncPtr origRaw = nullptr;
        pl::memory::HookHandle handle(symGetInstanceProc,
                                      toFuncPtr(&GraphicsHookDetours::detourVkGetInstanceProcAddr),
                                      &origRaw, pl::memory::HookPriority::Normal);
        if (handle.installed() && origRaw != nullptr) {
            gVulkanFns.origVkGetInstanceProcAddr.store(
                fromFuncPtr<PFN_vkGetInstanceProcAddr>(origRaw), std::memory_order_release);
            mHandles.push_back(std::move(handle));
            anyInstalled = true;
        } else {
            logger.warn("GraphicsHooks [Vulkan]: failed to hook vkGetInstanceProcAddr");
        }
    }

    void* symQueuePresent = dlsym(vkHandle, "vkQueuePresentKHR");
    if (symQueuePresent != nullptr && symQueuePresent != symGetDeviceProc &&
        symQueuePresent != symGetInstanceProc) {
        pl::memory::FuncPtr origRaw = nullptr;
        pl::memory::HookHandle handle(
            symQueuePresent, toFuncPtr(&GraphicsHookDetours::detourExportedVkQueuePresentKHR),
            &origRaw, pl::memory::HookPriority::Normal);
        if (handle.installed() && origRaw != nullptr) {
            gVulkanFns.origExportedVkQueuePresentKHR.store(
                fromFuncPtr<PFN_vkQueuePresentKHR>(origRaw), std::memory_order_release);
            mHandles.push_back(std::move(handle));
            anyInstalled = true;
        } else {
            logger.warn("GraphicsHooks [Vulkan]: failed to hook exported vkQueuePresentKHR");
        }
    }

    // Also opportunistically resolve exported vkCmdClearAttachments as fallback.
    if (gVulkanFns.realVkCmdClearAttachments.load(std::memory_order_acquire) == nullptr) {
        if (void* symClear = dlsym(vkHandle, "vkCmdClearAttachments"); symClear != nullptr) {
            gVulkanFns.realVkCmdClearAttachments.store(
                fromFuncPtr<PFN_vkCmdClearAttachments>(symClear), std::memory_order_release);
        }
    }

    dlclose(vkHandle);

    mVulkanHooksInstalled.store(anyInstalled, std::memory_order_release);
    if (anyInstalled) {
        logger.info("GraphicsHooks [Vulkan]: active (vkGetDeviceProcAddr / vkGetInstanceProcAddr "
                    "/ vkQueuePresentKHR attached)");
    }
}

void GraphicsHooks::installGlesHooksLocked(const MapsProbeResult& probe, pl::log::Logger& logger) {
    // Two-tier coexistence: when a companion mod (Sodium+ / BedrockTools) is detected,
    // yield ALL glDraw* hooks and disable GL blackout state mutation, while keeping
    // eglSwapBuffers attached at HookPriority::Lowest for read-only telemetry & client pacing.
    if (probe.coexistence.yield_gles_hooks) {
        mGlesHooksYielded.store(true, std::memory_order_release);

        std::string mods;
        for (std::size_t i = 0; i < probe.coexistence.detected_mods.size(); ++i) {
            if (i > 0) {
                mods += ", ";
            }
            mods += probe.coexistence.detected_mods[i];
        }
        const std::string modsLabel = mods.empty() ? "coexistence policy" : mods;

        if (!mEglSwapHookInstalled.load(std::memory_order_acquire)) {
            void* eglHandle = dlopen("libEGL.so", RTLD_NOLOAD | RTLD_LAZY);
            if (eglHandle != nullptr) {
                if (void* symSwap = dlsym(eglHandle, "eglSwapBuffers"); symSwap != nullptr) {
                    pl::memory::FuncPtr origRaw = nullptr;
                    pl::memory::HookHandle handle(
                        symSwap, toFuncPtr(&GraphicsHookDetours::detourEglSwapBuffers), &origRaw,
                        pl::memory::HookPriority::Lowest);
                    if (handle.installed() && origRaw != nullptr) {
                        gGlesFns.origEglSwapBuffers.store(fromFuncPtr<PfnEglSwapBuffers>(origRaw),
                                                          std::memory_order_release);
                        mHandles.push_back(std::move(handle));
                        mEglSwapHookInstalled.store(true, std::memory_order_release);
                    } else {
                        logger.warn("GraphicsHooks [EGL/GLES]: failed to hook eglSwapBuffers at "
                                    "Lowest priority");
                    }
                }
                dlclose(eglHandle);
            }
        }

        const bool eglActive = mEglSwapHookInstalled.load(std::memory_order_acquire);
        const bool drawActive = mGlesDrawHooksInstalled.load(std::memory_order_acquire);
        mGlesHooksInstalled.store(eglActive || drawActive, std::memory_order_release);

        if (eglActive) {
            logger.warn("GraphicsHooks [EGL/GLES]: two-tier coexistence with [{}] — glDraw* and "
                        "GL blackout yielded; eglSwapBuffers telemetry/pacing active at Lowest "
                        "priority",
                        modsLabel);
        } else {
            logger.warn("GraphicsHooks [EGL/GLES]: two-tier coexistence with [{}] — glDraw* and "
                        "GL blackout yielded; libEGL.so not yet loaded for eglSwapBuffers",
                        modsLabel);
        }
        return;
    }

    if (mEglSwapHookInstalled.load(std::memory_order_acquire) &&
        mGlesDrawHooksInstalled.load(std::memory_order_acquire)) {
        return;
    }

    void* eglHandle = dlopen("libEGL.so", RTLD_NOLOAD | RTLD_LAZY);
    void* glesV2Handle = dlopen("libGLESv2.so", RTLD_NOLOAD | RTLD_LAZY);
    void* glesV3Handle = dlopen("libGLESv3.so", RTLD_NOLOAD | RTLD_LAZY);

    if (eglHandle == nullptr && glesV2Handle == nullptr && glesV3Handle == nullptr) {
        logger.info("GraphicsHooks [EGL/GLES]: libEGL.so/libGLESv*.so not loaded; skipping GLES "
                    "hooks");
        return;
    }

    auto resolveGlHelper = [&](const char* name) -> void* {
        if (glesV3Handle != nullptr) {
            if (void* sym = dlsym(glesV3Handle, name); sym != nullptr) {
                return sym;
            }
        }
        if (glesV2Handle != nullptr) {
            return dlsym(glesV2Handle, name);
        }
        return nullptr;
    };

    if (eglHandle != nullptr) {
        if (void* sym = dlsym(eglHandle, "eglGetCurrentContext"); sym != nullptr) {
            gGlesFns.eglGetCurrentContext.store(fromFuncPtr<PfnEglGetCurrentContext>(sym),
                                                std::memory_order_release);
        }
        if (void* sym = dlsym(eglHandle, "eglGetCurrentSurface"); sym != nullptr) {
            gGlesFns.eglGetCurrentSurface.store(fromFuncPtr<PfnEglGetCurrentSurface>(sym),
                                                std::memory_order_release);
        }
    }

    if (void* sym = resolveGlHelper("glGetIntegerv"); sym != nullptr) {
        gGlesFns.glGetIntegerv.store(fromFuncPtr<PfnGlGetIntegerv>(sym), std::memory_order_release);
    }
    if (void* sym = resolveGlHelper("glGetFloatv"); sym != nullptr) {
        gGlesFns.glGetFloatv.store(fromFuncPtr<PfnGlGetFloatv>(sym), std::memory_order_release);
    }
    if (void* sym = resolveGlHelper("glGetBooleanv"); sym != nullptr) {
        gGlesFns.glGetBooleanv.store(fromFuncPtr<PfnGlGetBooleanv>(sym), std::memory_order_release);
    }
    if (void* sym = resolveGlHelper("glIsEnabled"); sym != nullptr) {
        gGlesFns.glIsEnabled.store(fromFuncPtr<PfnGlIsEnabled>(sym), std::memory_order_release);
    }
    if (void* sym = resolveGlHelper("glBindFramebuffer"); sym != nullptr) {
        gGlesFns.glBindFramebuffer.store(fromFuncPtr<PfnGlBindFramebuffer>(sym),
                                         std::memory_order_release);
    }
    if (void* sym = resolveGlHelper("glClearColor"); sym != nullptr) {
        gGlesFns.glClearColor.store(fromFuncPtr<PfnGlClearColor>(sym), std::memory_order_release);
    }
    if (void* sym = resolveGlHelper("glColorMask"); sym != nullptr) {
        gGlesFns.glColorMask.store(fromFuncPtr<PfnGlColorMask>(sym), std::memory_order_release);
    }
    if (void* sym = resolveGlHelper("glDisable"); sym != nullptr) {
        gGlesFns.glDisable.store(fromFuncPtr<PfnGlDisable>(sym), std::memory_order_release);
    }
    if (void* sym = resolveGlHelper("glEnable"); sym != nullptr) {
        gGlesFns.glEnable.store(fromFuncPtr<PfnGlEnable>(sym), std::memory_order_release);
    }
    if (void* sym = resolveGlHelper("glClear"); sym != nullptr) {
        gGlesFns.glClear.store(fromFuncPtr<PfnGlClear>(sym), std::memory_order_release);
    }

    if (!mEglSwapHookInstalled.load(std::memory_order_acquire) && eglHandle != nullptr) {
        if (void* symSwap = dlsym(eglHandle, "eglSwapBuffers"); symSwap != nullptr) {
            pl::memory::FuncPtr origRaw = nullptr;
            pl::memory::HookHandle handle(symSwap,
                                          toFuncPtr(&GraphicsHookDetours::detourEglSwapBuffers),
                                          &origRaw, pl::memory::HookPriority::Normal);
            if (handle.installed() && origRaw != nullptr) {
                gGlesFns.origEglSwapBuffers.store(fromFuncPtr<PfnEglSwapBuffers>(origRaw),
                                                  std::memory_order_release);
                mHandles.push_back(std::move(handle));
                mEglSwapHookInstalled.store(true, std::memory_order_release);
            } else {
                logger.warn("GraphicsHooks [EGL/GLES]: failed to hook eglSwapBuffers");
            }
        }
    }

    // Helper to hook a GL draw symbol across libGLESv2.so (slot 0) and libGLESv3.so (slot 1),
    // deduplicating identical target addresses.
    bool anyDrawInstalled = mGlesDrawHooksInstalled.load(std::memory_order_acquire);
    if (!anyDrawInstalled) {
        auto hookGlDrawSymbol = [&](const char* name, auto& origSlots, auto detour0, auto detour1) {
            void* sym0 = (glesV2Handle != nullptr) ? dlsym(glesV2Handle, name) : nullptr;
            void* sym1 = (glesV3Handle != nullptr) ? dlsym(glesV3Handle, name) : nullptr;
            if (sym0 != nullptr) {
                pl::memory::FuncPtr origRaw = nullptr;
                pl::memory::HookHandle handle(sym0, toFuncPtr(detour0), &origRaw,
                                              pl::memory::HookPriority::Normal);
                if (handle.installed() && origRaw != nullptr) {
                    using FnT = decltype(origSlots[0].load());
                    origSlots[0].store(fromFuncPtr<FnT>(origRaw), std::memory_order_release);
                    mHandles.push_back(std::move(handle));
                    anyDrawInstalled = true;
                }
            }
            if (sym1 != nullptr && sym1 != sym0) {
                pl::memory::FuncPtr origRaw = nullptr;
                pl::memory::HookHandle handle(sym1, toFuncPtr(detour1), &origRaw,
                                              pl::memory::HookPriority::Normal);
                if (handle.installed() && origRaw != nullptr) {
                    using FnT = decltype(origSlots[1].load());
                    origSlots[1].store(fromFuncPtr<FnT>(origRaw), std::memory_order_release);
                    mHandles.push_back(std::move(handle));
                    anyDrawInstalled = true;
                }
            }
        };

        hookGlDrawSymbol("glDrawElements", gGlesFns.origGlDrawElements,
                         &GraphicsHookDetours::detourGlDrawElements<0>,
                         &GraphicsHookDetours::detourGlDrawElements<1>);
        hookGlDrawSymbol("glDrawArrays", gGlesFns.origGlDrawArrays,
                         &GraphicsHookDetours::detourGlDrawArrays<0>,
                         &GraphicsHookDetours::detourGlDrawArrays<1>);
        hookGlDrawSymbol("glDrawElementsInstanced", gGlesFns.origGlDrawElementsInstanced,
                         &GraphicsHookDetours::detourGlDrawElementsInstanced<0>,
                         &GraphicsHookDetours::detourGlDrawElementsInstanced<1>);
        hookGlDrawSymbol("glDrawArraysInstanced", gGlesFns.origGlDrawArraysInstanced,
                         &GraphicsHookDetours::detourGlDrawArraysInstanced<0>,
                         &GraphicsHookDetours::detourGlDrawArraysInstanced<1>);
        mGlesDrawHooksInstalled.store(anyDrawInstalled, std::memory_order_release);
    }

    if (eglHandle != nullptr) {
        dlclose(eglHandle);
    }
    if (glesV2Handle != nullptr) {
        dlclose(glesV2Handle);
    }
    if (glesV3Handle != nullptr) {
        dlclose(glesV3Handle);
    }

    const bool eglActive = mEglSwapHookInstalled.load(std::memory_order_acquire);
    const bool drawActive = mGlesDrawHooksInstalled.load(std::memory_order_acquire);
    mGlesHooksInstalled.store(eglActive || drawActive, std::memory_order_release);
    if (eglActive || drawActive) {
        logger.info("GraphicsHooks [EGL/GLES]: active (egl_swap={}, gles_draw={}, "
                    "blackout_ready={})",
                    eglActive ? "on" : "off", drawActive ? "on" : "off",
                    gGlesFns.canPerformBlackoutClear() ? "true" : "false");
    }
}

HookInstallSummary GraphicsHooks::install(const OptimizerConfig& config,
                                          const MapsProbeResult& probe,
                                          pl::log::Logger& logger) {
    std::lock_guard<std::mutex> lock(mInstallMutex);

    mStopRequested.store(false, std::memory_order_release);
    mTelemetry.reset();
    configureRuntimePolicyLocked(config, probe);

    mHooksActive.store(true, std::memory_order_release);

    installVulkanHooksLocked(logger);
    installGlesHooksLocked(probe, logger);
    syncTelemetryContextLocked();

    HookInstallSummary summary{
        .vulkan_hooks_active = mVulkanHooksInstalled.load(std::memory_order_acquire),
        .gles_hooks_active = mGlesHooksInstalled.load(std::memory_order_acquire),
        .egl_swap_hook_active = mEglSwapHookInstalled.load(std::memory_order_acquire),
        .gles_draw_hooks_active = mGlesDrawHooksInstalled.load(std::memory_order_acquire),
        .gles_hooks_yielded = mGlesHooksYielded.load(std::memory_order_acquire),
        .installed_hook_count = mHandles.size(),
        .note = {},
    };

    if (!summary.vulkan_hooks_active && !summary.gles_hooks_active) {
        summary.note =
            summary.gles_hooks_yielded
                ? "No graphics hooks attached yet (glDraw* yielded; libEGL.so and libvulkan.so not yet loaded)"
                : "No graphics libraries loaded yet; eligible for post-grace late attach";
    } else if (summary.gles_hooks_yielded && summary.egl_swap_hook_active &&
               !summary.gles_draw_hooks_active) {
        summary.note = "Two-tier coexistence active: glDraw* and GL blackout yielded; "
                       "eglSwapBuffers telemetry/pacing active at Lowest priority";
    }
    return summary;
}

HookInstallSummary GraphicsHooks::tryLateAttach(const OptimizerConfig& config,
                                                const MapsProbeResult& probe,
                                                pl::log::Logger& logger) {
    (void)config;
    std::lock_guard<std::mutex> lock(mInstallMutex);
    if (mStopRequested.load(std::memory_order_acquire)) {
        return HookInstallSummary{};
    }

    mGlesHooksYielded.store(probe.coexistence.yield_gles_hooks, std::memory_order_release);

    if (!mVulkanHooksInstalled.load(std::memory_order_acquire)) {
        installVulkanHooksLocked(logger);
    }
    const bool needEgl = !mEglSwapHookInstalled.load(std::memory_order_acquire);
    const bool needGlesDraw =
        !probe.coexistence.yield_gles_hooks &&
        !mGlesDrawHooksInstalled.load(std::memory_order_acquire);
    if (needEgl || needGlesDraw) {
        installGlesHooksLocked(probe, logger);
    }

    syncTelemetryContextLocked();

    return HookInstallSummary{
        .vulkan_hooks_active = mVulkanHooksInstalled.load(std::memory_order_acquire),
        .gles_hooks_active = mGlesHooksInstalled.load(std::memory_order_acquire),
        .egl_swap_hook_active = mEglSwapHookInstalled.load(std::memory_order_acquire),
        .gles_draw_hooks_active = mGlesDrawHooksInstalled.load(std::memory_order_acquire),
        .gles_hooks_yielded = mGlesHooksYielded.load(std::memory_order_acquire),
        .installed_hook_count = mHandles.size(),
        .note = "Post-grace late-attach evaluation complete",
    };
}

void GraphicsHooks::uninstall(pl::log::Logger& logger) noexcept {
    try {
        // Phase 1: immediately turn all detours into instant pass-throughs and wake pacer
        // under mPacerMutex to prevent any lost-wakeup race on mPacerCv.
        mHooksActive.store(false, std::memory_order_release);
        mManualBlackoutRequested.store(false, std::memory_order_release);
        mHeadlessBypassEngaged.store(false, std::memory_order_release);
        mBypassDrawsActive.store(false, std::memory_order_release);
        mBlackoutClearActive.store(false, std::memory_order_release);
        mCurrentFrameIsPreview.store(false, std::memory_order_release);
        mCurrentFrameTargetFps.store(0, std::memory_order_release);
        mHeadlessDelayActive.store(false, std::memory_order_release);
        mHeadlessDelayRemainingSeconds.store(0, std::memory_order_release);
        mFirstEligiblePresentNs.store(0, std::memory_order_release);
        {
            std::lock_guard<std::mutex> pacerLock(mPacerMutex);
            mStopRequested.store(true, std::memory_order_release);
            mWakeEpoch.fetch_add(1, std::memory_order_acq_rel);
        }
        mPacerCv.notify_all();

        // Phase 2: brief bounded drain so no detour is mid-clear during unhook.
        for (int attempt = 0; attempt < 50; ++attempt) {
            if (mInFlightDetours.load(std::memory_order_acquire) <= 0) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        // Phase 3: unhook via verified pl::memory::HookHandle::reset() -> pl::memory::unhook().
        std::lock_guard<std::mutex> lock(mInstallMutex);
        const std::size_t count = mHandles.size();
        mHandles.clear();
        mVulkanHooksInstalled.store(false, std::memory_order_release);
        mGlesHooksInstalled.store(false, std::memory_order_release);
        mEglSwapHookInstalled.store(false, std::memory_order_release);
        mGlesDrawHooksInstalled.store(false, std::memory_order_release);
        mHeadlessDelayActive.store(false, std::memory_order_release);
        mHeadlessDelayRemainingSeconds.store(0, std::memory_order_release);
        mHeadlessBypassEngaged.store(false, std::memory_order_release);
        mManualBlackoutRequested.store(false, std::memory_order_release);
        mFirstEligiblePresentNs.store(0, std::memory_order_release);

        {
            std::lock_guard<std::mutex> rpLock(mRenderPassMutex);
            mRenderPassHasColor.clear();
        }

        syncTelemetryContextLocked();
        if (count > 0) {
            logger.info("GraphicsHooks: unhooked {} Layer 1 graphics detour(s) cleanly", count);
        }
    } catch (...) {
    }
}

void GraphicsHooks::setManualBlackout(bool enabled) noexcept {
    try {
        std::string effectiveProfile;
        HostConfig hostCfg{};
        {
            std::lock_guard<std::mutex> policyLock(mPolicyMutex);
            effectiveProfile = mEffectiveProfile;
            hostCfg = mHostConfig;
        }

        const bool effectiveEnabled =
            enabled && (effectiveProfile == "host") && hostCfg.headless_render_bypass;
        const bool prevManual =
            mManualBlackoutRequested.exchange(effectiveEnabled, std::memory_order_acq_rel);

        const int64_t nowNs = std::max<int64_t>(1, monotonicNowNs());
        // If exiting blackout in "delay" mode, restart the menu delay timer from now so the
        // user gets a full menu window instead of immediate re-blackout on the next present.
        if (!effectiveEnabled && hostCfg.trigger_mode == "delay") {
            mFirstEligiblePresentNs.store(nowNs, std::memory_order_release);
        }

        const int64_t firstNs = mFirstEligiblePresentNs.load(std::memory_order_acquire);
        const int64_t elapsedNs =
            (firstNs > 0 && nowNs >= firstNs) ? (nowNs - firstNs) : -1;
        const uint64_t presentIdx = mPresentCounter.load(std::memory_order_relaxed);

        const FrameAction action =
            decideFrameAction(effectiveProfile, hostCfg, presentIdx, elapsedNs, effectiveEnabled);
        mBypassDrawsActive.store(action.bypass_draws, std::memory_order_release);
        mBlackoutClearActive.store(action.perform_blackout_clear, std::memory_order_release);
        mCurrentFrameIsPreview.store(action.is_preview_frame, std::memory_order_release);
        mCurrentFrameTargetFps.store(action.target_present_fps, std::memory_order_release);

        const bool canBypass = mVulkanHooksInstalled.load(std::memory_order_acquire) ||
                               mGlesDrawHooksInstalled.load(std::memory_order_acquire);
        const bool hostBypassConfigured =
            (effectiveProfile == "host") && hostCfg.headless_render_bypass && canBypass;
        const bool nowEngaged =
            hostBypassConfigured && !action.delay_active &&
            (action.bypass_draws || action.is_preview_frame || action.target_present_fps > 0);
        const int delayRemaining = hostBypassConfigured ? action.delay_remaining_seconds : 0;

        mHeadlessDelayActive.store(hostBypassConfigured && action.delay_active,
                                   std::memory_order_release);
        mHeadlessDelayRemainingSeconds.store(delayRemaining, std::memory_order_release);
        const bool prevEngaged =
            mHeadlessBypassEngaged.exchange(nowEngaged, std::memory_order_acq_rel);

        if (prevManual != effectiveEnabled || prevEngaged != nowEngaged) {
            mTelemetry.resetSamplesOnly();
        }
        mTelemetry.setHostControlState(effectiveEnabled, hostCfg.trigger_mode);
        mTelemetry.setHeadlessState(nowEngaged, delayRemaining);

        // Reset pacer and interrupt any in-flight host sleep slice immediately (< 1 ms wake).
        {
            std::lock_guard<std::mutex> pacerLock(mPacerMutex);
            mFramePacer.reset();
            if (!effectiveEnabled || prevEngaged != nowEngaged) {
                mWakeEpoch.fetch_add(1, std::memory_order_acq_rel);
            }
        }
        mPacerCv.notify_all();
    } catch (...) {
    }
}

bool GraphicsHooks::isManualBlackoutActive() const noexcept {
    return mManualBlackoutRequested.load(std::memory_order_acquire);
}

bool GraphicsHooks::isHeadlessBypassEngaged() const noexcept {
    return mHeadlessBypassEngaged.load(std::memory_order_acquire);
}

bool GraphicsHooks::hasAnyBackendHooks() const noexcept {
    return mVulkanHooksInstalled.load(std::memory_order_acquire) ||
           mGlesHooksInstalled.load(std::memory_order_acquire);
}

bool GraphicsHooks::isVulkanActive() const noexcept {
    return mVulkanHooksInstalled.load(std::memory_order_acquire);
}

bool GraphicsHooks::isGlesActive() const noexcept {
    return mGlesHooksInstalled.load(std::memory_order_acquire);
}

bool GraphicsHooks::isEglSwapActive() const noexcept {
    return mEglSwapHookInstalled.load(std::memory_order_acquire);
}

bool GraphicsHooks::isGlesDrawActive() const noexcept {
    return mGlesDrawHooksInstalled.load(std::memory_order_acquire);
}

bool GraphicsHooks::isGlesYielded() const noexcept {
    return mGlesHooksYielded.load(std::memory_order_acquire);
}

TelemetrySnapshot GraphicsHooks::telemetrySnapshot() const { return mTelemetry.snapshot(); }

FrameAction GraphicsHooks::advanceFrameActionForPresent(uint64_t& outCompletedPresentIdx) noexcept {
    const uint64_t completed = mPresentCounter.fetch_add(1, std::memory_order_relaxed);
    outCompletedPresentIdx = completed;

    const int64_t nowNs = std::max<int64_t>(1, monotonicNowNs());
    int64_t firstNs = mFirstEligiblePresentNs.load(std::memory_order_acquire);
    if (firstNs == 0) {
        int64_t expected = 0;
        if (mFirstEligiblePresentNs.compare_exchange_strong(expected, nowNs,
                                                            std::memory_order_acq_rel,
                                                            std::memory_order_acquire)) {
            firstNs = nowNs;
        } else {
            firstNs = expected;
        }
    }
    const int64_t elapsedNs = (firstNs > 0 && nowNs >= firstNs) ? (nowNs - firstNs) : 0;

    std::string effectiveProfile;
    HostConfig hostCfg{};
    {
        std::lock_guard<std::mutex> policyLock(mPolicyMutex);
        effectiveProfile = mEffectiveProfile;
        hostCfg = mHostConfig;
    }

    const bool manualRequested = mManualBlackoutRequested.load(std::memory_order_acquire);
    const FrameAction nextAction =
        decideFrameAction(effectiveProfile, hostCfg, completed + 1, elapsedNs, manualRequested);
    mBypassDrawsActive.store(nextAction.bypass_draws, std::memory_order_release);
    mBlackoutClearActive.store(nextAction.perform_blackout_clear, std::memory_order_release);
    mCurrentFrameIsPreview.store(nextAction.is_preview_frame, std::memory_order_release);
    mCurrentFrameTargetFps.store(nextAction.target_present_fps, std::memory_order_release);

    const bool canBypass = mVulkanHooksInstalled.load(std::memory_order_acquire) ||
                           mGlesDrawHooksInstalled.load(std::memory_order_acquire);
    const bool hostBypassConfigured =
        (effectiveProfile == "host") && hostCfg.headless_render_bypass && canBypass;
    const bool headlessNowActive =
        hostBypassConfigured && !nextAction.delay_active &&
        (nextAction.bypass_draws || nextAction.is_preview_frame ||
         nextAction.target_present_fps > 0);
    const int delayRemaining = hostBypassConfigured ? nextAction.delay_remaining_seconds : 0;

    mHeadlessDelayActive.store(hostBypassConfigured && nextAction.delay_active,
                               std::memory_order_release);
    mHeadlessDelayRemainingSeconds.store(delayRemaining, std::memory_order_release);
    const bool prevHeadlessActive =
        mHeadlessBypassEngaged.exchange(headlessNowActive, std::memory_order_acq_rel);
    if (prevHeadlessActive != headlessNowActive) {
        mTelemetry.resetSamplesOnly();
        std::lock_guard<std::mutex> pacerLock(mPacerMutex);
        mFramePacer.reset();
    }
    mTelemetry.setHeadlessState(headlessNowActive, delayRemaining);
    return nextAction;
}

int64_t GraphicsHooks::paceCurrentFrame(int targetFps,
                                        bool preciseSpin,
                                        uint64_t wakeEpoch) noexcept {
    if (targetFps <= 0 || mStopRequested.load(std::memory_order_acquire) ||
        mWakeEpoch.load(std::memory_order_acquire) != wakeEpoch) {
        return 0;
    }

    try {
        const int64_t startNs = monotonicNowNs();
        WaitPlan plan{};
        {
            std::lock_guard<std::mutex> pacerLock(mPacerMutex);
            if (mStopRequested.load(std::memory_order_acquire) ||
                mWakeEpoch.load(std::memory_order_acquire) != wakeEpoch) {
                return 0;
            }
            plan = mFramePacer.computeWaitPlan(startNs, targetFps, preciseSpin);
        }

        if (plan.sleep_ns <= 0 && plan.spin_until_ns <= 0) {
            return 0;
        }

        // Hard safety ceiling: never wait more than kMaxSingleWaitNs (250 ms) in a single frame.
        const int64_t hardDeadlineNs = startNs + kMaxSingleWaitNs;
        const int64_t sleepTargetNs =
            std::min(startNs + std::max<int64_t>(0, plan.sleep_ns), hardDeadlineNs);

        auto shouldAbortWait = [this, wakeEpoch]() noexcept -> bool {
            return mStopRequested.load(std::memory_order_acquire) ||
                   mWakeEpoch.load(std::memory_order_acquire) != wakeEpoch;
        };

        if (plan.sleep_ns > 0) {
            std::unique_lock<std::mutex> waitLock(mPacerMutex);
            while (!shouldAbortWait()) {
                const int64_t now = monotonicNowNs();
                if (now >= sleepTargetNs) {
                    break;
                }
                const int64_t sliceNs =
                    std::min(sleepTargetNs - now, kInterruptibleSleepSliceNs);
                mPacerCv.wait_for(waitLock, std::chrono::nanoseconds(sliceNs), shouldAbortWait);
            }
        }

        if (plan.spin_until_ns > 0 && !shouldAbortWait()) {
            const int64_t spinDeadlineNs = std::min(plan.spin_until_ns, hardDeadlineNs);
            while (!shouldAbortWait() && monotonicNowNs() < spinDeadlineNs) {
                cpuRelax();
            }
        }

        const int64_t endNs = monotonicNowNs();
        return std::max<int64_t>(0, endNs - startNs);
    } catch (...) {
        return 0;
    }
}

} // namespace bo
