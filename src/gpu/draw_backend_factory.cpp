#include <campello_widgets/ui/draw_backend_factory.hpp>

#if defined(__APPLE__)
#include "gpu/metal/metal_draw_backend.hpp"
#elif defined(_WIN32)
#include "windows/d3d_draw_backend.hpp"
#else
// Linux, Android and the web (campello_gpu's WebGPU device) all draw with
// the campello_gpu-based Vulkan backend.
#include "gpu/vulkan/vulkan_draw_backend.hpp"
#endif

namespace systems::leal::campello_widgets
{

std::unique_ptr<IDrawBackend> createDrawBackend(
    std::shared_ptr<campello_gpu::Device> device,
    Color bg_color,
    campello_gpu::PixelFormat pixel_format)
{
#if defined(__APPLE__)
    return std::make_unique<MetalDrawBackend>(std::move(device), bg_color, pixel_format);
#elif defined(_WIN32)
    return std::make_unique<D3DDrawBackend>(std::move(device), bg_color, pixel_format);
#else
    return std::make_unique<VulkanDrawBackend>(std::move(device), bg_color, pixel_format);
#endif
}

} // namespace systems::leal::campello_widgets
