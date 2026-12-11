// SurfaceControl is Android 29+ (crop and buffer transform 31+) and the
// library builds for older devices: its functions are weak references
// (__ANDROID_UNAVAILABLE_SYMBOLS_ARE_WEAK__, android.cmake), null where the
// device lacks them, and the layer is used only on Android 31+ (inkEnsure),
// so every call below is guarded by that one check.
#pragma clang diagnostic ignored "-Wunguarded-availability"

#include <campello_widgets/ui/ink_overlay.hpp>

#include <campello_gpu/command_buffer.hpp>
#include <campello_gpu/command_encoder.hpp>
#include <campello_gpu/device.hpp>
#include <campello_gpu/fence.hpp>
#include <campello_gpu/texture.hpp>

#include <android/api-level.h>
#include <android/native_activity.h>
#include <jni.h>
#include <dlfcn.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/surface_control.h>
#include <android/sync.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

// Android hardware ink layer (see ink_overlay.hpp): a child ASurfaceControl
// of the window holding one RGBA AHardwareBuffer, drawn on the CPU.
//
// - The input handler only queues stamps (stampCircle + present). An ink
//   thread blends them into a CPU shadow copy, copies the changed rectangle
//   into the buffer and commits it: locking a gralloc buffer, its cache flush
//   and the transaction cost ~2 ms per update, which on the main thread
//   starves pen input. Updates queued while the thread is busy merge into one.
// - The buffer is kept in the panel's orientation with a buffer transform,
//   and the layer is cropped to the inked area and hidden while empty: a
//   rotated or full-window translucent layer pushes the whole screen to GPU
//   composition on some devices (Galaxy Tab S7 FE), instead of a display
//   overlay plane.
// - With AHARDWAREBUFFER_USAGE_FRONT_BUFFER (Android 13+, where supported)
//   the buffer may be scanned out while it is written.

#define INK_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "campello_widgets", __VA_ARGS__)

namespace systems::leal::campello_widgets
{
    namespace ink_overlay_impl
    {
        struct InkDirty
        {
            int32_t left = INT32_MAX, top = INT32_MAX, right = INT32_MIN, bottom = INT32_MIN;
            bool empty() const { return right <= left || bottom <= top; }
            void add(int32_t l, int32_t t, int32_t r, int32_t b)
            {
                left = std::min(left, l); top = std::min(top, t);
                right = std::max(right, r); bottom = std::max(bottom, b);
            }
            void add(const InkDirty& o) { if (!o.empty()) add(o.left, o.top, o.right, o.bottom); }
            bool operator==(const InkDirty&) const = default;
        };

        struct Stamp { float x, y, r, rot; float c[4]; };  // buffer space, premultiplied

        struct InkOverlayState
        {
            // Main thread.
            ANativeWindow*    window   = nullptr;
            ANativeActivity*  activity = nullptr;
            jobject           java_control = nullptr;  // global ref, Java-created layer
            float             dpr      = 1.0f;
            float             origin_x = 0.0f;
            float             origin_y = 0.0f;
            bool              failed   = false;  // creation failed for this window: don't retry
            bool              front    = false;  // AHARDWAREBUFFER_USAGE_FRONT_BUFFER
            int32_t           win_w    = 0;      // window size the buffer was made for
            int32_t           win_h    = 0;
            int               quarter  = 0;      // buffer transform: quarter turns clockwise the
                                                 // compositor applies to get window orientation
            uint64_t          updates  = 0;      // present() count

            // Set on the main thread with the ink thread stopped; read by both.
            ASurfaceControl*  control  = nullptr;
            AHardwareBuffer*  buffer   = nullptr;
            uint32_t          width    = 0;
            uint32_t          height   = 0;
            uint32_t          stride   = 0;      // in pixels

            // Queue, under queue_mutex: main thread -> ink thread.
            std::mutex              queue_mutex;
            std::condition_variable queue_cv;
            std::vector<Stamp>      queued;      // stamps since the last present()
            std::vector<Stamp>      submitted;   // presented, for the ink thread
            InkDirty                queued_damage, submitted_damage;  // buffer space
            InkDirty                crop;        // window space: inked area, padded
            bool                    clear_requested = false;
            bool                    work         = false;
            bool                    quit         = false;
            uint64_t                update       = 0;  // newest presented update

            // Ink thread.
            std::thread             thread;
            std::vector<uint32_t>   shadow;      // CPU copy (width x height) blended into, then
                                                 // copied out: the buffer is never read back
            InkDirty                ink;         // area holding ink (buffer space)
            InkDirty                cropped;     // crop last sent
            bool                    shown = false;  // the layer is visible (hidden while empty)

            // GPU mode (setGpuRenderer): set on the main thread, used by the
            // ink thread (which isn't running while they change).
            std::shared_ptr<campello_gpu::Device>  gpu_device;
            InkOverlay::GpuRenderer                gpu_renderer;
            bool                                   gpu = false;   // this buffer is drawn on the GPU
            std::shared_ptr<campello_gpu::Texture> gpu_target;
            bool                                   gpu_needs_clear = false;  // contents still undefined
            // Submissions whose wait timed out (a busy GPU): kept until they
            // finish, since dropping a fence frees its command buffer and
            // what it uses while the GPU still runs it (a GPU fault on Adreno).
            std::vector<std::shared_ptr<campello_gpu::Fence>> gpu_pending;
        };

        InkOverlayState& inkState()
        {
            static InkOverlayState s;
            return s;
        }

        void inkThreadMain();

        void stopInkThread(InkOverlayState& s)
        {
            if (!s.thread.joinable()) return;
            {
                std::lock_guard<std::mutex> lock(s.queue_mutex);
                s.quit = true;
            }
            s.queue_cv.notify_one();
            s.thread.join();
            s.quit = false;
        }

        void inkRelease()
        {
            InkOverlayState& s = inkState();
            stopInkThread(s);
            if (s.control)
            {
                // Detach from the window, so it stops showing right away.
                ASurfaceTransaction* tx = ASurfaceTransaction_create();
                ASurfaceTransaction_reparent(tx, s.control, nullptr);
                ASurfaceTransaction_apply(tx);
                ASurfaceTransaction_delete(tx);
                ASurfaceControl_release(s.control);
            }
            if (s.java_control && s.activity)
            {
                JNIEnv* env = nullptr;
                if (s.activity->vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK)
                {
                    jclass cls = env->GetObjectClass(s.java_control);
                    jmethodID rel = env->GetMethodID(cls, "release", "()V");
                    if (rel) env->CallVoidMethod(s.java_control, rel);
                    if (env->ExceptionCheck()) env->ExceptionClear();
                    env->DeleteLocalRef(cls);
                    env->DeleteGlobalRef(s.java_control);
                }
            }
            s.java_control = nullptr;
            if (s.buffer) AHardwareBuffer_release(s.buffer);
            s.control = nullptr;
            s.buffer  = nullptr;
            s.width = s.height = s.stride = 0;
            s.win_w = s.win_h = 0;
            s.queued.clear();
            s.submitted.clear();
            s.queued_damage = s.submitted_damage = s.crop = InkDirty{};
            s.clear_requested = s.work = false;
            s.shadow.clear();
            s.shadow.shrink_to_fit();
            s.gpu_target.reset();
            s.gpu = false;
            s.ink = s.cropped = InkDirty{};
            s.shown = false;
        }

        // The layer as a child of the window, built in Java: the window
        // surface of a NativeActivity can't parent one natively
        // (ASurfaceControl_createFromWindow fails on it). SurfaceControl.Builder
        // (API 29) + View.getRootSurfaceControl().buildReparentTransaction()
        // (API 33), then ASurfaceControl_fromJava() (API 34).
        ASurfaceControl* createViaJava(InkOverlayState& s)
        {
            using FromJava = ASurfaceControl* (*)(JNIEnv*, jobject);
            static auto from_java = reinterpret_cast<FromJava>(dlsym(RTLD_DEFAULT, "ASurfaceControl_fromJava"));
            if (!from_java || !s.activity) return nullptr;
            JNIEnv* env = nullptr;
            if (s.activity->vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return nullptr;
            auto fail = [&](const char* what) -> ASurfaceControl* {
                if (env->ExceptionCheck()) { env->ExceptionDescribe(); env->ExceptionClear(); }
                INK_LOGI("ink overlay: %s failed", what);
                return nullptr;
            };

            // SurfaceControl sc = new SurfaceControl.Builder().setName(..).setOpaque(false).build();
            jclass builder_cls = env->FindClass("android/view/SurfaceControl$Builder");
            if (!builder_cls) return fail("SurfaceControl.Builder");
            jobject builder = env->NewObject(builder_cls, env->GetMethodID(builder_cls, "<init>", "()V"));
            jstring name = env->NewStringUTF("campello_ink");
            env->CallObjectMethod(builder, env->GetMethodID(builder_cls, "setName",
                "(Ljava/lang/String;)Landroid/view/SurfaceControl$Builder;"), name);
            env->CallObjectMethod(builder, env->GetMethodID(builder_cls, "setOpaque",
                "(Z)Landroid/view/SurfaceControl$Builder;"), JNI_FALSE);
            jobject sc = env->CallObjectMethod(builder, env->GetMethodID(builder_cls, "build",
                "()Landroid/view/SurfaceControl;"));
            env->DeleteLocalRef(name);
            env->DeleteLocalRef(builder);
            env->DeleteLocalRef(builder_cls);
            if (env->ExceptionCheck() || !sc) return fail("SurfaceControl.Builder.build");

            // activity.getWindow().getDecorView().getRootSurfaceControl()
            //     .buildReparentTransaction(sc).apply();
            jobject act = s.activity->clazz;
            jclass act_cls = env->GetObjectClass(act);
            jobject win = env->CallObjectMethod(act, env->GetMethodID(act_cls, "getWindow", "()Landroid/view/Window;"));
            env->DeleteLocalRef(act_cls);
            if (env->ExceptionCheck() || !win) return fail("getWindow");
            jclass win_cls = env->GetObjectClass(win);
            jobject decor = env->CallObjectMethod(win, env->GetMethodID(win_cls, "getDecorView", "()Landroid/view/View;"));
            env->DeleteLocalRef(win_cls);
            env->DeleteLocalRef(win);
            if (env->ExceptionCheck() || !decor) return fail("getDecorView");
            jclass view_cls = env->FindClass("android/view/View");
            jmethodID get_root = env->GetMethodID(view_cls, "getRootSurfaceControl",
                                                  "()Landroid/view/AttachedSurfaceControl;");
            env->DeleteLocalRef(view_cls);
            if (env->ExceptionCheck() || !get_root) { env->DeleteLocalRef(decor); return fail("getRootSurfaceControl lookup"); }
            jobject root = env->CallObjectMethod(decor, get_root);
            env->DeleteLocalRef(decor);
            if (env->ExceptionCheck() || !root) return fail("getRootSurfaceControl");
            jclass root_cls = env->FindClass("android/view/AttachedSurfaceControl");
            jobject tx = env->CallObjectMethod(root, env->GetMethodID(root_cls, "buildReparentTransaction",
                "(Landroid/view/SurfaceControl;)Landroid/view/SurfaceControl$Transaction;"), sc);
            env->DeleteLocalRef(root_cls);
            env->DeleteLocalRef(root);
            if (env->ExceptionCheck() || !tx) return fail("buildReparentTransaction");
            jclass tx_cls = env->GetObjectClass(tx);
            env->CallVoidMethod(tx, env->GetMethodID(tx_cls, "apply", "()V"));
            env->DeleteLocalRef(tx_cls);
            env->DeleteLocalRef(tx);
            if (env->ExceptionCheck()) return fail("Transaction.apply");

            ASurfaceControl* control = from_java(env, sc);
            if (!control) { env->DeleteLocalRef(sc); return fail("ASurfaceControl_fromJava"); }
            s.java_control = env->NewGlobalRef(sc);
            env->DeleteLocalRef(sc);
            return control;
        }

        // The display's rotation from its natural orientation, in quarter
        // turns (Display.getRotation()), or 0 if unknown.
        int displayRotation(InkOverlayState& s)
        {
            if (!s.activity) return 0;
            JNIEnv* env = nullptr;
            if (s.activity->vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return 0;
            jobject act = s.activity->clazz;
            jclass act_cls = env->GetObjectClass(act);
            jobject wm = env->CallObjectMethod(act, env->GetMethodID(act_cls, "getWindowManager",
                                                                    "()Landroid/view/WindowManager;"));
            env->DeleteLocalRef(act_cls);
            if (env->ExceptionCheck() || !wm) { env->ExceptionClear(); return 0; }
            jclass wm_cls = env->FindClass("android/view/WindowManager");
            jobject display = env->CallObjectMethod(wm, env->GetMethodID(wm_cls, "getDefaultDisplay",
                                                                        "()Landroid/view/Display;"));
            env->DeleteLocalRef(wm_cls);
            env->DeleteLocalRef(wm);
            if (env->ExceptionCheck() || !display) { env->ExceptionClear(); return 0; }
            jclass d_cls = env->FindClass("android/view/Display");
            const jint rot = env->CallIntMethod(display, env->GetMethodID(d_cls, "getRotation", "()I"));
            env->DeleteLocalRef(d_cls);
            env->DeleteLocalRef(display);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
            return (int)rot & 3;
        }

        // Window pixel -> buffer pixel, for the buffer's pre-rotation.
        void toBuffer(const InkOverlayState& s, float x, float y, float& u, float& v)
        {
            switch (s.quarter)
            {
            case 1:  u = y;                    v = (float)s.win_w - x; break;
            case 2:  u = (float)s.win_w - x;   v = (float)s.win_h - y; break;
            case 3:  u = (float)s.win_h - y;   v = x;                  break;
            default: u = x;                    v = y;                  break;
            }
        }

        // Creates the layer and buffer for the current window size if needed.
        bool inkEnsure()
        {
            InkOverlayState& s = inkState();
            if (!s.window || s.failed || android_get_device_api_level() < 31) return false;
            const int32_t w = ANativeWindow_getWidth(s.window);
            const int32_t h = ANativeWindow_getHeight(s.window);
            if (w <= 0 || h <= 0) return false;
            if (s.buffer && s.win_w == w && s.win_h == h) return true;
            inkRelease();

            // The buffer is kept in the panel's own orientation (pre-rotated),
            // with a buffer transform that turns it back: the compositor then
            // needn't rotate it, which a display overlay plane may not be able
            // to do for a CPU-written buffer.
            s.quarter = (4 - displayRotation(s)) & 3;
            const bool swap = (s.quarter & 1) != 0;
            AHardwareBuffer_Desc desc{};
            desc.width  = (uint32_t)(swap ? h : w);
            desc.height = (uint32_t)(swap ? w : h);
            desc.layers = 1;
            desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
            // GPU mode renders into the buffer; the CPU mode writes it.
            const bool want_gpu = s.gpu_renderer && s.gpu_device && s.gpu_device->supportsAHardwareBufferImport();
            const uint64_t base = (want_gpu ? AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT
                                            : AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN) |
                                  AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY |
                                  // When the layer isn't on an overlay plane the
                                  // compositor samples it on the GPU (and blacks
                                  // it out without this).
                                  AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
            desc.usage = base | AHARDWAREBUFFER_USAGE_FRONT_BUFFER;
            s.front = android_get_device_api_level() >= 33 && AHardwareBuffer_isSupported(&desc);
            if (!s.front) desc.usage = base;
            if (AHardwareBuffer_allocate(&desc, &s.buffer) != 0)
            {
                s.buffer = nullptr;
                s.failed = true;
                INK_LOGI("ink overlay: no buffer");
                return false;
            }
            if (want_gpu)
            {
                s.gpu_target = s.gpu_device->createTextureFromAHardwareBuffer(
                    s.buffer, static_cast<campello_gpu::TextureUsage>(
                                  (int)campello_gpu::TextureUsage::renderTarget |
                                  (int)campello_gpu::TextureUsage::textureBinding));
                if (!s.gpu_target)
                {
                    // Can't render into it: start over on the CPU.
                    INK_LOGI("ink overlay: GPU target failed, CPU mode");
                    inkRelease();
                    s.gpu_renderer = nullptr;
                    return inkEnsure();
                }
                s.gpu = true;
                s.gpu_needs_clear = true;
            }
            AHardwareBuffer_Desc real{};
            AHardwareBuffer_describe(s.buffer, &real);
            s.width  = real.width;
            s.height = real.height;
            s.stride = real.stride;
            s.win_w  = w;
            s.win_h  = h;
            if (!s.gpu) s.shadow.assign((size_t)s.width * s.height, 0u);

            s.control = ASurfaceControl_createFromWindow(s.window, "campello_ink");
            if (!s.control) s.control = createViaJava(s);
            if (!s.control)
            {
                inkRelease();
                s.failed = true;
                INK_LOGI("ink overlay: no surface control");
                return false;
            }

            // Start fully transparent (GPU mode: cleared by the first render pass).
            void* ptr = nullptr;
            if (!s.gpu && AHardwareBuffer_lock(s.buffer, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, nullptr, &ptr) == 0)
            {
                std::memset(ptr, 0, (size_t)s.stride * s.height * 4);
                AHardwareBuffer_unlock(s.buffer, nullptr);
            }
            INK_LOGI("ink overlay: %ux%u, quarter turns %d, front buffer %s, %s", s.width, s.height, s.quarter,
                     s.front ? "yes" : "no", s.gpu ? "GPU" : "CPU");
            s.thread = std::thread(inkThreadMain);
            return true;
        }

        using Listener = std::function<void(uint64_t, uint64_t)>;
        std::mutex& listenerMutex() { static std::mutex m; return m; }
        std::shared_ptr<Listener>& listenerSlot() { static std::shared_ptr<Listener> l; return l; }
        std::shared_ptr<Listener> displayedListener()
        {
            std::lock_guard<std::mutex> lock(listenerMutex());
            return listenerSlot();
        }

        // When the present fence signalled: the time the update reached the display.
        uint64_t fenceTime(int fd)
        {
            pollfd p{fd, POLLIN, 0};
            if (poll(&p, 1, 200) <= 0) return 0;
            struct sync_file_info* info = sync_file_info(fd);
            if (!info) return 0;
            uint64_t t = 0;
            const struct sync_fence_info* f = sync_get_fence_info(info);
            for (uint32_t i = 0; i < info->num_fences; ++i) t = std::max<uint64_t>(t, f[i].timestamp_ns);
            sync_file_info_free(info);
            return t;
        }

        // Binder thread.
        void onTransactionComplete(void* context, ASurfaceTransactionStats* stats)
        {
            auto listener = displayedListener();
            if (!listener) return;
            const uint64_t update = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(context));
            uint64_t t = 0;
            const int fd = ASurfaceTransactionStats_getPresentFenceFd(stats);
            if (fd >= 0) { t = fenceTime(fd); close(fd); }
            // Updates merged into a later one in the same refresh report no
            // times: they are skipped.
            const int64_t latch = ASurfaceTransactionStats_getLatchTime(stats);
            if (t == 0 && latch > 0) t = (uint64_t)latch;
            if (t != 0) (*listener)(update, t);
        }
        // Draws the queued stamps: filled circles, premultiplied "source
        // over", 1-pixel antialiased edge, into the shadow copy.
        void rasterize(InkOverlayState& s, const std::vector<Stamp>& stamps)
        {
            auto* px = reinterpret_cast<uint8_t*>(s.shadow.data());
            for (const auto& st : stamps)
            {
                const int32_t x0 = std::max(0, (int32_t)std::floor(st.x - st.r - 1.0f));
                const int32_t y0 = std::max(0, (int32_t)std::floor(st.y - st.r - 1.0f));
                const int32_t x1 = std::min((int32_t)s.width,  (int32_t)std::ceil(st.x + st.r + 1.0f));
                const int32_t y1 = std::min((int32_t)s.height, (int32_t)std::ceil(st.y + st.r + 1.0f));
                for (int32_t y = y0; y < y1; ++y)
                {
                    uint8_t* row = px + ((size_t)y * s.width) * 4;
                    const float dy = (float)y + 0.5f - st.y;
                    for (int32_t x = x0; x < x1; ++x)
                    {
                        const float dx = (float)x + 0.5f - st.x;
                        const float cov = std::clamp(st.r + 0.5f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
                        if (cov <= 0.0f) continue;
                        uint8_t* p = row + (size_t)x * 4;
                        const float inv = 1.0f - st.c[3] * cov;
                        for (int k = 0; k < 4; ++k)
                            p[k] = (uint8_t)std::lround(st.c[k] * cov * 255.0f + p[k] * inv);
                    }
                }
            }
        }
        // Copies rectangle r of the shadow into the buffer.
        bool copyOut(InkOverlayState& s, const InkDirty& r)
        {
            const ARect rect{r.left, r.top, r.right, r.bottom};
            void* ptr = nullptr;
            if (AHardwareBuffer_lock(s.buffer, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, &rect, &ptr) != 0)
                return false;
            auto* dst = static_cast<uint32_t*>(ptr);
            const size_t n = (size_t)(r.right - r.left) * 4;
            for (int32_t y = r.top; y < r.bottom; ++y)
                std::memcpy(dst + (size_t)y * s.stride + r.left, s.shadow.data() + (size_t)y * s.width + r.left, n);
            AHardwareBuffer_unlock(s.buffer, nullptr);
            return true;
        }
        // One update: the clear and stamps presented since the last one.
        void inkUpdate(InkOverlayState& s, bool clear, const std::vector<Stamp>& stamps,
                       InkDirty damage, const InkDirty& crop, uint64_t update)
        {
            if (s.gpu)
            {
                if (clear) { damage.add(s.ink); s.ink = InkDirty{}; }
                const bool clear_now = clear || s.gpu_needs_clear;
                if (clear_now || !stamps.empty())
                {
                    std::vector<InkStamp> gpu_stamps;
                    gpu_stamps.reserve(stamps.size());
                    for (const auto& st : stamps)
                        gpu_stamps.push_back({st.x, st.y, st.r, st.rot, {st.c[0], st.c[1], st.c[2], st.c[3]}});
                    // Drawn and finished before the buffer goes to the
                    // compositor (it reads it with no fence of ours).
                    std::erase_if(s.gpu_pending, [](const auto& f) { return f->isSignaled(); });
                    auto encoder = s.gpu_device->createCommandEncoder();
                    if (!encoder) return;
                    // Inverse of toBuffer(), then window pixels -> logical.
                    const float W = (float)s.win_w, H = (float)s.win_h, k = 1.0f / s.dpr;
                    float m[6];
                    switch (s.quarter)
                    {
                    case 1:  { const float a[6] = {0, -1, W, 1, 0, 0}; std::memcpy(m, a, sizeof m); break; }
                    case 2:  { const float a[6] = {-1, 0, W, 0, -1, H}; std::memcpy(m, a, sizeof m); break; }
                    case 3:  { const float a[6] = {0, 1, 0, -1, 0, H}; std::memcpy(m, a, sizeof m); break; }
                    default: { const float a[6] = {1, 0, 0, 0, 1, 0}; std::memcpy(m, a, sizeof m); break; }
                    }
                    for (int i = 0; i < 3; ++i) { m[i] *= k; m[3 + i] *= k; }
                    m[2] -= s.origin_x * k;
                    m[5] -= s.origin_y * k;
                    s.gpu_renderer(*encoder, s.gpu_target, gpu_stamps, clear_now, m);
                    auto commands = encoder->finish();
                    auto fence = s.gpu_device->createFence();
                    if (!commands || !fence) return;
                    s.gpu_device->submit(commands, fence);
                    if (!fence->wait(100'000'000ull)) s.gpu_pending.push_back(fence);
                    s.gpu_needs_clear = false;
                }
            }
            else
            {
                if (clear && !s.ink.empty())
                {
                    const size_t bytes = (size_t)(s.ink.right - s.ink.left) * 4;
                    for (int32_t y = s.ink.top; y < s.ink.bottom; ++y)
                        std::memset(s.shadow.data() + (size_t)y * s.width + s.ink.left, 0, bytes);
                    damage.add(s.ink);
                    s.ink = InkDirty{};
                }
                rasterize(s, stamps);
            }
            InkDirty fresh;
            for (const auto& st : stamps)
                fresh.add(std::max(0, (int32_t)std::floor(st.x - st.r - 1.0f)),
                          std::max(0, (int32_t)std::floor(st.y - st.r - 1.0f)),
                          std::min((int32_t)s.width,  (int32_t)std::ceil(st.x + st.r + 1.0f)),
                          std::min((int32_t)s.height, (int32_t)std::ceil(st.y + st.r + 1.0f)));
            s.ink.add(fresh);
            if (!s.gpu && !damage.empty() && !copyOut(s, damage)) return;

            const bool visible = !s.ink.empty();
            if (!visible && !s.shown) return;

            ASurfaceTransaction* tx = ASurfaceTransaction_create();
            ASurfaceTransaction_setBuffer(tx, s.control, s.buffer, -1);
            if (!damage.empty())
            {
                const ARect r{damage.left, damage.top, damage.right, damage.bottom};
                ASurfaceTransaction_setDamageRegion(tx, s.control, &r, 1);
            }
            if (visible && !crop.empty() && !(crop == s.cropped))
            {
                const ARect c{crop.left, crop.top, crop.right, crop.bottom};
                ASurfaceTransaction_setCrop(tx, s.control, c);
                s.cropped = crop;
            }
            if (visible != s.shown)
            {
                ASurfaceTransaction_setVisibility(tx, s.control, visible ? ASURFACE_TRANSACTION_VISIBILITY_SHOW
                                                                         : ASURFACE_TRANSACTION_VISIBILITY_HIDE);
                ASurfaceTransaction_setZOrder(tx, s.control, 1);
                static const int32_t kTransform[4] = {0, ANATIVEWINDOW_TRANSFORM_ROTATE_90,
                                                      ANATIVEWINDOW_TRANSFORM_ROTATE_180,
                                                      ANATIVEWINDOW_TRANSFORM_ROTATE_270};
                ASurfaceTransaction_setBufferTransform(tx, s.control, kTransform[s.quarter]);
                ASurfaceTransaction_setBufferTransparency(tx, s.control,
                                                         ASURFACE_TRANSACTION_TRANSPARENCY_TRANSLUCENT);
                s.shown = visible;
            }
            if (update != 0 && displayedListener())
                ASurfaceTransaction_setOnComplete(tx, reinterpret_cast<void*>(static_cast<uintptr_t>(update)),
                                                  &onTransactionComplete);
            ASurfaceTransaction_apply(tx);
            ASurfaceTransaction_delete(tx);
        }

        void inkThreadMain()
        {
            InkOverlayState& s = inkState();
            std::vector<Stamp> stamps;
            for (;;)
            {
                bool clear = false;
                InkDirty damage, crop;
                uint64_t update = 0;
                {
                    std::unique_lock<std::mutex> lock(s.queue_mutex);
                    s.queue_cv.wait(lock, [&] { return s.quit || s.work; });
                    if (s.quit) return;
                    stamps.clear();
                    stamps.swap(s.submitted);
                    damage = s.submitted_damage;
                    s.submitted_damage = InkDirty{};
                    crop   = s.crop;
                    clear  = s.clear_requested;
                    s.clear_requested = false;
                    update = s.update;
                    s.work = false;
                }
                inkUpdate(s, clear, stamps, damage, crop, update);
            }
        }
    } // namespace ink_overlay_impl
    using namespace ink_overlay_impl;

    namespace InkOverlay
    {
        bool isAvailable()
        {
            return inkEnsure();
        }

        bool isFrontBuffered()
        {
            return inkEnsure() && inkState().front;
        }

        void setGpuRenderer(std::shared_ptr<campello_gpu::Device> device, GpuRenderer renderer)
        {
            InkOverlayState& s = inkState();
            // The ink thread uses the renderer and device: stop it (and drop
            // the layer, whose buffer depends on the mode) before changing
            // them. The next stamp creates a new layer.
            if (s.buffer)
            {
                ANativeWindow* window = s.window;
                inkRelease();
                s.window = window;
            }
            s.gpu_device   = renderer ? std::move(device) : nullptr;
            s.gpu_renderer = std::move(renderer);
        }

        bool isGpu()
        {
            return inkEnsure() && inkState().gpu;
        }

        void stampCircle(Offset center, float radius, const Color& color)
        {
            stamp(center, radius, 0.0f, color);
        }

        void stamp(Offset center, float radius, float rotation, const Color& color)
        {
            if (!inkEnsure()) return;
            InkOverlayState& s = inkState();
            float cx = 0, cy = 0;
            const float wx = s.origin_x + center.x * s.dpr, wy = s.origin_y + center.y * s.dpr;
            toBuffer(s, wx, wy, cx, cy);
            // A rotated square dab reaches √2 × radius: bounds use that.
            const float r  = radius * s.dpr * (s.gpu ? 1.4143f : 1.0f);
            // The buffer is turned against the window: a clockwise window
            // rotation is the same rotation minus that turn in the buffer.
            const float rot = rotation - (float)s.quarter * 1.5707964f;
            const int32_t x0 = std::max(0, (int32_t)std::floor(cx - r - 1.0f));
            const int32_t y0 = std::max(0, (int32_t)std::floor(cy - r - 1.0f));
            const int32_t x1 = std::min((int32_t)s.width,  (int32_t)std::ceil(cx + r + 1.0f));
            const int32_t y1 = std::min((int32_t)s.height, (int32_t)std::ceil(cy + r + 1.0f));
            if (x1 <= x0 || y1 <= y0) return;
            const float ca = std::clamp(color.a, 0.0f, 1.0f);
            std::lock_guard<std::mutex> lock(s.queue_mutex);
            s.queued.push_back({cx, cy, radius * s.dpr, rot,
                                {std::clamp(color.r, 0.0f, 1.0f) * ca, std::clamp(color.g, 0.0f, 1.0f) * ca,
                                 std::clamp(color.b, 0.0f, 1.0f) * ca, ca}});
            s.queued_damage.add(x0, y0, x1, y1);
            // The layer's crop, in window space, padded so it changes rarely.
            const float pad = r + 64.0f;
            s.crop.add(std::max(0, (int32_t)std::floor(wx - pad)), std::max(0, (int32_t)std::floor(wy - pad)),
                       std::min(s.win_w, (int32_t)std::ceil(wx + pad)), std::min(s.win_h, (int32_t)std::ceil(wy + pad)));
        }

        uint64_t present()
        {
            InkOverlayState& s = inkState();
            if (!s.buffer || !s.control) return 0;
            uint64_t update = 0;
            {
                std::lock_guard<std::mutex> lock(s.queue_mutex);
                if (s.queued.empty() && !s.clear_requested) return 0;
                s.submitted.insert(s.submitted.end(), s.queued.begin(), s.queued.end());
                s.queued.clear();
                s.submitted_damage.add(s.queued_damage);
                s.queued_damage = InkDirty{};
                update = s.update = ++s.updates;
                s.work = true;
            }
            s.queue_cv.notify_one();
            return update;
        }

        void setDisplayedListener(std::function<void(uint64_t, uint64_t)> listener)
        {
            std::lock_guard<std::mutex> lock(listenerMutex());
            listenerSlot() = listener
                ? std::make_shared<std::function<void(uint64_t, uint64_t)>>(std::move(listener))
                : nullptr;
        }

        void clear()
        {
            InkOverlayState& s = inkState();
            if (!s.buffer || !s.control) return;
            {
                // Ink not yet drawn is dropped; the ink thread clears the rest.
                std::lock_guard<std::mutex> lock(s.queue_mutex);
                s.queued.clear();
                s.submitted.clear();
                s.queued_damage = s.submitted_damage = s.crop = InkDirty{};
                s.clear_requested = true;
                s.update = ++s.updates;
                s.work = true;
            }
            s.queue_cv.notify_one();
        }
    } // namespace InkOverlay

    namespace detail
    {
        void setInkOverlayTarget(void* native_window, void* activity, float dpr,
                                 float origin_x, float origin_y)
        {
            InkOverlayState& s = inkState();
            auto* window = static_cast<ANativeWindow*>(native_window);
            if (window != s.window)
            {
                inkRelease();
                s.window = window;
                s.failed = false;
            }
            if (activity) s.activity = static_cast<ANativeActivity*>(activity);
            s.dpr      = dpr > 0.0f ? dpr : 1.0f;
            s.origin_x = origin_x;
            s.origin_y = origin_y;
        }
    }

} // namespace systems::leal::campello_widgets
