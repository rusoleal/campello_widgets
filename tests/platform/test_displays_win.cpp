// Displays and full-screen windows on Windows, with real windows on the
// machine's monitors (one is enough), as test_displays.mm on macOS. Checked by
// hand with a second monitor: opening on it by id; unplugging it moves the
// window and fires on_display_changed.

#if defined(_WIN32)

#include <gtest/gtest.h>
#include <campello_widgets/ui/displays.hpp>
#include <campello_widgets/widgets/window.hpp>
#include <campello_widgets/windows/platform_windowing.hpp>

#include <campello_gpu/device.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <string>

namespace cw  = systems::leal::campello_widgets;
namespace gpu = systems::leal::campello_gpu;

namespace
{
    /// Runs this thread's messages (the windows', the host's tasks) for a while.
    void spin(double seconds)
    {
        const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
        while (std::chrono::steady_clock::now() < until)
        {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(5);
        }
    }

    HWND windowTitled(const std::wstring& title) { return FindWindowW(nullptr, title.c_str()); }

    RECT windowRect(HWND hwnd)
    {
        RECT r{};
        GetWindowRect(hwnd, &r);
        return r;
    }

    bool sameRect(const RECT& a, const RECT& b)
    {
        return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
    }

    MONITORINFO monitorOf(HWND hwnd)
    {
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        return mi;
    }

    /// This thread's execution state, read by setting it to what it is.
    EXECUTION_STATE threadExecutionState()
    {
        const EXECUTION_STATE now = SetThreadExecutionState(ES_CONTINUOUS);
        SetThreadExecutionState(now ? now : ES_CONTINUOUS);
        return now;
    }

    bool keepsDisplayAwake() { return (threadExecutionState() & ES_DISPLAY_REQUIRED) != 0; }

    /// Whether Windows lets this process make a window topmost now: it may
    /// not, while another process has the front (a test run from a shell).
    bool canMakeTopmost()
    {
        const HWND probe = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr,
                                           nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!probe) return false;
        SetWindowPos(probe, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        const bool topmost = (GetWindowLongPtrW(probe, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        DestroyWindow(probe);
        return topmost;
    }

    /// Topmost, where Windows allows it at all (canMakeTopmost()).
    void expectTopmost(HWND hwnd)
    {
        if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) return;
        if (!canMakeTopmost())
        {
            std::printf("(Windows refuses topmost windows to this process now; not checked)\n");
            return;
        }
        ADD_FAILURE() << "a full-screen window is topmost";
    }

    cw::WindowOptions options(const std::string& title, cw::Size size)
    {
        cw::WindowOptions o;
        o.title = title;
        o.size  = size;
        return o;
    }

    class WinDisplays : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            if (GetSystemMetrics(SM_CMONITORS) == 0) GTEST_SKIP() << "no display";
            auto device = gpu::Device::createDefaultDevice(nullptr);
            if (!device) GTEST_SKIP() << "no GPU device";
            windowing_ = cw::createWin32PlatformWindowing(device);
            ASSERT_NE(windowing_, nullptr);
            cw::PlatformWindowing::setInstance(windowing_.get());
        }
        void TearDown() override
        {
            controller_.reset();
            spin(0.05);  // windows go on a later turn
            cw::PlatformWindowing::setInstance(nullptr);
        }

        std::unique_ptr<cw::PlatformWindowing> windowing_;
        std::shared_ptr<cw::WindowController>  controller_;
    };
}

TEST_F(WinDisplays, ListsTheConnectedDisplaysPrimaryFirst)
{
    const auto displays = cw::Displays::all();
    ASSERT_EQ(displays.size(), static_cast<size_t>(GetSystemMetrics(SM_CMONITORS)));
    EXPECT_TRUE(displays[0].primary);
    EXPECT_EQ(displays[0].bounds.x, 0.0f);
    EXPECT_EQ(displays[0].bounds.y, 0.0f);
    for (const auto& d : displays)
    {
        EXPECT_EQ(d.id.rfind("win:", 0), 0u) << d.id;
        EXPECT_FALSE(d.name.empty());
        EXPECT_GT(d.bounds.width, 0.0f);
        EXPECT_GT(d.pixel_width, 0u);
        EXPECT_GE(d.device_pixel_ratio, 1.0f);
        EXPECT_GT(d.refresh_hz, 0.0f);
        EXPECT_GE(d.work_area.y, d.bounds.y);
        EXPECT_LE(d.work_area.height, d.bounds.height);
    }
    // Ids are stable: the same again.
    const auto again = cw::Displays::all();
    ASSERT_EQ(again.size(), displays.size());
    for (size_t i = 0; i < displays.size(); ++i) EXPECT_EQ(again[i].id, displays[i].id);
}

TEST_F(WinDisplays, AFullScreenWindowCoversItsDisplay)
{
    const auto target = cw::Displays::all().back();
    auto o        = options("full screen test", {400.0f, 300.0f});
    o.display     = target.id;
    o.full_screen = true;
    controller_   = cw::WindowController::create(o);
    ASSERT_NE(controller_, nullptr);
    spin(0.1);
    const HWND hwnd = windowTitled(L"full screen test");
    ASSERT_NE(hwnd, nullptr);
    EXPECT_TRUE(IsWindowVisible(hwnd));
    EXPECT_TRUE(sameRect(windowRect(hwnd), monitorOf(hwnd).rcMonitor)) << "the whole monitor, task bar included";
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    EXPECT_TRUE(style & WS_POPUP);
    EXPECT_FALSE(style & WS_CAPTION);
    EXPECT_FALSE(style & WS_THICKFRAME);
    expectTopmost(hwnd);

    EXPECT_TRUE(controller_->isFullScreen());
    EXPECT_EQ(controller_->displayId(), target.id);
    EXPECT_NEAR(controller_->metrics().logical_size.width, target.bounds.width, 1.0f);
    EXPECT_NEAR(controller_->metrics().logical_size.height, target.bounds.height, 1.0f);
}

TEST_F(WinDisplays, LeavingFullScreenRestoresTheWindow)
{
    controller_ = cw::WindowController::create(options("restore test", {400.0f, 300.0f}));
    ASSERT_NE(controller_, nullptr);
    spin(0.1);
    const HWND hwnd = windowTitled(L"restore test");
    ASSERT_NE(hwnd, nullptr);
    const RECT     before = windowRect(hwnd);
    const LONG_PTR style  = GetWindowLongPtrW(hwnd, GWL_STYLE);

    controller_->setFullScreen(true);
    spin(0.1);
    EXPECT_TRUE(controller_->isFullScreen());
    EXPECT_TRUE(sameRect(windowRect(hwnd), monitorOf(hwnd).rcMonitor));
    expectTopmost(hwnd);

    controller_->setFullScreen(false);
    spin(0.1);
    EXPECT_FALSE(controller_->isFullScreen());
    EXPECT_TRUE(sameRect(windowRect(hwnd), before));
    EXPECT_EQ(GetWindowLongPtrW(hwnd, GWL_STYLE), style);
    EXPECT_FALSE(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST);
    EXPECT_NEAR(controller_->metrics().logical_size.width, 400.0f, 1.0f);
}

TEST_F(WinDisplays, OpensOnAChosenDisplay)
{
    // The last display: the primary when there's only one.
    const auto target = cw::Displays::all().back();
    auto o      = options("placed test", {320.0f, 200.0f});
    o.display   = target.id;
    controller_ = cw::WindowController::create(o);
    ASSERT_NE(controller_, nullptr);
    spin(0.1);
    EXPECT_EQ(controller_->displayId(), target.id);
    EXPECT_FALSE(controller_->isFullScreen());
    const HWND hwnd = windowTitled(L"placed test");
    ASSERT_NE(hwnd, nullptr);
    EXPECT_NEAR(controller_->metrics().logical_size.width, 320.0f, 1.0f);  // not full screen
    // Inside the display's work area.
    const RECT r = windowRect(hwnd), work = monitorOf(hwnd).rcWork;
    EXPECT_GE(r.left, work.left);
    EXPECT_LE(r.right, work.right);
    EXPECT_GE(r.top, work.top);
}

TEST_F(WinDisplays, AnUnknownDisplayIsThePlatformsChoice)
{
    auto o      = options("unknown test", {320.0f, 200.0f});
    o.display   = "win:0-0-0";
    controller_ = cw::WindowController::create(o);
    ASSERT_NE(controller_, nullptr);
    spin(0.1);
    EXPECT_FALSE(controller_->displayId().empty());
}

TEST_F(WinDisplays, KeepDisplayAwakeHoldsWhileTheWindowLives)
{
    if (keepsDisplayAwake()) GTEST_SKIP() << "something else on this thread already keeps the display awake";
    auto o               = options("awake test", {200.0f, 100.0f});
    o.keep_display_awake = true;
    controller_          = cw::WindowController::create(o);
    ASSERT_NE(controller_, nullptr);
    spin(0.05);
    EXPECT_TRUE(keepsDisplayAwake());
    controller_->destroy();
    spin(0.1);
    controller_.reset();
    EXPECT_FALSE(keepsDisplayAwake());
}

#endif // _WIN32
