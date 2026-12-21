// Displays and full-screen windows on macOS, with real NSWindows on the
// machine's displays (one is enough). Checked by hand with a second display:
// opening on it by id; unplugging it moves the window and fires
// on_display_changed.

#include <gtest/gtest.h>
#include <campello_widgets/macos/platform_windowing.hpp>
#include <campello_widgets/ui/displays.hpp>
#include <campello_widgets/ui/canvas.hpp>
#include <campello_widgets/ui/paint_context.hpp>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/view.hpp>
#include <campello_widgets/ui/system_mouse_cursor.hpp>
#include <campello_widgets/widgets/window.hpp>

#include <campello_gpu/device.hpp>

#import <Cocoa/Cocoa.h>
#import <IOKit/pwr_mgt/IOPMLib.h>

#include <unistd.h>

#include <algorithm>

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

    /// Mode switches for the app's lifetime only take effect in a regular,
    /// activated app (a command-line process's are only reported): be one.
    void becomeARegularApp()
    {
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp activateIgnoringOtherApps:YES];
        for (int i = 0; i < 30 && !NSApp.isActive; ++i) spin(0.1);
        spin(0.5);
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
        becomeARegularApp();
        ASSERT_TRUE(cw::Displays::setMode(d.id, *other)) << d.name;
        spin(2.0);
        EXPECT_EQ(cw::Displays::find(d.id)->mode.id, other->id) << d.name;
        // Really refreshing at that rate, not only reporting it.
        EXPECT_NEAR(cw::Displays::find(d.id)->refresh_hz, other->refreshHz(), 0.5) << d.name;
        cw::Displays::restoreMode(d.id);
        spin(2.0);
        EXPECT_EQ(cw::Displays::find(d.id)->mode.id, d.mode.id) << d.name;
        EXPECT_NEAR(cw::Displays::find(d.id)->refresh_hz, d.refresh_hz, 0.5) << d.name;
        return;
    }
    GTEST_SKIP() << "no display offers another rate at its resolution";
}

// ---- Refresh-paced windows (CAMERA_SYNC_PROPOSAL.md) ----------------------

namespace
{
    /// A box that repaints every time it's asked (a show that moves).
    class Ticking : public cw::RenderBox
    {
    public:
        void performLayout() override { size_ = constraints_.constrain({10000.0f, 10000.0f}); }
        void performPaint(cw::PaintContext& context, const cw::Offset& offset) override
        {
            // Something to draw (an empty frame isn't presented), moving.
            cw::Paint paint;
            paint.color = cw::Color::fromRGB(paints % 2 ? 1.0f : 0.0f, 0.5f, 0.2f);
            context.canvas().drawRect(cw::Rect{offset.x, offset.y, 40.0f, 40.0f}, paint);
            ++paints;
        }
        int paints = 0;
    };
}

TEST_F(MacDisplays, APacedWindowDrawsOncePerRefreshForItsTargets)
{
    if (@available(macOS 14.0, *)) {} else GTEST_SKIP() << "needs macOS 14's view display links";
    // The display with the lowest rate: closest to a camera's.
    auto displays = cw::Displays::all();
    const auto target = *std::min_element(displays.begin(), displays.end(), [](const auto& a, const auto& b) {
        return a.mode.refreshHz() < b.mode.refreshHz();
    });
    controller_ = cw::WindowController::create(
        {.title = "paced test", .size = {320.0f, 200.0f}, .display = target.id, .refresh_paced = true});
    ASSERT_NE(controller_, nullptr);
    EXPECT_TRUE(controller_->isRefreshPaced());

    auto box = std::make_shared<Ticking>();
    controller_->platformWindow()->setRootRenderBox(box);
    controller_->show();
    cw::View* view = controller_->view();
    ASSERT_NE(view, nullptr);

    std::vector<cw::FrameTarget> targets;
    view->setPacedFrameCallback([&](const cw::FrameTarget& t) {
        targets.push_back(t);
        box->markNeedsPaint();
    });
    spin(1.0);  // on screen, and the pipeline's latency learned
    view->resetPacingStats();
    targets.clear();
    spin(2.0);

    const auto stats = view->pacingStats();
    const double hz  = cw::Displays::find(target.id)->mode.refreshHz();
    std::printf("  display %s at %.3f Hz: %zu paced frames, %llu shown, %llu missed, %llu late, %llu dropped, "
                "latency %u refreshes, measured %.4f Hz\n",
                target.name.c_str(), hz, targets.size(), (unsigned long long)stats.frames,
                (unsigned long long)stats.missed, (unsigned long long)stats.late,
                (unsigned long long)stats.dropped, stats.latency_refreshes, stats.measured_hz);

    // A frame per refresh, give or take the refreshes the busy test thread
    // skipped.
    ASSERT_GT(targets.size(), 2u);
    EXPECT_GT(double(targets.size()), 0.8 * 2.0 * hz);
    // Targets whole periods apart, refresh numbers counting up.
    for (std::size_t i = 1; i < targets.size(); ++i)
    {
        // The learned latency can change between frames: compare the
        // link's refreshes (refresh minus the latency).
        auto linkRefresh = [](const cw::FrameTarget& t) {
            return t.refresh - (t.present_ns - t.link_ns) / t.period_ns;
        };
        EXPECT_GT(linkRefresh(targets[i]), linkRefresh(targets[i - 1])) << i;
        const double gap     = double(targets[i].link_ns - targets[i - 1].link_ns);
        const double periods = double(linkRefresh(targets[i]) - linkRefresh(targets[i - 1]));
        EXPECT_NEAR(gap, periods * double(targets[i].period_ns), 0.05 * double(targets[i].period_ns)) << i;
        // The learned latency: whole refreshes after the link's next one.
        EXPECT_EQ((targets[i].present_ns - targets[i].link_ns) % targets[i].period_ns, 0u) << i;
    }
    // The display's measured rate is its mode's, and almost every frame
    // reached the display on the refresh it was drawn for.
    EXPECT_NEAR(stats.measured_hz, hz, 0.01 * hz);
    EXPECT_GT(stats.frames, targets.size() * 8 / 10);
    EXPECT_LT(stats.late, targets.size() / 10 + 2);
    EXPECT_LT(stats.missed, targets.size() / 10 + 2);
    EXPECT_EQ(view->frameTarget(), cw::FrameTarget{});  // outside a paced frame

    // Unpaced again: draws on request.
    controller_->setRefreshPaced(false);
    EXPECT_FALSE(controller_->isRefreshPaced());
    targets.clear();
    spin(0.2);
    EXPECT_TRUE(targets.empty());
}

// Camera sync end to end: a display switched to 24 Hz (if it offers it), a
// paced window on it. The display goes black for a moment, so only when
// asked (CAMPELLO_WIDGETS_SWITCH_MODES=1).
TEST_F(MacDisplays, APacedWindowOnADisplaySwitchedTo24Hz)
{
    if (!std::getenv("CAMPELLO_WIDGETS_SWITCH_MODES")) GTEST_SKIP() << "set CAMPELLO_WIDGETS_SWITCH_MODES=1";
    if (@available(macOS 14.0, *)) {} else GTEST_SKIP() << "needs macOS 14's view display links";
    for (const auto& d : cw::Displays::all())
    {
        std::optional<cw::DisplayMode> at24;
        for (const auto& m : cw::Displays::modes(d.id))
            if (m.width == d.mode.width && m.height == d.mode.height && m.refresh_num == 24 && m.refresh_den == 1)
                at24 = m;
        if (!at24) continue;
        becomeARegularApp();
        ASSERT_TRUE(cw::Displays::setMode(d.id, *at24)) << d.name;
        spin(2.0);

        controller_ = cw::WindowController::create(
            {.title = "paced 24", .size = {320.0f, 200.0f}, .display = d.id, .refresh_paced = true});
        ASSERT_NE(controller_, nullptr);
        auto box = std::make_shared<Ticking>();
        controller_->platformWindow()->setRootRenderBox(box);
        controller_->show();
        cw::View* view = controller_->view();
        int frames = 0;
        view->setPacedFrameCallback([&](const cw::FrameTarget&) {
            ++frames;
            box->markNeedsPaint();
        });
        spin(1.5);
        view->resetPacingStats();
        frames = 0;
        spin(5.0);
        const auto stats = view->pacingStats();
        std::printf("  %s at 24 Hz: %d paced frames in 5 s, %llu shown, %llu missed, %llu late, latency %u, "
                    "measured %.4f Hz\n",
                    d.name.c_str(), frames, (unsigned long long)stats.frames, (unsigned long long)stats.missed,
                    (unsigned long long)stats.late, stats.latency_refreshes, stats.measured_hz);
        controller_.reset();
        spin(0.1);
        cw::Displays::restoreMode(d.id);
        spin(2.0);

        EXPECT_NEAR(stats.measured_hz, 24.0, 0.05);
        EXPECT_NEAR(frames, 120, 6);
        EXPECT_LT(stats.missed, 3u);
        return;
    }
    GTEST_SKIP() << "no display offers 24 Hz at its resolution";
}
