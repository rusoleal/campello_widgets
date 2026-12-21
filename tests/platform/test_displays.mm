// Displays and full-screen windows on macOS, with real NSWindows on the
// machine's displays (one is enough). Checked by hand with a second display:
// opening on it by id; unplugging it moves the window and fires
// on_display_changed.

#include <gtest/gtest.h>
#include <campello_widgets/macos/platform_windowing.hpp>
#include <campello_widgets/ui/displays.hpp>
#include <campello_widgets/ui/system_mouse_cursor.hpp>
#include <campello_widgets/widgets/window.hpp>

#include <campello_gpu/device.hpp>

#import <Cocoa/Cocoa.h>
#import <IOKit/pwr_mgt/IOPMLib.h>

#include <unistd.h>

namespace cw  = systems::leal::campello_widgets;
namespace gpu = systems::leal::campello_gpu;

namespace
{
    NSWindow* windowTitled(const std::string& title)
    {
        NSString* t = [NSString stringWithUTF8String:title.c_str()];
        for (NSWindow* w in NSApp.windows)
            if ([w.title isEqualToString:t]) return w;
        return nil;
    }

    /// What the window server says about one of this process's windows
    /// (no screen-recording permission needed for our own).
    struct ServerWindow { bool on_screen = false; int layer = 0; CGRect bounds{}; };
    ServerWindow serverWindow(NSWindow* window)
    {
        ServerWindow out;
        NSArray* list = CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow,
                                                                     (CGWindowID)window.windowNumber));
        for (NSDictionary* w in list)
        {
            if ([w[(__bridge NSString*)kCGWindowNumber] integerValue] != window.windowNumber) continue;
            out.on_screen = [w[(__bridge NSString*)kCGWindowIsOnscreen] boolValue];
            out.layer     = [w[(__bridge NSString*)kCGWindowLayer] intValue];
            CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)w[(__bridge NSString*)kCGWindowBounds], &out.bounds);
        }
        return out;
    }

    void spin(double seconds)
    {
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
    }

    /// Whether this process holds a display-sleep assertion.
    bool holdsDisplayAssertion()
    {
        CFDictionaryRef byProcess = nullptr;
        if (IOPMCopyAssertionsByProcess(&byProcess) != kIOReturnSuccess || !byProcess) return false;
        NSDictionary* all = CFBridgingRelease(byProcess);
        NSArray* mine = all[@(getpid())];
        for (NSDictionary* a in mine)
            if ([a[(__bridge NSString*)kIOPMAssertionTypeKey]
                    isEqualToString:(__bridge NSString*)kIOPMAssertionTypePreventUserIdleDisplaySleep])
                return true;
        return false;
    }

    class MacDisplays : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            [NSApplication sharedApplication];
            if (NSScreen.screens.count == 0) GTEST_SKIP() << "no display";
            auto device = gpu::Device::createDefaultDevice(nullptr);
            if (!device) GTEST_SKIP() << "no GPU device";
            windowing_ = cw::createMacPlatformWindowing(device);
            cw::PlatformWindowing::setInstance(windowing_.get());
        }
        void TearDown() override
        {
            controller_.reset();
            spin(0.05);  // destroy() is posted to the run loop
            cw::PlatformWindowing::setInstance(nullptr);
        }

        std::unique_ptr<cw::PlatformWindowing> windowing_;
        std::shared_ptr<cw::WindowController>  controller_;
    };
}

TEST_F(MacDisplays, ListsTheConnectedDisplaysPrimaryFirst)
{
    const auto displays = cw::Displays::all();
    ASSERT_EQ(displays.size(), NSScreen.screens.count);
    EXPECT_TRUE(displays[0].primary);
    EXPECT_EQ(displays[0].bounds.x, 0.0f);
    EXPECT_EQ(displays[0].bounds.y, 0.0f);
    for (const auto& d : displays)
    {
        EXPECT_FALSE(d.id.empty());
        EXPECT_EQ(d.id.rfind("mac:", 0), 0u) << d.id;
        EXPECT_FALSE(d.name.empty());
        EXPECT_GT(d.bounds.width, 0.0f);
        EXPECT_GT(d.pixel_width, 0u);
        EXPECT_GE(d.device_pixel_ratio, 1.0f);
        EXPECT_GT(d.refresh_hz, 0.0f);
        // The work area is inside the display.
        EXPECT_GE(d.work_area.y, d.bounds.y);
        EXPECT_LE(d.work_area.height, d.bounds.height);
    }
    // Same ids on a second call.
    const auto again = cw::Displays::all();
    for (std::size_t i = 0; i < displays.size(); ++i) EXPECT_EQ(again[i].id, displays[i].id);
}

TEST_F(MacDisplays, AFullScreenWindowCoversItsDisplayAndStillTakesKeys)
{
    // The last display: a secondary one when connected.
    const auto target = cw::Displays::all().back();
    controller_ = cw::WindowController::create(
        {.title = "fullscreen test", .size = {400.0f, 300.0f}, .display = target.id, .full_screen = true});
    ASSERT_NE(controller_, nullptr);
    spin(0.1);

    NSWindow* window = windowTitled("fullscreen test");
    ASSERT_NE(window, nil);
    NSScreen* screen = NSScreen.screens.lastObject;
    EXPECT_TRUE(NSEqualRects(window.frame, screen.frame));
    EXPECT_EQ(window.styleMask, NSWindowStyleMaskBorderless);
    EXPECT_GT(window.level, NSMainMenuWindowLevel);
    EXPECT_GT(window.level, NSDockWindowLevel);
    EXPECT_TRUE(window.canBecomeKeyWindow);
    EXPECT_TRUE(window.collectionBehavior & NSWindowCollectionBehaviorCanJoinAllSpaces);

    EXPECT_TRUE(controller_->isFullScreen());
    EXPECT_EQ(controller_->displayId(), target.id);
    EXPECT_EQ(controller_->metrics().logical_size.width, target.bounds.width);
    EXPECT_EQ(controller_->metrics().logical_size.height, target.bounds.height);

    // As the window server sees it: shown, above the menu bar and the Dock,
    // exactly over the display (its coordinates are top-left based, like
    // DisplayInfo::bounds).
    const ServerWindow server = serverWindow(window);
    EXPECT_TRUE(server.on_screen);
    EXPECT_GT(server.layer, CGWindowLevelForKey(kCGMainMenuWindowLevelKey));
    EXPECT_GT(server.layer, CGWindowLevelForKey(kCGDockWindowLevelKey));
    EXPECT_EQ(server.bounds.origin.x, target.bounds.x);
    EXPECT_EQ(server.bounds.origin.y, target.bounds.y);
    EXPECT_EQ(server.bounds.size.width, target.bounds.width);
    EXPECT_EQ(server.bounds.size.height, target.bounds.height);
}

TEST_F(MacDisplays, LeavingFullScreenRestoresTheWindow)
{
    controller_ = cw::WindowController::create({.title = "restore test", .size = {400.0f, 300.0f}});
    ASSERT_NE(controller_, nullptr);
    spin(0.1);
    NSWindow* window = windowTitled("restore test");
    ASSERT_NE(window, nil);
    const NSRect before = window.frame;
    const NSWindowStyleMask style = window.styleMask;

    controller_->setFullScreen(true);
    spin(0.1);
    EXPECT_TRUE(controller_->isFullScreen());
    EXPECT_TRUE(NSEqualRects(window.frame, window.screen.frame));

    controller_->setFullScreen(false);
    spin(0.1);
    EXPECT_FALSE(controller_->isFullScreen());
    EXPECT_TRUE(NSEqualRects(window.frame, before));
    EXPECT_EQ(window.styleMask, style);
    EXPECT_EQ(window.level, NSNormalWindowLevel);
    EXPECT_EQ(controller_->metrics().logical_size.width, 400.0f);
}

TEST_F(MacDisplays, OpensOnAChosenDisplay)
{
    // The last display: the primary when there's only one.
    const auto target = cw::Displays::all().back();
    controller_ = cw::WindowController::create({.title = "placed test", .size = {320.0f, 200.0f}, .display = target.id});
    ASSERT_NE(controller_, nullptr);
    spin(0.1);
    EXPECT_EQ(controller_->displayId(), target.id);
    EXPECT_FALSE(controller_->isFullScreen());
    NSWindow* window = windowTitled("placed test");
    ASSERT_NE(window, nil);
    EXPECT_EQ(window.frame.size.width, 320.0);  // not full screen
    // Inside the display's work area, per the window server.
    const ServerWindow server = serverWindow(window);
    EXPECT_TRUE(server.on_screen);
    EXPECT_GE(server.bounds.origin.x, target.work_area.x);
    EXPECT_LE(server.bounds.origin.x + server.bounds.size.width, target.work_area.x + target.work_area.width);
    EXPECT_GE(server.bounds.origin.y, target.work_area.y);
}

TEST_F(MacDisplays, AnUnknownDisplayIsThePlatformsChoice)
{
    controller_ = cw::WindowController::create({.title = "unknown test", .size = {320.0f, 200.0f}, .display = "mac:0-0-0"});
    ASSERT_NE(controller_, nullptr);
    spin(0.1);
    EXPECT_FALSE(controller_->displayId().empty());
}

TEST_F(MacDisplays, KeepDisplayAwakeHoldsAnAssertionWhileTheWindowLives)
{
    if (holdsDisplayAssertion()) GTEST_SKIP() << "something else in this process already holds one";
    controller_ = cw::WindowController::create({.title = "awake test", .size = {200.0f, 100.0f}, .keep_display_awake = true});
    ASSERT_NE(controller_, nullptr);
    spin(0.05);
    EXPECT_TRUE(holdsDisplayAssertion());
    controller_->destroy();
    spin(0.1);
    controller_.reset();
    EXPECT_FALSE(holdsDisplayAssertion());
}

// ---- Display modes (CAMERA_SYNC_PROPOSAL.md) ------------------------------

TEST_F(MacDisplays, ListsEachDisplaysModesWithItsCurrentOne)
{
    for (const auto& d : cw::Displays::all())
    {
        EXPECT_FALSE(d.mode.id.empty()) << d.name;
        EXPECT_EQ(d.mode.pixel_width, d.pixel_width);
        EXPECT_GT(d.mode.refresh_num, 0u);
        const auto modes = cw::Displays::modes(d.id);
        ASSERT_FALSE(modes.empty()) << d.name;
        bool current = false;
        for (std::size_t i = 0; i < modes.size(); ++i)
        {
            EXPECT_FALSE(modes[i].id.empty());
            EXPECT_GT(modes[i].pixel_width, 0u);
            EXPECT_GT(modes[i].refreshHz(), 0.0);
            for (std::size_t j = 0; j < i; ++j) EXPECT_NE(modes[i], modes[j]) << "a duplicate";
            current = current || modes[i].id == d.mode.id;
        }
        EXPECT_TRUE(current) << d.name << ": its current mode " << d.mode.id << " isn't listed";
    }
    EXPECT_TRUE(cw::Displays::modes("mac:0-0-0").empty());
}

TEST_F(MacDisplays, SettingTheCurrentModeKeepsItAndUnknownModesAreRefused)
{
    const auto d = cw::Displays::all().front();
    EXPECT_TRUE(cw::Displays::setMode(d.id, d.mode));
    EXPECT_EQ(cw::Displays::find(d.id)->mode.id, d.mode.id);
    cw::Displays::restoreMode(d.id);
    EXPECT_EQ(cw::Displays::find(d.id)->mode.id, d.mode.id);

    cw::DisplayMode unknown = d.mode;
    unknown.id = "0:0x0";
    EXPECT_FALSE(cw::Displays::setMode(d.id, unknown));
    EXPECT_FALSE(cw::Displays::setMode("mac:0-0-0", d.mode));
}

// Switches a real display to another refresh rate and back: the display goes
// black for a moment, so only when asked (CAMPELLO_WIDGETS_SWITCH_MODES=1).
TEST_F(MacDisplays, SwitchesARealDisplaysRefreshRateAndBack)
{
    if (!std::getenv("CAMPELLO_WIDGETS_SWITCH_MODES")) GTEST_SKIP() << "set CAMPELLO_WIDGETS_SWITCH_MODES=1";
    for (const auto& d : cw::Displays::all())
    {
        // The same resolution at another rate, 24 Hz or 50 Hz if offered.
        std::optional<cw::DisplayMode> other;
        for (const auto& m : cw::Displays::modes(d.id))
            if (m.width == d.mode.width && m.height == d.mode.height && m.pixel_width == d.mode.pixel_width &&
                m.refreshHz() != d.mode.refreshHz() && (!other || m.refreshHz() < other->refreshHz()))
                other = m;
        if (!other) continue;
        ASSERT_TRUE(cw::Displays::setMode(d.id, *other)) << d.name;
        spin(2.0);
        EXPECT_EQ(cw::Displays::find(d.id)->mode.id, other->id) << d.name;
        cw::Displays::restoreMode(d.id);
        spin(2.0);
        EXPECT_EQ(cw::Displays::find(d.id)->mode.id, d.mode.id) << d.name;
        return;
    }
    GTEST_SKIP() << "no display offers another rate at its resolution";
}
