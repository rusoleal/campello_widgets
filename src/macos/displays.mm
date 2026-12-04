// macOS Displays (src/ui/displays.cpp): NSScreen + CoreGraphics. Also the
// helpers platform_windowing.mm uses to put windows on displays and keep
// them awake.

#import "macos_window_internal.h"

#include "../ui/displays_platform.hpp"

#import <CoreGraphics/CoreGraphics.h>
#import <IOKit/pwr_mgt/IOPMLib.h>

namespace Widgets = ::systems::leal::campello_widgets;

namespace
{
    CGDirectDisplayID displayIdOf(NSScreen* screen)
    {
        NSNumber* number = screen.deviceDescription[@"NSScreenNumber"];
        return number ? static_cast<CGDirectDisplayID>(number.unsignedIntValue) : kCGNullDirectDisplay;
    }

    /// AppKit's coordinates (origin bottom-left of the primary display, y up)
    /// to the desktop's (origin top-left of the primary display, y down).
    Widgets::Rect toDesktop(NSRect r)
    {
        NSScreen* primary = NSScreen.screens.firstObject;
        const CGFloat top = primary ? NSMaxY(primary.frame) : NSMaxY(r);
        return {static_cast<float>(r.origin.x), static_cast<float>(top - NSMaxY(r)),
                static_cast<float>(r.size.width), static_cast<float>(r.size.height)};
    }
}

std::string campelloDisplayIdForScreen(NSScreen* screen)
{
    if (!screen) return {};
    const CGDirectDisplayID d = displayIdOf(screen);
    if (d == kCGNullDirectDisplay) return {};
    return Widgets::detail::hardwareDisplayId("mac", CGDisplayVendorNumber(d), CGDisplayModelNumber(d),
                                              CGDisplaySerialNumber(d), CGDisplayUnitNumber(d));
}

NSScreen* campelloScreenForDisplayId(const std::string& id)
{
    if (id.empty()) return nil;
    for (NSScreen* screen in NSScreen.screens)
        if (campelloDisplayIdForScreen(screen) == id) return screen;
    return nil;
}

void campelloKeepDisplayAwake(bool keep)
{
    static int               holders   = 0;
    static IOPMAssertionID   assertion = kIOPMNullAssertionID;
    if (keep)
    {
        if (holders++ == 0)
            IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn,
                                        CFSTR("campello_widgets: a window keeps its display awake"), &assertion);
    }
    else if (holders > 0 && --holders == 0 && assertion != kIOPMNullAssertionID)
    {
        IOPMAssertionRelease(assertion);
        assertion = kIOPMNullAssertionID;
    }
}

namespace systems::leal::campello_widgets::detail
{
    std::vector<DisplayInfo> platformDisplays()
    {
        std::vector<DisplayInfo> out;
        for (NSScreen* screen in NSScreen.screens)  // the primary (menu bar) one first
        {
            const CGDirectDisplayID d = displayIdOf(screen);
            DisplayInfo info;
            info.id                 = campelloDisplayIdForScreen(screen);
            info.name               = screen.localizedName ? screen.localizedName.UTF8String : "";
            info.bounds             = toDesktop(screen.frame);
            info.work_area          = toDesktop(screen.visibleFrame);
            info.device_pixel_ratio = static_cast<float>(screen.backingScaleFactor);
            info.refresh_hz         = campelloScreenRefreshHz(screen);
            info.primary            = CGDisplayIsMain(d) != 0;
            info.built_in           = CGDisplayIsBuiltin(d) != 0;
            if (CGDisplayModeRef mode = CGDisplayCopyDisplayMode(d))
            {
                info.pixel_width  = static_cast<uint32_t>(CGDisplayModeGetPixelWidth(mode));
                info.pixel_height = static_cast<uint32_t>(CGDisplayModeGetPixelHeight(mode));
                CGDisplayModeRelease(mode);
            }
            out.push_back(std::move(info));
        }
        return out;
    }

    void platformWatchDisplays(std::function<void()> changed)
    {
        auto callback = std::make_shared<std::function<void()>>(std::move(changed));
        // A display connecting sends several notifications: one call a burst.
        static bool pending = false;
        [NSNotificationCenter.defaultCenter
            addObserverForName:NSApplicationDidChangeScreenParametersNotification
                        object:nil
                         queue:NSOperationQueue.mainQueue
                    usingBlock:^(NSNotification*) {
                        if (pending) return;
                        pending = true;
                        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC),
                                       dispatch_get_main_queue(), ^{
                                           pending = false;
                                           (*callback)();
                                       });
                    }];
    }
}
