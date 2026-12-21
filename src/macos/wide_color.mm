#include <campello_widgets/ui/wide_color.hpp>

#import <Cocoa/Cocoa.h>

namespace systems::leal::campello_widgets
{
    bool screenShowsDisplayP3() noexcept
    {
        NSScreen* screen = NSScreen.mainScreen;
        return screen && [screen canRepresentDisplayGamut:NSDisplayGamutP3];
    }
} // namespace systems::leal::campello_widgets

#import "macos_window_internal.h"
#include <campello_widgets/ui/frame_timings.hpp>

systems::leal::campello_gpu::PixelFormat campello_widgets_macos_apply_wide_color(MTKView* view)
{
    namespace Widgets = systems::leal::campello_widgets;
    if (!Widgets::DisplayOptions::wide_color || !Widgets::screenShowsDisplayP3())
    {
        view.colorPixelFormat = MTLPixelFormatBGRA8Unorm;
        return systems::leal::campello_gpu::PixelFormat::bgra8unorm;
    }
    view.colorPixelFormat = MTLPixelFormatRGBA16Float;
    CGColorSpaceRef extended = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
    view.colorspace = extended;
    CGColorSpaceRelease(extended);
    return systems::leal::campello_gpu::PixelFormat::rgba16float;
}
