// Windows PlatformWindowing (Phase 17, multi-window): native windows opened
// through WindowController / the Window widget. Each one is a Win32Window
// (an HWND with its own View, campello_gpu Surface and Renderer) sharing the
// main window's GPU device and UI thread.
//
//   regular  WS_OVERLAPPEDWINDOW, unowned unless a parent is given.
//   dialog   captioned, owned by its parent (stays above it, no taskbar
//            button), centred on it.
//   modal    additionally disables its owner (EnableWindow), the Win32 modal
//            idiom: clicks on the owner flash and activate the modal.
//   popup    borderless WS_POPUP tool window with a drop shadow, owned,
//            placed relative to the owner's client area; closes when it
//            loses activation.
//
// Any kind can open on a chosen display (WindowOptions::display) and cover
// it (full_screen: a borderless window over the whole monitor, task bar
// included, not DXGI's exclusive mode), as FULLSCREEN_DISPLAYS_PROPOSAL.md.

#include "win32_host.hpp"
#include "displays_win32.hpp"

#include <campello_widgets/ui/displays.hpp>
#include <campello_widgets/windows/platform_windowing.hpp>
#include <campello_widgets/ui/view.hpp>
#include <campello_widgets/ui/render_box.hpp>

#include <cstdint>

namespace systems::leal::campello_widgets::win32
{
    namespace
    {
        class WinPlatformWindow;

        HWND ownerHwnd(PlatformWindow* parent, const WindowOptions& options);

        /// Windows that keep their displays awake while shown; the thread's
        /// execution state asks for the display while any does.
        int g_awake_windows = 0;

        void keepAwake(bool on)
        {
            g_awake_windows += on ? 1 : -1;
            if (on && g_awake_windows == 1)
                SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
            else if (!on && g_awake_windows == 0)
                SetThreadExecutionState(ES_CONTINUOUS);
        }

        class WinPlatformWindow final : public PlatformWindow
        {
        public:
            explicit WinPlatformWindow(const WindowOptions& options)
                : view_(std::make_unique<View>())
                , kind_(options.kind)
            {
                WindowConfig config;
                config.title     = options.title;
                config.size      = options.size;
                config.position  = options.position;
                config.kind      = options.kind;
                config.owner     = ownerHwnd(options.parent, options);
                config.resizable = options.resizable && options.kind != WindowKind::popup;
                window_ = std::make_unique<Win32Window>(*view_, config);

                window_->on_close = [this] {
                    auto callback = on_close_requested;  // may destroy `this`
                    if (callback) callback();
                };
                window_->on_metrics_changed = [this] {
                    auto callback = on_metrics_changed;
                    if (callback) callback();
                };
                if (kind_ == WindowKind::popup)
                {
                    // A menu closes when the user goes elsewhere.
                    window_->on_deactivated = [this] {
                        auto callback = on_close_requested;
                        if (callback) callback();
                    };
                }

                if (options.modal && config.owner)
                {
                    disabled_owner_ = config.owner;
                    EnableWindow(disabled_owner_, FALSE);
                }

                keep_awake_ = options.keep_display_awake;
                if (hwnd())
                {
                    if (!options.display.empty()) placeOnDisplay(options.display, options.position);
                    if (options.full_screen) setFullScreen(true, options.display);
                    last_display_ = displayId();
                }
                window_->on_placement_changed = [this] { placementChanged(); };
                // Windows may ignore a background process's topmost request
                // (it did for a test run from a shell): ask again whenever
                // the app comes to the front.
                window_->on_app_activated = [this] {
                    if (full_screen_ && hwnd())
                        SetWindowPos(hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                };
                displays_subscription_ = Displays::subscribe([this] { placementChanged(); });
            }

            ~WinPlatformWindow() override
            {
                Displays::unsubscribe(displays_subscription_);
                if (awake_) keepAwake(false);
                // Re-enable the owner first, so Windows hands activation back
                // to it when this window goes away.
                if (disabled_owner_ && IsWindow(disabled_owner_)) EnableWindow(disabled_owner_, TRUE);
                const bool was_active = window_ && GetActiveWindow() == window_->hwnd();
                const HWND owner      = disabled_owner_;
                window_.reset();  // before the View it points at
                if (was_active && owner && IsWindow(owner)) SetActiveWindow(owner);
                view_.reset();
            }

            bool valid() const { return window_ && window_->hwnd() && window_->hasSurface(); }
            HWND hwnd() const { return window_ ? window_->hwnd() : nullptr; }

            View&      view() override { return *view_; }
            WindowKind kind() const override { return kind_; }

            void setRootRenderBox(std::shared_ptr<RenderBox> root) override
            {
                window_->setRoot(std::move(root));
            }

            void setTitle(const std::string& title) override { window_->setTitle(title); }
            void setSize(Size logical_size) override { window_->setLogicalSize(logical_size); }

            WindowMetrics metrics() const override
            {
                WindowMetrics m;
                m.logical_size       = window_->logicalSize();
                m.device_pixel_ratio = window_->devicePixelRatio();
                return m;
            }

            void show() override
            {
                window_->show(/*activate=*/true);
                // Topmost again: a process's first windows can have it
                // dropped while hidden (a full-screen window opened with
                // WindowOptions::full_screen, in a test run from a shell).
                if (full_screen_)
                    SetWindowPos(hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                if (keep_awake_ && !awake_)
                {
                    awake_ = true;
                    keepAwake(true);
                }
            }

            void setFullScreen(bool full_screen, const std::string& display) override
            {
                const HWND h = hwnd();
                if (!h) return;
                if (full_screen)
                {
                    // Its display if given and connected, else the one it is on.
                    MONITORINFO mi = { sizeof(mi) };
                    RECT        bounds{};
                    if (const auto target = monitorForDisplay(display))
                        bounds = target->bounds;
                    else if (GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
                        bounds = mi.rcMonitor;
                    else
                        return;
                    if (!full_screen_)
                    {
                        saved_style_ = GetWindowLongPtrW(h, GWL_STYLE);
                        saved_placement_.length = sizeof(saved_placement_);
                        GetWindowPlacement(h, &saved_placement_);
                    }
                    full_screen_ = true;
                    window_->setCoversMonitor(true);
                    window_->setPlaced();
                    const LONG_PTR style =
                        (saved_style_ & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW)) | WS_POPUP;
                    SetWindowLongPtrW(h, GWL_STYLE, style);
                    // Topmost, so the task bar stays under it while another
                    // window (the operator's) has the focus.
                    SetWindowPos(h, HWND_TOPMOST, bounds.left, bounds.top, bounds.right - bounds.left,
                                 bounds.bottom - bounds.top, SWP_FRAMECHANGED | SWP_NOACTIVATE);
                }
                else if (full_screen_)
                {
                    full_screen_ = false;
                    window_->setCoversMonitor(false);
                    SetWindowLongPtrW(h, GWL_STYLE, saved_style_);
                    SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED | SWP_NOACTIVATE);
                    SetWindowPlacement(h, &saved_placement_);
                }
                placementChanged();
            }

            bool isFullScreen() const override { return full_screen_; }

            std::string displayId() const override
            {
                const HWND h = hwnd();
                return h ? displayIdForMonitor(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST)) : std::string();
            }

            void requestClose() override
            {
                // Same path as the close button (asynchronous, see WM_CLOSE).
                if (HWND h = hwnd()) PostMessageW(h, WM_CLOSE, 0, 0);
            }

        private:
            /// Centred in `display`'s work area, or at `position` (logical
            /// pixels) from its top-left.
            void placeOnDisplay(const std::string& display, const std::optional<Offset>& position)
            {
                const auto target = monitorForDisplay(display);
                if (!target) return;  // not connected: where Windows puts it
                const HWND h = hwnd();
                // Onto that monitor first, so the window takes its DPI (and
                // size) before it is placed.
                SetWindowPos(h, nullptr, target->work_area.left, target->work_area.top, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                RECT wr{};
                GetWindowRect(h, &wr);
                const int w = wr.right - wr.left, ht = wr.bottom - wr.top;
                int x = 0, y = 0;
                if (position)
                {
                    const float scale = static_cast<float>(GetDpiForWindow(h)) / 96.0f;
                    x = target->bounds.left + static_cast<int>(position->x * scale);
                    y = target->bounds.top + static_cast<int>(position->y * scale);
                }
                else
                {
                    const RECT& a = target->work_area;
                    x = a.left + ((a.right - a.left) - w) / 2;
                    y = a.top + ((a.bottom - a.top) - ht) / 2;
                }
                SetWindowPos(h, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                window_->setPlaced();
            }

            /// After a move or a change of displays: a full-screen window
            /// covers the monitor it is on now (Windows moves windows off a
            /// display that goes away), and a change of display is reported.
            void placementChanged()
            {
                const HWND h = hwnd();
                if (!h) return;
                if (full_screen_)
                {
                    MONITORINFO mi = { sizeof(mi) };
                    if (GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
                    {
                        const RECT& b = mi.rcMonitor;
                        SetWindowPos(h, HWND_TOPMOST, b.left, b.top, b.right - b.left, b.bottom - b.top,
                                     SWP_NOACTIVATE);
                    }
                }
                const std::string now = displayId();
                if (now == last_display_) return;
                last_display_ = now;
                auto callback = on_display_changed;  // may destroy `this`
                if (callback) callback();
            }

            std::unique_ptr<View>        view_;
            WindowKind                   kind_;
            std::unique_ptr<Win32Window> window_;
            HWND                         disabled_owner_ = nullptr;
            bool                         full_screen_    = false;
            LONG_PTR                     saved_style_    = 0;
            WINDOWPLACEMENT              saved_placement_{};
            bool                         keep_awake_     = false;
            bool                         awake_          = false;
            std::string                  last_display_;
            std::uint64_t                displays_subscription_ = 0;
        };

        HWND ownerHwnd(PlatformWindow* parent, const WindowOptions& options)
        {
            if (auto* win = dynamic_cast<WinPlatformWindow*>(parent)) return win->hwnd();
            // Dialogs, popups and modal windows without a parent belong to the
            // main (runApp) window.
            const bool needs_owner = options.kind == WindowKind::dialog ||
                                     options.kind == WindowKind::popup || options.modal;
            if (!needs_owner) return nullptr;
            if (Win32Window* main = Win32Window::forView(View::primary())) return main->hwnd();
            return nullptr;
        }

        class WinPlatformWindowing final : public PlatformWindowing
        {
        public:
            std::shared_ptr<campello_gpu::Device> device() const override { return win32::device(); }
            std::unique_ptr<PlatformWindow> createWindow(const WindowOptions& options) override
            {
                if (!device() || options.kind == WindowKind::external_display) return nullptr;
                auto window = std::make_unique<WinPlatformWindow>(options);
                if (!window->valid()) return nullptr;
                return window;
            }

            void postTask(std::function<void()> task) override
            {
                win32::postTask(std::move(task));
            }
        };
    } // namespace

    std::unique_ptr<PlatformWindowing> makePlatformWindowing()
    {
        return std::make_unique<WinPlatformWindowing>();
    }

} // namespace systems::leal::campello_widgets::win32

namespace systems::leal::campello_widgets
{
    std::unique_ptr<PlatformWindowing> createWin32PlatformWindowing(std::shared_ptr<campello_gpu::Device> device)
    {
        static const bool host = win32::initHost(std::move(device));  // once: classes, the vsync thread
        return host ? win32::makePlatformWindowing() : nullptr;
    }
}
