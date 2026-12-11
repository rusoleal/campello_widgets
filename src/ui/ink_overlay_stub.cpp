// InkOverlay where there is no hardware ink layer (every platform but
// Android): unavailable, every call a no-op. See ink_overlay.hpp.
#if !defined(__ANDROID__)

#include <campello_widgets/ui/ink_overlay.hpp>

namespace systems::leal::campello_widgets
{
    namespace InkOverlay
    {
        bool isAvailable() { return false; }
        bool isFrontBuffered() { return false; }
        void stampCircle(Offset, float, const Color&) {}
        void stamp(Offset, float, float, const Color&) {}
        void setGpuRenderer(std::shared_ptr<campello_gpu::Device>, GpuRenderer) {}
        bool isGpu() { return false; }
        uint64_t present() { return 0; }
        void clear() {}
        void setDisplayedListener(std::function<void(uint64_t, uint64_t)>) {}
    }

    namespace detail
    {
        void setInkOverlayTarget(void*, void*, float, float, float) {}
    }
}

#endif
