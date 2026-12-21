// macOS Displays (src/ui/displays.cpp): NSScreen + CoreGraphics. Also the
// helpers platform_windowing.mm uses to put windows on displays and keep
// them awake.

#import "macos_window_internal.h"

#include "../ui/displays_platform.hpp"

#import <CoreGraphics/CoreGraphics.h>
#import <IOKit/graphics/IOGraphicsTypes.h>
#import <IOKit/pwr_mgt/IOPMLib.h>

#include <map>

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

    /// A mode's id: its I/O Kit mode number and its logical size (scaled
    /// "looks like" modes can share the number).
    std::string modeId(CGDisplayModeRef mode)
    {
        return std::to_string(CGDisplayModeGetIODisplayModeID(mode)) + ":" +
               std::to_string(CGDisplayModeGetWidth(mode)) + "x" + std::to_string(CGDisplayModeGetHeight(mode));
    }

    Widgets::DisplayMode toMode(CGDisplayModeRef mode)
    {
        Widgets::DisplayMode m;
        m.width        = static_cast<uint32_t>(CGDisplayModeGetWidth(mode));
        m.height       = static_cast<uint32_t>(CGDisplayModeGetHeight(mode));
        m.pixel_width  = static_cast<uint32_t>(CGDisplayModeGetPixelWidth(mode));
        m.pixel_height = static_cast<uint32_t>(CGDisplayModeGetPixelHeight(mode));
        // Panels report 0 (they run at whatever they run at): 60, as AppKit
        // assumes.
        double hz = CGDisplayModeGetRefreshRate(mode);
        if (hz <= 0.0) hz = 60.0;
        const auto rate = Widgets::detail::refreshRational(hz);
        m.refresh_num = rate.num;
        m.refresh_den = rate.den;
        m.interlaced  = (CGDisplayModeGetIOFlags(mode) & kDisplayModeInterlacedFlag) != 0;
        m.id          = modeId(mode);
        return m;
    }

    CGDirectDisplayID displayForId(std::string_view id)
    {
        for (NSScreen* screen in NSScreen.screens)
            if (campelloDisplayIdForScreen(screen) == id) return displayIdOf(screen);
        return kCGNullDirectDisplay;
    }

    /// Every mode of `display`, duplicates included (the 24 Hz variants of
    /// a resolution are only listed with them). Release with CFRelease.
    CFArrayRef copyAllModes(CGDirectDisplayID display)
    {
        NSDictionary* options = @{(__bridge NSString*)kCGDisplayShowDuplicateLowResolutionModes : @YES};
        return CGDisplayCopyAllDisplayModes(display, (__bridge CFDictionaryRef)options);
    }

    /// The mode each display had before this app's first setMode() on it,
    /// by display id (retained).
    std::map<std::string, CGDisplayModeRef, std::less<>>& savedModes()
    {
        static std::map<std::string, CGDisplayModeRef, std::less<>> saved;
        return saved;
    }

    bool configure(CGDirectDisplayID display, CGDisplayModeRef mode)
    {
        CGDisplayConfigRef config = nullptr;
        if (CGBeginDisplayConfiguration(&config) != kCGErrorSuccess) return false;
        if (CGConfigureDisplayWithDisplayMode(config, display, mode, nullptr) != kCGErrorSuccess)
        {
            CGCancelDisplayConfiguration(config);
            return false;
        }
        // For this app only: the system restores the user's mode when the
        // app exits, a crash included.
        return CGCompleteDisplayConfiguration(config, kCGConfigureForAppOnly) == kCGErrorSuccess;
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
                info.mode         = toMode(mode);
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

    std::vector<DisplayMode> platformModes(std::string_view display_id)
    {
        std::vector<DisplayMode> out;
        const CGDirectDisplayID d = displayForId(display_id);
        if (d == kCGNullDirectDisplay) return out;
        CFArrayRef all = copyAllModes(d);
        if (!all) return out;
        for (CFIndex i = 0; i < CFArrayGetCount(all); ++i)
        {
            auto mode = (CGDisplayModeRef)CFArrayGetValueAtIndex(all, i);
            if (!CGDisplayModeIsUsableForDesktopGUI(mode)) continue;
            DisplayMode m = toMode(mode);
            bool seen = false;
            for (auto& o : out) seen = seen || o == m;
            if (!seen) out.push_back(std::move(m));
        }
        CFRelease(all);
        return out;
    }

    bool platformSetMode(std::string_view display_id, const DisplayMode& wanted)
    {
        const CGDirectDisplayID d = displayForId(display_id);
        if (d == kCGNullDirectDisplay || wanted.id.empty()) return false;
        CFArrayRef all = copyAllModes(d);
        if (!all) return false;
        CGDisplayModeRef found = nullptr;
        for (CFIndex i = 0; i < CFArrayGetCount(all) && !found; ++i)
        {
            auto mode = (CGDisplayModeRef)CFArrayGetValueAtIndex(all, i);
            if (CGDisplayModeIsUsableForDesktopGUI(mode) && modeId(mode) == wanted.id) found = mode;
        }
        bool ok = false;
        CGDisplayModeRef current = found ? CGDisplayCopyDisplayMode(d) : nullptr;
        if (found && current && modeId(current) == wanted.id)
            ok = true;  // already in it: reconfiguring would blank the display for nothing
        else if (found)
        {
            auto& saved = savedModes();
            const bool first = saved.find(display_id) == saved.end();
            if (first)
                if (current) saved.emplace(std::string(display_id), CGDisplayModeRetain(current));
            ok = configure(d, found);
            if (!ok && first)
            {
                auto it = saved.find(display_id);
                if (it != saved.end())
                {
                    CGDisplayModeRelease(it->second);
                    saved.erase(it);
                }
            }
        }
        if (current) CGDisplayModeRelease(current);
        CFRelease(all);
        // AppKit's NSApplicationDidChangeScreenParametersNotification tells
        // the subscribers.
        return ok;
    }

    void platformRestoreMode(std::string_view display_id)
    {
        auto& saved = savedModes();
        auto it = saved.find(display_id);
        if (it == saved.end()) return;
        const CGDirectDisplayID d = displayForId(display_id);
        if (d != kCGNullDirectDisplay) configure(d, it->second);
        CGDisplayModeRelease(it->second);
        saved.erase(it);
    }
}
