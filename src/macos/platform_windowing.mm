// macOS PlatformWindowing (Phase 17, multi-window): native windows opened
// through WindowController / the Window widget. Each one is a CampelloWindow
// + CampelloMTKView with its own View, campello_gpu Surface, Renderer and
// raster thread, sharing the main window's GPU device.

#import "macos_window_internal.h"

#import <QuartzCore/QuartzCore.h>

#import <campello_widgets/ui/platform_windowing.hpp>
#import <campello_widgets/ui/view.hpp>
#import <campello_widgets/ui/renderer.hpp>
#import <campello_widgets/ui/render_box.hpp>
#import <campello_widgets/ui/pointer_dispatcher.hpp>
#import <campello_widgets/ui/color.hpp>
#import <campello_widgets/ui/displays.hpp>
#import <campello_widgets/ui/frame_timings.hpp>
#import <campello_widgets/macos/platform_windowing.hpp>

#import <campello_gpu/device.hpp>
#import <campello_gpu/surface.hpp>

#import "../gpu/metal/metal_draw_backend.hpp"

namespace GPU     = ::systems::leal::campello_gpu;
namespace Widgets = ::systems::leal::campello_widgets;

namespace { class MacPlatformWindow; }

/// NSWindowDelegate bridging AppKit window events to a MacPlatformWindow.
/// Holds a raw owner pointer, cleared by the owner's destructor.
@interface CampelloPlatformWindowBridge : NSObject <NSWindowDelegate>
@property (nonatomic, assign) MacPlatformWindow* owner;
@end

/// The target of a paced window's display link (WindowOptions::
/// refresh_paced). Holds a raw owner pointer, cleared by the owner.
@interface CampelloPacer : NSObject
@property (nonatomic, assign) MacPlatformWindow* owner;
- (void)tick:(id)link;
@end

namespace
{
    /// Core Animation's clock (CACurrentMediaTime) to steady_clock ns.
    uint64_t steadyNsFromMediaTime(CFTimeInterval t)
    {
        const int64_t now_ns = (int64_t)Widgets::FrameTimings::nowNs();
        const int64_t ns     = now_ns + (int64_t)((t - CACurrentMediaTime()) * 1e9);
        return ns > 0 ? (uint64_t)ns : 0;
    }

    class MacPlatformWindow final : public Widgets::PlatformWindow
    {
    public:
        MacPlatformWindow(std::shared_ptr<GPU::Device> device, const Widgets::WindowOptions& options)
            : device_(std::move(device))
            , view_(std::make_unique<Widgets::View>())
            , kind_(options.kind)
        {
            const bool popup = options.kind == Widgets::WindowKind::popup;
            NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                      NSWindowStyleMaskMiniaturizable;
            if (options.resizable) style |= NSWindowStyleMaskResizable;
            if (popup) style = NSWindowStyleMaskBorderless;

            const NSRect frame = NSMakeRect(0, 0, options.size.width, options.size.height);
            window_ = [[CampelloWindow alloc] initWithContentRect:frame
                                                        styleMask:style
                                                          backing:NSBackingStoreBuffered
                                                            defer:NO];
            window_.releasedWhenClosed = NO;  // we own its lifetime
            window_.title = [NSString stringWithUTF8String:options.title.c_str()];
            window_.widgetsView = view_.get();

            mtk_ = [[CampelloMTKView alloc] initWithFrame:frame device:MTLCreateSystemDefaultDevice()];
            campello_widgets_macos_apply_wide_color(mtk_);   // the surface reads its format back
            mtk_.depthStencilPixelFormat = MTLPixelFormatInvalid;
            mtk_.autoresizingMask        = NSViewWidthSizable | NSViewHeightSizable;
            // On demand, like the main window: frames only when requested.
            mtk_.paused                = YES;
            mtk_.enableSetNeedsDisplay = YES;
            [mtk_ setWidgetsView:view_.get()];
            window_.contentView = mtk_;
            [window_ setAcceptsMouseMovedEvents:YES];

            surface_ = device_->createSurface((__bridge void*)mtk_.layer);

            __weak CampelloMTKView* weak_mtk = mtk_;
            view_->setFrameRequestCallback([weak_mtk] {
                if (CampelloMTKView* m = weak_mtk) [m setNeedsDisplay:YES];
            });

            bridge_ = [[CampelloPlatformWindowBridge alloc] init];
            bridge_.owner = this;
            window_.delegate = bridge_;

            if (options.kind == Widgets::WindowKind::dialog || popup || options.modal)
            {
                parent_ = parentWindow(options.parent);
                if (parent_) [parent_ addChildWindow:window_ ordered:NSWindowAbove];
            }

            if (popup)
            {
                // A menu-like window: no title bar, above normal windows,
                // takes keys (Escape), moves with its parent (child window).
                window_.acceptsKey = YES;
                window_.level      = NSPopUpMenuWindowLevel;
                window_.hasShadow  = YES;
                if (parent_ && options.position)
                {
                    // `position` is relative to the parent's content top-left.
                    const NSRect content = [parent_ contentRectForFrameRect:parent_.frame];
                    [window_ setFrameTopLeftPoint:NSMakePoint(NSMinX(content) + options.position->x,
                                                              NSMaxY(content) - options.position->y)];
                    positioned_ = true;
                }
            }
            else if (options.position)
            {
                // AppKit's origin is bottom-left of the main screen.
                const CGFloat screen_h = NSScreen.mainScreen.frame.size.height;
                [window_ setFrameTopLeftPoint:NSMakePoint(options.position->x,
                                                          screen_h - options.position->y)];
                positioned_ = true;
            }

            // On a chosen display, and/or covering it.
            keep_awake_ = options.keep_display_awake;
            if (!popup)
            {
                NSScreen* screen = campelloScreenForDisplayId(options.display);
                if (options.full_screen)
                    enterFullScreen(screen ?: NSScreen.mainScreen);
                else if (screen)
                    placeOn(screen, options.position);
            }
            last_display_ = displayId();
            displays_subscription_ = Widgets::Displays::subscribe([this] { screenChanged(); });
            if (options.refresh_paced) setRefreshPaced(true);
        }

        ~MacPlatformWindow() override
        {
            Widgets::Displays::unsubscribe(displays_subscription_);
            stopLink();
            pacer_.owner = nullptr;
            if (awake_held_) campelloKeepDisplayAwake(false);
            bridge_.owner = nullptr;      // late AppKit callbacks become no-ops
            teardownRenderer();
            view_->setFrameRequestCallback(nullptr);
            [mtk_ setWidgetsView:nullptr];
            window_.widgetsView = nullptr;
            if (parent_) [parent_ removeChildWindow:window_];
            window_.delegate = nil;
            [window_ orderOut:nil];
            [window_ close];
        }

        Widgets::View&      view() override { return *view_; }
        Widgets::WindowKind kind() const override { return kind_; }

        void setRootRenderBox(std::shared_ptr<Widgets::RenderBox> root) override
        {
            teardownRenderer();
            root_ = std::move(root);
            view_->pointerDispatcher().setRoot(root_);
            if (!root_ || !surface_) return;

            const Widgets::Color background = Widgets::Color::white();
            renderer_ = std::make_shared<Widgets::Renderer>(device_, root_, background);
            renderer_->setDrawBackend(std::make_unique<Widgets::MetalDrawBackend>(
                device_, background, surface_->getPixelFormat()));
            renderer_->setDevicePixelRatio(static_cast<float>(window_.backingScaleFactor));
            updateRefreshRate();
            view_->setRenderer(renderer_.get());

            delegate_ = [[CampelloMTKDelegate alloc] initWithDevice:device_
                                                           renderer:renderer_
                                                            surface:surface_];
            [delegate_ setWidgetsView:view_.get()];
            mtk_.delegate = delegate_;
            view_->requestFrame();
        }

        void setTitle(const std::string& title) override
        {
            window_.title = [NSString stringWithUTF8String:title.c_str()];
        }

        void setSize(Widgets::Size logical_size) override
        {
            [window_ setContentSize:NSMakeSize(logical_size.width, logical_size.height)];
        }

        Widgets::WindowMetrics metrics() const override
        {
            Widgets::WindowMetrics m;
            const NSSize size = mtk_.bounds.size;
            m.logical_size       = Widgets::Size{(float)size.width, (float)size.height};
            m.device_pixel_ratio = (float)window_.backingScaleFactor;
            // Covering a display with a camera housing: keep content clear of it.
            if (full_screen_ && window_.screen)
            {
                if (@available(macOS 12.0, *))
                {
                    const NSEdgeInsets inset = window_.screen.safeAreaInsets;
                    m.padding = Widgets::EdgeInsets{(float)inset.left, (float)inset.top,
                                                    (float)inset.right, (float)inset.bottom};
                }
            }
            return m;
        }

        void setFullScreen(bool full_screen, const std::string& display) override
        {
            NSScreen* target = campelloScreenForDisplayId(display);
            if (!target) target = window_.screen ?: NSScreen.mainScreen;
            if (full_screen)
                enterFullScreen(target);
            else if (full_screen_)
                exitFullScreen(target);
            else if (!display.empty() && target != window_.screen)
                placeOn(target, std::nullopt);
            screenChanged();
        }

        bool isFullScreen() const override { return full_screen_; }

        void setRefreshPaced(bool paced) override
        {
            if (paced == (link_ != nil)) return;
            if (paced) startLink();
            else       stopLink();
        }

        bool isRefreshPaced() const override { return link_ != nil; }

        // A refresh of the window's display (its display link, UI thread):
        // build the frame for the refresh after it, presented at its time.
        void pacedTick(CADisplayLink* link) API_AVAILABLE(macos(14.0))
        {
            if (!renderer_ || !delegate_) return;
            const CFTimeInterval period = link.targetTimestamp - link.timestamp;
            if (period <= 0.0) return;
            const uint64_t next_ns   = steadyNsFromMediaTime(link.targetTimestamp);
            const uint64_t period_ns = (uint64_t)(period * 1e9);
            if (pace_origin_ns_ == 0) pace_origin_ns_ = next_ns;
            const uint64_t refresh = (next_ns - pace_origin_ns_ + period_ns / 2) / period_ns;
            const auto& meter = view_->pacingMeter();
            meter->onRefresh(steadyNsFromMediaTime(link.timestamp), period_ns);
            const Widgets::FrameTarget target = meter->target(next_ns, period_ns, refresh);
            view_->beginPacedFrame(target);
            [mtk_ draw];  // drawInMTKView: now, synchronously
            view_->endPacedFrame();
        }

        std::string displayId() const override { return campelloDisplayIdForScreen(window_.screen); }

        // The window moved to another screen, or screens changed (a display
        // connected, disconnected or changed mode).
        void screenChanged()
        {
            updateRefreshRate();
            if (full_screen_)
            {
                // Still covering its display, whichever it is now.
                NSScreen* screen = window_.screen ?: NSScreen.mainScreen;
                if (screen && !NSEqualRects(window_.frame, screen.frame))
                    [window_ setFrame:screen.frame display:YES];
            }
            const std::string now = displayId();
            if (now != last_display_)
            {
                last_display_ = now;
                auto callback = on_display_changed;
                if (callback) callback();
            }
        }

        void show() override
        {
            if (keep_awake_ && !awake_held_)
            {
                campelloKeepDisplayAwake(true);
                awake_held_ = true;
            }
            if (!positioned_)
            {
                if (parent_)
                {
                    // Centre on the parent window.
                    const NSRect p = parent_.frame, w = window_.frame;
                    [window_ setFrameOrigin:NSMakePoint(NSMidX(p) - w.size.width / 2,
                                                        NSMidY(p) - w.size.height / 2)];
                }
                else
                {
                    [window_ center];
                }
                positioned_ = true;
            }
            [window_ makeKeyAndOrderFront:nil];
        }

        void requestClose() override
        {
            // Same path as the close button (asynchronous, see the bridge).
            [bridge_ windowShouldClose:window_];
        }

        // Called by the bridge.
        void fireCloseRequested()
        {
            // Copy first: the handler may destroy `this` (WindowController::destroy()).
            auto callback = on_close_requested;
            if (callback) callback();
        }

        void fireResignedKey()
        {
            // A popup closes when the user goes elsewhere.
            if (kind_ == Widgets::WindowKind::popup) fireCloseRequested();
        }

        void updateRefreshRate()
        {
            const float hz = campelloScreenRefreshHz(window_.screen);
            mtk_.preferredFramesPerSecond = static_cast<NSInteger>(hz);
            if (renderer_) renderer_->setDisplayRefreshHz(hz);
        }

        void fireMetricsChanged()
        {
            if (renderer_) renderer_->setDevicePixelRatio((float)window_.backingScaleFactor);
            auto callback = on_metrics_changed;
            if (callback) callback();
            view_->requestFrame();
        }

    private:
        /// Centred in `screen`'s work area, or at `position` from its top-left.
        void placeOn(NSScreen* screen, std::optional<Widgets::Offset> position)
        {
            if (position)
            {
                const NSRect f = screen.frame;
                [window_ setFrameTopLeftPoint:NSMakePoint(NSMinX(f) + position->x, NSMaxY(f) - position->y)];
            }
            else
            {
                const NSRect area = screen.visibleFrame;
                const NSSize size = window_.frame.size;
                [window_ setFrameOrigin:NSMakePoint(NSMidX(area) - size.width / 2,
                                                    NSMidY(area) - size.height / 2)];
            }
            positioned_ = true;
        }

        /// A borderless window over the whole screen, above the menu bar and
        /// the Dock, on every Space, out of the window cycle. Not AppKit's
        /// full-screen mode (its own Space, an animation, a menu bar that
        /// slides in).
        void enterFullScreen(NSScreen* screen)
        {
            if (!screen) return;
            if (!full_screen_)
            {
                restore_frame_      = window_.frame;
                restore_style_      = window_.styleMask;
                restore_level_      = window_.level;
                restore_behavior_   = window_.collectionBehavior;
                restore_accepts_key_ = window_.acceptsKey;
                restore_shadow_     = window_.hasShadow;
            }
            window_.styleMask          = NSWindowStyleMaskBorderless;
            window_.acceptsKey         = YES;  // still takes keys
            window_.level              = NSMainMenuWindowLevel + 1;
            window_.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
                                         NSWindowCollectionBehaviorStationary |
                                         NSWindowCollectionBehaviorIgnoresCycle |
                                         NSWindowCollectionBehaviorFullScreenAuxiliary;
            window_.hasShadow          = NO;
            full_screen_ = true;
            positioned_  = true;
            [window_ setFrame:screen.frame display:YES];
        }

        void exitFullScreen(NSScreen* screen)
        {
            window_.styleMask          = restore_style_;
            window_.level              = restore_level_;
            window_.collectionBehavior = restore_behavior_;
            window_.acceptsKey         = restore_accepts_key_;
            window_.hasShadow          = restore_shadow_;
            full_screen_ = false;
            NSRect frame = restore_frame_;
            if (screen && !NSIntersectsRect(frame, screen.frame))
            {
                // Back as it was, but on the display asked for.
                const NSRect area = screen.visibleFrame;
                frame.origin = NSMakePoint(NSMidX(area) - frame.size.width / 2,
                                           NSMidY(area) - frame.size.height / 2);
            }
            [window_ setFrame:frame display:YES];
        }

        static NSWindow* parentWindow(Widgets::PlatformWindow* parent)
        {
            if (auto* mac = dynamic_cast<MacPlatformWindow*>(parent)) return mac->window_;
            // e.g. a dialog over the runApp() window
            if (CampelloWindow* main = campelloWindowForView(Widgets::View::primary())) return main;
            return NSApp.mainWindow;
        }

        void startLink()
        {
            if (@available(macOS 14.0, *))
            {
                if (!pacer_)
                {
                    pacer_       = [[CampelloPacer alloc] init];
                    pacer_.owner = this;
                }
                // Follows the window's screen: its refresh, whichever display
                // the window is on.
                CADisplayLink* link = [mtk_ displayLinkWithTarget:pacer_ selector:@selector(tick:)];
                [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
                link_ = link;
                pace_origin_ns_ = 0;
                view_->resetPacingStats();
                // Requests wait for the next refresh: frames drawn between
                // refreshes would be presented early, off the cadence.
                view_->setFrameRequestCallback([] {});
            }
        }

        void stopLink()
        {
            if (!link_) return;
            [link_ invalidate];
            link_ = nil;
            __weak CampelloMTKView* weak_mtk = mtk_;
            view_->setFrameRequestCallback([weak_mtk] {
                if (CampelloMTKView* m = weak_mtk) [m setNeedsDisplay:YES];
            });
            view_->requestFrame();
        }

        void teardownRenderer()
        {
            // The raster thread first: it may be rasterizing with the renderer.
            mtk_.delegate = nil;
            [delegate_ stopRasterThread];
            delegate_ = nil;
            view_->setRenderer(nullptr);
            renderer_.reset();
        }

        std::shared_ptr<GPU::Device>        device_;
        std::unique_ptr<Widgets::View>      view_;
        Widgets::WindowKind                 kind_;
        CampelloWindow*                     window_   = nil;
        CampelloMTKView*                    mtk_      = nil;
        CampelloMTKDelegate*                delegate_ = nil;
        CampelloPlatformWindowBridge*       bridge_   = nil;
        NSWindow*                           parent_   = nil;
        std::shared_ptr<GPU::Surface>       surface_;
        std::shared_ptr<Widgets::Renderer>  renderer_;
        std::shared_ptr<Widgets::RenderBox> root_;
        bool                                positioned_ = false;

        bool                                full_screen_ = false;
        NSRect                              restore_frame_{};
        NSWindowStyleMask                   restore_style_ = 0;
        NSWindowLevel                       restore_level_ = NSNormalWindowLevel;
        NSWindowCollectionBehavior          restore_behavior_ = 0;
        BOOL                                restore_accepts_key_ = NO;
        BOOL                                restore_shadow_ = YES;
        std::string                         last_display_;
        uint64_t                            displays_subscription_ = 0;
        bool                                keep_awake_ = false;
        bool                                awake_held_ = false;
        id                                  link_  = nil;  // CADisplayLink (macOS 14)
        CampelloPacer*                      pacer_ = nil;
        uint64_t                            pace_origin_ns_ = 0;
    };

    class MacPlatformWindowing final : public Widgets::PlatformWindowing
    {
    public:
        explicit MacPlatformWindowing(std::shared_ptr<GPU::Device> device) : device_(std::move(device)) {}
        std::shared_ptr<GPU::Device> device() const override { return device_; }

        std::unique_ptr<Widgets::PlatformWindow> createWindow(const Widgets::WindowOptions& options) override
        {
            if (!device_) return nullptr;
            return std::make_unique<MacPlatformWindow>(device_, options);
        }

        void postTask(std::function<void()> task) override
        {
            // Next turn of the main run loop: after the current AppKit event
            // (and our dispatch of it) has fully unwound.
            auto heap_task = std::make_shared<std::function<void()>>(std::move(task));
            dispatch_async(dispatch_get_main_queue(), ^{ if (*heap_task) (*heap_task)(); });
        }

    private:
        std::shared_ptr<GPU::Device> device_;
    };
}

@implementation CampelloPacer
- (void)tick:(id)link
{
    if (@available(macOS 14.0, *))
        if (MacPlatformWindow* owner = self.owner) owner->pacedTick((CADisplayLink*)link);
}
@end

@implementation CampelloPlatformWindowBridge

- (BOOL)windowShouldClose:(NSWindow*)sender
{
    (void)sender;
    // Never close here: the app decides (WindowController::on_close_requested,
    // default destroy()). Deliver it on the next run-loop turn, so destroying
    // the window never happens inside AppKit's own callback for it.
    __weak CampelloPlatformWindowBridge* weak_self = self;
    dispatch_async(dispatch_get_main_queue(), ^{
        CampelloPlatformWindowBridge* strong_self = weak_self;
        if (strong_self && strong_self.owner) strong_self.owner->fireCloseRequested();
    });
    return NO;
}

- (void)windowDidResignKey:(NSNotification*)notification
{
    (void)notification;
    // Asynchronous, like a close request: the popup may be destroyed.
    __weak CampelloPlatformWindowBridge* weak_self = self;
    dispatch_async(dispatch_get_main_queue(), ^{
        CampelloPlatformWindowBridge* strong_self = weak_self;
        if (strong_self && strong_self.owner) strong_self.owner->fireResignedKey();
    });
}

- (void)windowDidChangeScreen:(NSNotification*)notification
{
    (void)notification;
    if (_owner) _owner->screenChanged();
}

- (void)windowDidResize:(NSNotification*)notification
{
    (void)notification;
    if (_owner) _owner->fireMetricsChanged();
}

- (void)windowDidChangeBackingProperties:(NSNotification*)notification
{
    (void)notification;
    if (_owner) _owner->fireMetricsChanged();
}

@end

std::unique_ptr<Widgets::PlatformWindowing>
makeMacPlatformWindowing(std::shared_ptr<GPU::Device> device)
{
    return std::make_unique<MacPlatformWindowing>(std::move(device));
}

std::unique_ptr<Widgets::PlatformWindowing>
Widgets::createMacPlatformWindowing(std::shared_ptr<GPU::Device> device)
{
    return makeMacPlatformWindowing(std::move(device));
}
