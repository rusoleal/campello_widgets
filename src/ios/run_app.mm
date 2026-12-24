#import <campello_widgets/ios/run_app.hpp>
#include <campello_widgets/ui/wide_color.hpp>
#import <campello_widgets/ui/view.hpp>
#import <campello_widgets/campello_widgets.hpp>
#import <campello_widgets/widgets/element.hpp>
#import <campello_widgets/widgets/render_object_element.hpp>
#import <campello_widgets/ui/renderer.hpp>
#import <campello_widgets/ui/render_box.hpp>
#import <campello_widgets/ui/pointer_event.hpp>
#import <campello_widgets/ui/pointer_dispatcher.hpp>
#import <campello_widgets/ui/focus_manager.hpp>
#import <campello_widgets/ui/ticker.hpp>
#import <campello_widgets/ui/frame_scheduler.hpp>
#import <campello_widgets/ui/text_input_manager.hpp>
#import <campello_widgets/ui/thread_checker.hpp>

#include <campello_widgets/ui/frame_timings.hpp>
#include <algorithm>
#include <atomic>
#import <QuartzCore/QuartzCore.h>
#include <chrono>

#import <campello_gpu/device.hpp>
#import <campello_gpu/texture_view.hpp>
#import <campello_gpu/constants/pixel_format.hpp>

// MetalDrawBackend lives in src/gpu/metal/ — the single Metal backend shared
// by macOS and iOS (compiled in via GLOB_RECURSE in both macos.cmake and
// ios.cmake).
#import "../gpu/metal/metal_draw_backend.hpp"
#include "../ui/touch_contact.hpp"

#import <UIKit/UIKit.h>
#import <MetalKit/MetalKit.h>

#import <campello_widgets/ui/platform_windowing.hpp>
#import "ios_window_internal.h"

// UITouch.timestamp is seconds of system uptime, the same timebase as
// CACurrentMediaTime(). Convert it to steady_clock nanoseconds (the clock
// FrameTimings and PointerEvent::timestamp_ns use) by its age right now,
// which avoids depending on which clock steady_clock maps to.
static uint64_t steadyNsFromMediaTime(CFTimeInterval media_time)
{
    const double age_s = CACurrentMediaTime() - media_time;
    const int64_t now_ns = (int64_t)systems::leal::campello_widgets::FrameTimings::nowNs();
    return (uint64_t)std::max<int64_t>(0, now_ns - (int64_t)(age_s * 1e9));
}


#include <map>
#include <algorithm>

// Namespace aliases - using global qualification to work correctly in Unity Build
namespace GPU     = ::systems::leal::campello_gpu;
namespace Widgets = ::systems::leal::campello_widgets;

// ---------------------------------------------------------------------------
// Internal state
// ---------------------------------------------------------------------------
namespace {
    Widgets::WidgetRef gRootWidget;
    Widgets::IosAppOptions gOptions;  // runApp()'s, for the main window

    // Process-wide (Phase 17 M5): the widget tree, the main View that hosts
    // it and the GPU device outlive any one UIWindowScene. iPadOS can
    // disconnect the main window's scene (and connect it again later) while
    // other windows of the app stay open.
    struct IOSApp
    {
        std::unique_ptr<Widgets::View>              view;  // the main window's View
        std::shared_ptr<GPU::Device>                device;
        std::unique_ptr<Widgets::TickerScheduler>   ticker;
        std::unique_ptr<Widgets::PlatformWindowing> windowing;
        std::shared_ptr<Widgets::Element>           root_element;
        std::shared_ptr<Widgets::RenderBox>         root_box;
        Widgets::MediaQueryData                     media;
        CampelloViewController*                     main_controller = nil;  // while attached
        CampelloUIWindow*                           legacy_window   = nil;  // no-scene fallback
    };
    IOSApp* gApp = nullptr;

    // Maps a physical (hardware) keyboard press to the framework's
    // platform-agnostic KeyCode — the iOS/Simulator equivalent of
    // macosKeyCodeToKeyCode() in src/macos/run_app.mm. UIKeyboardHIDUsage
    // values are USB HID keyboard-page usage IDs (stable, standardized —
    // not an Apple-specific numbering), available via UIKey.keyCode since
    // iOS 13.4. Only covers the subset of keys this framework's KeyCode
    // enum represents (see key_event.hpp); anything else maps to unknown.
    static Widgets::KeyCode iosHIDUsageToKeyCode(UIKeyboardHIDUsage usage)
    {
        switch (usage)
        {
        case UIKeyboardHIDUsageKeyboardA: return Widgets::KeyCode::a;
        case UIKeyboardHIDUsageKeyboardB: return Widgets::KeyCode::b;
        case UIKeyboardHIDUsageKeyboardC: return Widgets::KeyCode::c;
        case UIKeyboardHIDUsageKeyboardD: return Widgets::KeyCode::d;
        case UIKeyboardHIDUsageKeyboardE: return Widgets::KeyCode::e;
        case UIKeyboardHIDUsageKeyboardF: return Widgets::KeyCode::f;
        case UIKeyboardHIDUsageKeyboardG: return Widgets::KeyCode::g;
        case UIKeyboardHIDUsageKeyboardH: return Widgets::KeyCode::h;
        case UIKeyboardHIDUsageKeyboardI: return Widgets::KeyCode::i;
        case UIKeyboardHIDUsageKeyboardJ: return Widgets::KeyCode::j;
        case UIKeyboardHIDUsageKeyboardK: return Widgets::KeyCode::k;
        case UIKeyboardHIDUsageKeyboardL: return Widgets::KeyCode::l;
        case UIKeyboardHIDUsageKeyboardM: return Widgets::KeyCode::m;
        case UIKeyboardHIDUsageKeyboardN: return Widgets::KeyCode::n;
        case UIKeyboardHIDUsageKeyboardO: return Widgets::KeyCode::o;
        case UIKeyboardHIDUsageKeyboardP: return Widgets::KeyCode::p;
        case UIKeyboardHIDUsageKeyboardQ: return Widgets::KeyCode::q;
        case UIKeyboardHIDUsageKeyboardR: return Widgets::KeyCode::r;
        case UIKeyboardHIDUsageKeyboardS: return Widgets::KeyCode::s;
        case UIKeyboardHIDUsageKeyboardT: return Widgets::KeyCode::t;
        case UIKeyboardHIDUsageKeyboardU: return Widgets::KeyCode::u;
        case UIKeyboardHIDUsageKeyboardV: return Widgets::KeyCode::v;
        case UIKeyboardHIDUsageKeyboardW: return Widgets::KeyCode::w;
        case UIKeyboardHIDUsageKeyboardX: return Widgets::KeyCode::x;
        case UIKeyboardHIDUsageKeyboardY: return Widgets::KeyCode::y;
        case UIKeyboardHIDUsageKeyboardZ: return Widgets::KeyCode::z;

        case UIKeyboardHIDUsageKeyboard0: return Widgets::KeyCode::digit_0;
        case UIKeyboardHIDUsageKeyboard1: return Widgets::KeyCode::digit_1;
        case UIKeyboardHIDUsageKeyboard2: return Widgets::KeyCode::digit_2;
        case UIKeyboardHIDUsageKeyboard3: return Widgets::KeyCode::digit_3;
        case UIKeyboardHIDUsageKeyboard4: return Widgets::KeyCode::digit_4;
        case UIKeyboardHIDUsageKeyboard5: return Widgets::KeyCode::digit_5;
        case UIKeyboardHIDUsageKeyboard6: return Widgets::KeyCode::digit_6;
        case UIKeyboardHIDUsageKeyboard7: return Widgets::KeyCode::digit_7;
        case UIKeyboardHIDUsageKeyboard8: return Widgets::KeyCode::digit_8;
        case UIKeyboardHIDUsageKeyboard9: return Widgets::KeyCode::digit_9;

        case UIKeyboardHIDUsageKeyboardSpacebar:           return Widgets::KeyCode::space;
        case UIKeyboardHIDUsageKeyboardReturnOrEnter:      return Widgets::KeyCode::enter;
        case UIKeyboardHIDUsageKeyboardTab:                return Widgets::KeyCode::tab;
        case UIKeyboardHIDUsageKeyboardDeleteOrBackspace:  return Widgets::KeyCode::backspace;
        case UIKeyboardHIDUsageKeyboardEscape:              return Widgets::KeyCode::escape;
        case UIKeyboardHIDUsageKeyboardDeleteForward:       return Widgets::KeyCode::delete_forward;

        case UIKeyboardHIDUsageKeyboardLeftArrow:  return Widgets::KeyCode::left;
        case UIKeyboardHIDUsageKeyboardRightArrow: return Widgets::KeyCode::right;
        case UIKeyboardHIDUsageKeyboardUpArrow:    return Widgets::KeyCode::up;
        case UIKeyboardHIDUsageKeyboardDownArrow:  return Widgets::KeyCode::down;
        case UIKeyboardHIDUsageKeyboardHome:       return Widgets::KeyCode::home;
        case UIKeyboardHIDUsageKeyboardEnd:        return Widgets::KeyCode::end;
        case UIKeyboardHIDUsageKeyboardPageUp:     return Widgets::KeyCode::page_up;
        case UIKeyboardHIDUsageKeyboardPageDown:   return Widgets::KeyCode::page_down;

        case UIKeyboardHIDUsageKeyboardF1:  return Widgets::KeyCode::f1;
        case UIKeyboardHIDUsageKeyboardF2:  return Widgets::KeyCode::f2;
        case UIKeyboardHIDUsageKeyboardF3:  return Widgets::KeyCode::f3;
        case UIKeyboardHIDUsageKeyboardF4:  return Widgets::KeyCode::f4;
        case UIKeyboardHIDUsageKeyboardF5:  return Widgets::KeyCode::f5;
        case UIKeyboardHIDUsageKeyboardF6:  return Widgets::KeyCode::f6;
        case UIKeyboardHIDUsageKeyboardF7:  return Widgets::KeyCode::f7;
        case UIKeyboardHIDUsageKeyboardF8:  return Widgets::KeyCode::f8;
        case UIKeyboardHIDUsageKeyboardF9:  return Widgets::KeyCode::f9;
        case UIKeyboardHIDUsageKeyboardF10: return Widgets::KeyCode::f10;
        case UIKeyboardHIDUsageKeyboardF11: return Widgets::KeyCode::f11;
        case UIKeyboardHIDUsageKeyboardF12: return Widgets::KeyCode::f12;

        case UIKeyboardHIDUsageKeyboardLeftShift:    return Widgets::KeyCode::left_shift;
        case UIKeyboardHIDUsageKeyboardRightShift:   return Widgets::KeyCode::right_shift;
        case UIKeyboardHIDUsageKeyboardLeftControl:  return Widgets::KeyCode::left_ctrl;
        case UIKeyboardHIDUsageKeyboardRightControl: return Widgets::KeyCode::right_ctrl;
        case UIKeyboardHIDUsageKeyboardLeftAlt:      return Widgets::KeyCode::left_alt;
        case UIKeyboardHIDUsageKeyboardRightAlt:     return Widgets::KeyCode::right_alt;
        case UIKeyboardHIDUsageKeyboardLeftGUI:      return Widgets::KeyCode::left_meta;
        case UIKeyboardHIDUsageKeyboardRightGUI:     return Widgets::KeyCode::right_meta;
        case UIKeyboardHIDUsageKeyboardCapsLock:     return Widgets::KeyCode::caps_lock;

        default: return Widgets::KeyCode::unknown;
        }
    }

    static uint32_t iosModifiersToKeyModifiers(UIKeyModifierFlags flags)
    {
        uint32_t mods = Widgets::KeyModifiers::none;
        if (flags & UIKeyModifierShift)     mods |= Widgets::KeyModifiers::shift;
        if (flags & UIKeyModifierControl)   mods |= Widgets::KeyModifiers::ctrl;
        if (flags & UIKeyModifierAlternate) mods |= Widgets::KeyModifiers::alt;
        if (flags & UIKeyModifierCommand)   mods |= Widgets::KeyModifiers::meta;
        return mods;
    }

    static Widgets::Brightness getSystemBrightness()
    {
        if (@available(iOS 12.0, *)) {
            UIUserInterfaceStyle style = UITraitCollection.currentTraitCollection.userInterfaceStyle;
            if (style == UIUserInterfaceStyleDark) {
                return Widgets::Brightness::dark;
            }
        }
        return Widgets::Brightness::light;
    }
}

// ---------------------------------------------------------------------------
// UITextInput helpers
// ---------------------------------------------------------------------------

@interface CampelloTextPosition : UITextPosition
@property (nonatomic, assign) NSInteger index;
+ (instancetype)positionWithIndex:(NSInteger)index;
@end

@implementation CampelloTextPosition
+ (instancetype)positionWithIndex:(NSInteger)index
{
    CampelloTextPosition* pos = [[self alloc] init];
    pos.index = index;
    return pos;
}
@end

@interface CampelloTextRange : UITextRange
@property (nonatomic, assign) NSRange range;
+ (instancetype)rangeWithNSRange:(NSRange)range;
@end

@implementation CampelloTextRange
+ (instancetype)rangeWithNSRange:(NSRange)range
{
    CampelloTextRange* r = [[self alloc] init];
    r.range = range;
    return r;
}
- (UITextPosition*)start   { return [CampelloTextPosition positionWithIndex:self.range.location]; }
- (UITextPosition*)end     { return [CampelloTextPosition positionWithIndex:NSMaxRange(self.range)]; }
- (BOOL)isEmpty            { return self.range.length == 0; }
@end

// ---------------------------------------------------------------------------
// CampelloMTKView — MTKView subclass with touch, draw delegate, and UITextInput
// ---------------------------------------------------------------------------

// Draws one View's render tree and feeds it this view's touches, keys and
// text input. The View (and the widget tree) belong to someone else: the
// app for the main window, an IOSPlatformWindow for the others.
@interface CampelloMTKView : MTKView <MTKViewDelegate, UITextInput, UIPencilInteractionDelegate>
- (instancetype)initWithFrame:(CGRect)frame
                       device:(id<MTLDevice>)device
                  widgetsView:(Widgets::View*)widgetsView
                    gpuDevice:(std::shared_ptr<GPU::Device>)gpuDevice;
- (void)setRootRenderBox:(std::shared_ptr<Widgets::RenderBox>)root;
- (Widgets::Renderer*)renderer;
- (Widgets::WindowMetrics)windowMetrics;
- (void)detach;
@property (nonatomic, copy) void (^onTraitsChanged)(void);
/// What each frame clears to (white unless the window's options say).
@property (nonatomic, assign) Widgets::Color background;
@end

// The ambient View while handling this view's input (Phase 17).
#define CW_VIEW_SCOPE Widgets::View::Scope cw_view_scope_(_widgetsView)

@implementation CampelloMTKView {
    Widgets::View*                              _widgetsView;  // not owned
    std::shared_ptr<GPU::Device>              _device;
    std::shared_ptr<Widgets::Renderer>        _renderer;
    std::shared_ptr<Widgets::PointerDispatcher> _dispatcher;
    std::shared_ptr<Widgets::FocusManager>      _focusManager;
    std::shared_ptr<Widgets::TextInputManager>  _textInputManager;
    Widgets::MetalDrawBackend*                  _backendPtr;

    // Touch → pointer_id mapping (UITouch* identity is stable per gesture)
    std::map<void*, int32_t>  _touchIds;
    int32_t                   _nextPointerId;

    // StylusInputOptions::draw_on_input: when the last frame drawn for
    // touch input started, and whether the current draw is one.
    CFTimeInterval            _lastInputFrameTime;
    BOOL                      _drawingForInput;

    id<UITextInputTokenizer>  _tokenizer;
    __weak id<UITextInputDelegate> _inputDelegate;
    UIView*                   _emptyInputView;
    UIView*                   _emptyInputAccessoryView;
}

@synthesize inputDelegate = _inputDelegate;

- (instancetype)initWithFrame:(CGRect)frame
                       device:(id<MTLDevice>)device
                  widgetsView:(Widgets::View*)widgetsView
                    gpuDevice:(std::shared_ptr<GPU::Device>)gpuDevice
{
    if (!(self = [super initWithFrame:frame device:device])) return nil;
    _nextPointerId  = 0;
    _backendPtr     = nullptr;
    _background     = Widgets::Color::white();
    self.delegate   = self;
    _widgetsView    = widgetsView;
    _device         = std::move(gpuDevice);
    [self hookUpView];
    return self;
}

- (BOOL)canBecomeFirstResponder
{
    return YES;
}

// viewDidAppear: makes this view first responder proactively (see its own
// comment) so hardware-key routing works even with nothing focused. On a
// device with no hardware keyboard attached, UIKit's default behavior for
// any UIKeyInput-conforming first responder is to raise the on-screen
// keyboard — which would then pop up on launch, with no TextField actually
// focused. Returning a non-nil, zero-size view here while no TextField
// holds input focus suppresses that (UIKit shows *this* as "the keyboard"
// instead of its own); returning nil once a TextField is focused restores
// the real system keyboard. reloadInputViews (called from
// setOnInputTargetChanged below) is what makes UIKit re-query this after
// focus changes — it isn't polled automatically.
- (UIView*)inputView
{
    if (_textInputManager && _textInputManager->hasInputTarget())
        return nil;

    if (!_emptyInputView)
        _emptyInputView = [[UIView alloc] initWithFrame:CGRectZero];
    return _emptyInputView;
}

// Without this, iPadOS still shows its own default accessory bar (the
// predictive-text/dictation strip, with a floating mic button) docked to
// the bottom of the screen even though -inputView above suppresses the
// actual keyboard — that default accessory is supplied independently
// whenever a UITextInput-conforming responder is first responder and this
// method returns nil. Same nil-while-editing / suppressed-otherwise split
// as -inputView, for the same reason.
- (UIView*)inputAccessoryView
{
    if (_textInputManager && _textInputManager->hasInputTarget())
        return nil;

    if (!_emptyInputAccessoryView)
        _emptyInputAccessoryView = [[UIView alloc] initWithFrame:CGRectZero];
    return _emptyInputAccessoryView;
}

// Neither -inputView nor -inputAccessoryView above is enough on iPadOS: a
// floating dictation/predictive-text control still appears independently,
// because UIKit decides whether to treat the first responder as a "text
// input" (and show that control) by asking
// -conformsToProtocol:@protocol(UITextInput) — a real, dynamic message
// send, not the static <UITextInput> in this class's @interface. Denying
// conformance while no TextField is focused makes UIKit fall back to
// plain UIResponder/UIKeyInput behavior (no text-editing system UI at
// all); pressesBegan:/pressesEnded: keep working regardless, since those
// are delivered to any first responder and don't depend on this.
- (BOOL)conformsToProtocol:(Protocol*)aProtocol
{
    if (aProtocol == @protocol(UITextInput) &&
        !(_textInputManager && _textInputManager->hasInputTarget()))
    {
        return NO;
    }
    return [super conformsToProtocol:aProtocol];
}

// The View's input managers, frame hook and keyboard hook.
- (void)hookUpView
{
    // UIView delivers one touch at a time unless asked: every finger, for
    // multi-finger gestures (pinch, two-finger taps).
    self.multipleTouchEnabled = YES;

    // Apple Pencil double-tap and squeeze, to PencilInput.
    UIPencilInteraction* pencil = [[UIPencilInteraction alloc] init];
    pencil.delegate = self;
    [self addInteraction:pencil];

    // A hovering pointer (a trackpad or mouse, a hovering Apple Pencil) as
    // hover moves, like the Mac's mouseMoved: MouseRegion's enter and exit.
    UIHoverGestureRecognizer* hover = [[UIHoverGestureRecognizer alloc] initWithTarget:self
                                                                                action:@selector(hoverChanged:)];
    hover.cancelsTouchesInView = NO;
    [self addGestureRecognizer:hover];

    _dispatcher       = _widgetsView->sharedPointerDispatcher();
    _focusManager     = _widgetsView->sharedFocusManager();
    _textInputManager = _widgetsView->sharedTextInputManager();

    // Show/hide the software keyboard when a TextField gains or loses focus.
    __weak CampelloMTKView* weakSelf = self;
    _textInputManager->setOnInputTargetChanged([weakSelf](bool has_target) {
        if (CampelloMTKView* strongSelf = weakSelf) {
            if (has_target) {
                if (!strongSelf.isFirstResponder) [strongSelf becomeFirstResponder];
            } else if (strongSelf.isFirstResponder) {
                // Resigning here is what dismisses any on-screen keyboard
                // raised for the TextField that just lost focus. But nothing
                // else in this class ever re-requests first-responder status
                // afterward (viewDidAppear: only claims it once, at launch),
                // so without immediately reclaiming it here, this view would
                // permanently stop receiving pressesBegan:/pressesEnded: —
                // breaking hardware-keyboard input everywhere, not just in
                // text fields, for the rest of the session.
                [strongSelf resignFirstResponder];
                [strongSelf becomeFirstResponder];
            }
            // -inputView's answer depends on hasInputTarget(), which just
            // changed — UIKit doesn't re-query it on its own, so without
            // this the keyboard would show/hide a step behind (or not at
            // all) rather than tracking focus.
            [strongSelf reloadInputViews];
        }
    });

    // True continuous rendering: MTKView's own internal CADisplayLink drives
    // drawInMTKView: every tick (paused defaults to NO already); each call
    // is a cheap no-op via Renderer::buildFrame()'s "nothing dirty" early
    // exit when there's genuinely nothing to paint. This is deliberately
    // NOT on-demand (enableSetNeedsDisplay=YES + manual setNeedsDisplay()
    // per FrameScheduler tick, which is what src/macos/run_app.mm uses):
    // that combination was found to fully starve UIKit's touch delivery
    // (hitTest: stops being invoked entirely, not just delayed) once a
    // continuous AnimationController is running — reproduced identically on
    // both the Simulator and a real device. Driving the redraw loop by
    // rapidly re-invoking setNeedsDisplay() from application code doesn't
    // get the same run-loop-friendly scheduling as MTKView's own
    // CADisplayLink-paced path.
    self.enableSetNeedsDisplay = NO;
    _widgetsView->setFrameRequestCallback([weakSelf] {
        if (weakSelf) [weakSelf setNeedsDisplay];
    });
}

- (void)setRootRenderBox:(std::shared_ptr<Widgets::RenderBox>)root
{
    if (!_widgetsView) return;
    if (_renderer) _widgetsView->setRenderer(nullptr);
    _renderer.reset();
    _backendPtr = nullptr;
    _dispatcher->setRoot(root);
    if (!root || !_device) return;

    const Widgets::Color   bgColor  = _background;
    // bgra8unorm, or wide colour's rgba16float (DisplayOptions::wide_color).
    const GPU::PixelFormat pixelFmt = self.colorPixelFormat == MTLPixelFormatRGBA16Float ? GPU::PixelFormat::rgba16float
                                                                                          : GPU::PixelFormat::bgra8unorm;
    auto backendOwned = std::make_unique<Widgets::MetalDrawBackend>(_device, bgColor, pixelFmt);
    _backendPtr = backendOwned.get();

    _renderer = std::make_shared<Widgets::Renderer>(_device, root, bgColor);
    _renderer->setDrawBackend(std::move(backendOwned));
    _renderer->setDevicePixelRatio(static_cast<float>(self.contentScaleFactor));
    _widgetsView->setRenderer(_renderer.get());
    _widgetsView->requestFrame();
}

- (Widgets::Renderer*)renderer
{
    return _renderer.get();
}

- (Widgets::WindowMetrics)windowMetrics
{
    Widgets::WindowMetrics m;
    m.logical_size = Widgets::Size{
        static_cast<float>(self.bounds.size.width),
        static_cast<float>(self.bounds.size.height) };
    m.device_pixel_ratio = static_cast<float>(self.contentScaleFactor);
    const UIEdgeInsets safeInsets = self.safeAreaInsets;
    m.padding.left   = static_cast<float>(safeInsets.left);
    m.padding.top    = static_cast<float>(safeInsets.top);
    m.padding.right  = static_cast<float>(safeInsets.right);
    m.padding.bottom = static_cast<float>(safeInsets.bottom);
    return m;
}

- (void)detach
{
    self.delegate = nil;
    self.paused   = YES;
    if (_widgetsView && Widgets::View::isAlive(_widgetsView))
    {
        _widgetsView->setFrameRequestCallback(nullptr);
        _widgetsView->setRenderer(nullptr);
        if (_textInputManager) _textInputManager->setOnInputTargetChanged(nullptr);
    }
    _renderer.reset();
    _backendPtr = nullptr;
    // No more touches or keys. The text input manager stays referenced (it
    // outlives the View): UIKit may still query UITextInput briefly.
    _dispatcher.reset();
    _focusManager.reset();
    _widgetsView = nullptr;
}

- (void)dealloc
{
    [self detach];
}

- (void)traitCollectionDidChange:(UITraitCollection *)previousTraitCollection
{
    [super traitCollectionDidChange:previousTraitCollection];
    if (self.onTraitsChanged) self.onTraitsChanged();
}

- (CFTimeInterval)refreshInterval
{
    const NSInteger fps = self.window.screen.maximumFramesPerSecond;
    return 1.0 / (double)(fps > 0 ? fps : 60);
}

// StylusInputOptions::draw_on_input: draw now, right after touches were
// handled, instead of at the next display-link tick (at most once a refresh).
- (void)drawForInput
{
    if (!Widgets::StylusInputOptions::draw_on_input || !_renderer) return;
    const CFTimeInterval now = CACurrentMediaTime();
    if (now - _lastInputFrameTime < 0.5 * [self refreshInterval]) return;
    _lastInputFrameTime = now;
    _drawingForInput = YES;
    [self draw];
    _drawingForInput = NO;
}

- (void)drawInMTKView:(MTKView*)view
{
    // Held for the whole frame: building it runs every window's pending
    // rebuilds, which may replace or drop this view's renderer.
    const std::shared_ptr<Widgets::Renderer> renderer = _renderer;
    if (!renderer) return;

    // While touches drive the frames (drawForInput), skip the display link's:
    // a second frame in the same refresh would only queue behind the first.
    // If touches stop arriving for over a refresh, the display link takes
    // over again.
    if (!_drawingForInput && Widgets::StylusInputOptions::draw_on_input && !_touchIds.empty() &&
        CACurrentMediaTime() - _lastInputFrameTime < 1.5 * [self refreshInterval])
        return;


    id<CAMetalDrawable> drawable = view.currentDrawable;
    if (!drawable) return;

    CGFloat scale = self.contentScaleFactor;
    CGRect bounds = self.bounds;
    CGSize drawableSize = view.drawableSize;

    // Use drawableSize (physical pixels) for the Renderer, matching macOS's
    // drawInMTKView: — Renderer::renderFrame's viewport_width/height are
    // PHYSICAL pixels; it divides by DPR internally to get logical layout
    // constraints (see Renderer::layoutPass), and the backend's scissor/NDC
    // math (applyScissor) compares against that same physical viewport.
    // Passing logical points here (as this used to) desyncs the two: clip
    // rects computed in physical pixels get clamped against a viewport 1/DPR
    // too small, collapsing most content's scissor rect to empty.
    (void)bounds;
    float physical_width = (float)drawableSize.width;
    float physical_height= (float)drawableSize.height;

    renderer->setDevicePixelRatio(static_cast<float>(scale));
    if (_backendPtr) _backendPtr->setViewport(physical_width, physical_height);

    // Presentation is tied to GPU completion + vsync via presentDrawable: on
    // the frame's command buffer: setPendingDrawable() below hands the
    // drawable to the renderer, which calls scheduleNextPresent() just before
    // its own submit(). Scheduling it here as well would let any submit()
    // made while the frame is built (compute work in performPaint, offscreen
    // renders) present the drawable before the frame is drawn into it: a
    // black screen, and "Each CAMetalLayerDrawable can only be presented
    // once!" when the frame's own present follows (macOS never did this).

    // Note: PointerDispatcher/TickerScheduler are ticked inside
    // Renderer::renderFrame() itself — don't duplicate that here.
    // Latency measurement: report when this frame actually reached the
    // display. The handler must be added before the drawable is presented
    // (inside renderFrame), when the frame id isn't known yet: it reads the
    // id from `frame_slot` once it runs, which is set right after
    // renderFrame returns (0 = nothing was painted, don't report).
    auto frame_slot = std::make_shared<std::atomic<uint64_t>>(0);
    [drawable addPresentedHandler:^(id<MTLDrawable> presented) {
        const CFTimeInterval t = presented.presentedTime;
        if (t <= 0.0) return; // dropped, never shown
        Widgets::FrameTimings::reportPresented(frame_slot->load(), steadyNsFromMediaTime(t),
                                               Widgets::FramePresentKind::displayed);
    }];

    auto colorView = GPU::TextureView::fromNative((__bridge void*)drawable.texture);
    renderer->setPendingDrawable((__bridge void*)drawable);
    bool rendered = colorView && renderer->renderFrame(colorView, physical_width, physical_height);
    if (rendered)
        frame_slot->store(Widgets::FrameTimings::lastFrameId());
    else
        _device->scheduleNextPresent(nullptr);
}

- (void)mtkView:(MTKView*)view drawableSizeWillChange:(CGSize)size
{
    (void)view;
    (void)size;
}

// ------------------------------------------------------------------
// Touch → PointerEvent helpers
// ------------------------------------------------------------------

- (void)hoverChanged:(UIHoverGestureRecognizer*)hover
{
    CW_VIEW_SCOPE;
    if (!_dispatcher) return;
    // Never a touch's id (those count up from 0): a hover is never "down".
    constexpr int32_t kHoverPointerId = -1;
    Widgets::PointerDeviceKind kind = Widgets::PointerDeviceKind::mouse;
    if (@available(iOS 16.1, *))
        if (hover.zOffset > 0.0) kind = Widgets::PointerDeviceKind::stylus;   // a pencil above the screen
    Widgets::Offset at{-1.0e6f, -1.0e6f};   // ended: far away, so every hover exits
    if (hover.state == UIGestureRecognizerStateBegan || hover.state == UIGestureRecognizerStateChanged)
    {
        const CGPoint pt = [hover locationInView:self];
        const Widgets::EdgeInsets insets = _renderer ? _renderer->viewInsets() : Widgets::EdgeInsets::zero();
        at = {(float)pt.x - insets.left, (float)pt.y - insets.top};
    }
    _dispatcher->handlePointerEvent({Widgets::PointerEventKind::move, kHoverPointerId, at, 0.0f, kind});
}

- (int32_t)acquirePointerIdForTouch:(UITouch*)touch
{
    void* key = (__bridge void*)touch;
    auto  it  = _touchIds.find(key);
    if (it != _touchIds.end()) return it->second;
    const int32_t pid = _nextPointerId++;
    _touchIds[key] = pid;
    return pid;
}

- (void)releasePointerIdForTouch:(UITouch*)touch
{
    _touchIds.erase((__bridge void*)touch);
}

// ---------------------------------------------------------------------------
// Apple Pencil double-tap and squeeze → PencilInput
// ---------------------------------------------------------------------------

static Widgets::PencilPreferredAction pencilPreferredAction(UIPencilPreferredAction a)
{
    switch (a)
    {
        case UIPencilPreferredActionIgnore:           return Widgets::PencilPreferredAction::ignore;
        case UIPencilPreferredActionSwitchEraser:     return Widgets::PencilPreferredAction::switch_eraser;
        case UIPencilPreferredActionSwitchPrevious:   return Widgets::PencilPreferredAction::switch_previous;
        case UIPencilPreferredActionShowColorPalette: return Widgets::PencilPreferredAction::show_color_palette;
        default: break;
    }
    if (@available(iOS 17.5, *))
    {
        switch (a)
        {
            case UIPencilPreferredActionShowInkAttributes:     return Widgets::PencilPreferredAction::show_ink_attributes;
            case UIPencilPreferredActionShowContextualPalette: return Widgets::PencilPreferredAction::show_contextual_palette;
            case UIPencilPreferredActionRunSystemShortcut:     return Widgets::PencilPreferredAction::run_system_shortcut;
            default: break;
        }
    }
    return Widgets::PencilPreferredAction::unknown;
}

- (void)sendPencilEvent:(Widgets::PencilEvent)event hoverPose:(id)pose API_AVAILABLE(ios(17.5))
{
    if (pose)
    {
        UIPencilHoverPose* p = (UIPencilHoverPose*)pose;
        const CGPoint pt = p.location;  // in the interaction's view: this one
        const Widgets::EdgeInsets insets = _renderer ? _renderer->viewInsets() : Widgets::EdgeInsets::zero();
        event.has_hover_position = true;
        event.hover_position = { (float)pt.x - insets.left, (float)pt.y - insets.top };
    }
    CW_VIEW_SCOPE;
    Widgets::PencilInput::dispatch(event);
}

- (void)pencilInteraction:(UIPencilInteraction*)interaction
            didReceiveTap:(UIPencilInteractionTap*)tap API_AVAILABLE(ios(17.5))
{
    Widgets::PencilEvent e;
    e.kind      = Widgets::PencilEventKind::double_tap;
    e.preferred = pencilPreferredAction(UIPencilInteraction.preferredTapAction);
    e.timestamp_ns = steadyNsFromMediaTime(tap.timestamp);
    [self sendPencilEvent:e hoverPose:tap.hoverPose];
}

// Before iOS 17.5 (UIKit calls only the method above where it exists).
- (void)pencilInteractionDidTap:(UIPencilInteraction*)interaction
{
    Widgets::PencilEvent e;
    e.kind      = Widgets::PencilEventKind::double_tap;
    e.preferred = pencilPreferredAction(UIPencilInteraction.preferredTapAction);
    CW_VIEW_SCOPE;
    Widgets::PencilInput::dispatch(e);
}

- (void)pencilInteraction:(UIPencilInteraction*)interaction
        didReceiveSqueeze:(UIPencilInteractionSqueeze*)squeeze API_AVAILABLE(ios(17.5))
{
    Widgets::PencilEvent e;
    switch (squeeze.phase)
    {
        case UIPencilInteractionPhaseBegan:     e.kind = Widgets::PencilEventKind::squeeze_began; break;
        case UIPencilInteractionPhaseEnded:     e.kind = Widgets::PencilEventKind::squeeze_ended; break;
        case UIPencilInteractionPhaseCancelled: e.kind = Widgets::PencilEventKind::squeeze_cancelled; break;
        default: return;  // changed: nothing to report
    }
    e.preferred = pencilPreferredAction(UIPencilInteraction.preferredSqueezeAction);
    e.timestamp_ns = steadyNsFromMediaTime(squeeze.timestamp);
    [self sendPencilEvent:e hoverPose:squeeze.hoverPose];
}

- (Widgets::Offset)offsetForTouch:(UITouch*)touch
{
    // Return coordinates in logical pixels (points), not physical pixels.
    // The Renderer converts to physical pixels internally using DPR.
    // Apple Pencil reports a sub-point position; fingers don't, and
    // preciseLocationInView: would just return the same point for them.
    const CGPoint pt = touch.type == UITouchTypePencil
        ? [touch preciseLocationInView:self]
        : [touch locationInView:self];

    // generateDrawList() paints the root tree offset by (view_insets_.left,
    // .top) — the safe-area inset (status bar / Dynamic Island) — so the
    // tree's own local origin sits that far in from the view's top-left.
    // PointerDispatcher::hitTest() expects positions in that same
    // tree-local space, so touch coordinates (which are in full-view space)
    // must have the same insets subtracted here, or every tap on a device
    // with a non-zero safe area (i.e. any iPhone) lands offset from what's
    // visually under the finger.
    Widgets::EdgeInsets insets = _renderer ? _renderer->viewInsets() : Widgets::EdgeInsets::zero();
    return { (float)pt.x - insets.left, (float)pt.y - insets.top };
}

- (float)pressureForTouch:(UITouch*)touch
{
    // UITouch.force is not 0..1: 1.0 is an *average* touch and Apple
    // Pencil reaches maximumPossibleForce (about 4.17). Normalize, so
    // PointerEvent::pressure is 0..1 as documented. A Pencil's force can
    // legitimately be 0 (the first sample of a stroke, before its estimated
    // force is refined); only a finger on hardware without force sensing
    // (force and maximumPossibleForce both 0) means "fully pressed".
    const CGFloat max_force = touch.maximumPossibleForce;
    if (max_force > 0.0)
        return std::clamp((float)(touch.force / max_force), 0.0f, 1.0f);
    return touch.type == UITouchTypePencil ? 0.0f : 1.0f;
}

- (uint64_t)timestampNsForTouch:(UITouch*)touch
{
    return steadyNsFromMediaTime(touch.timestamp);
}

- (Widgets::PointerDeviceKind)deviceKindForTouch:(UITouch*)touch
{
    return touch.type == UITouchTypePencil
        ? Widgets::PointerDeviceKind::stylus
        : Widgets::PointerDeviceKind::touch;
}

// altitudeAngle/azimuthAngleInView: are only meaningful for an actual Apple
// Pencil touch (UITouchTypePencil) — for anything else they either read 0
// or aren't reported at all, which already matches this codebase's "0.0 ==
// no tilt data" convention (see PointerEvent::tilt's doc comment), so no
// separate has-tilt check is needed before calling these.

- (float)tiltForTouch:(UITouch*)touch
{
    if (touch.type != UITouchTypePencil) return 0.0f;
    // UITouch.altitudeAngle: 0 = flat against the surface, pi/2 =
    // perpendicular to it. PointerEvent::tilt uses the opposite sense (0 =
    // perpendicular, pi/2 = flat, matching Android's AMOTION_EVENT_AXIS_TILT
    // convention) — take the complement.
    return (float)(M_PI_2 - touch.altitudeAngle);
}

- (float)tiltOrientationForTouch:(UITouch*)touch
{
    if (touch.type != UITouchTypePencil) return 0.0f;
    // UITouch.azimuthAngleInView: returns 0..2*pi, measured clockwise from
    // the view's positive x axis. PointerEvent::tilt_orientation uses
    // -pi..pi — rebase into that range.
    float azimuth = (float)[touch azimuthAngleInView:self];
    if (azimuth > (float)M_PI) azimuth -= (float)(2.0 * M_PI);
    return azimuth;
}

// ------------------------------------------------------------------
// UIResponder touch callbacks
// ------------------------------------------------------------------

// A finger's contact (PointerEvent::contact_*): UITouch's radius, for
// fingers only (a Pencil reports a fixed tip).
- (void)setContactForTouch:(UITouch*)touch onEvent:(Widgets::PointerEvent&)e
{
    if (touch.type != UITouchTypeDirect) return;
    const auto c = Widgets::TouchContact::fromRadius(touch.majorRadius, touch.majorRadiusTolerance);
    e.contact_major = c.major;
    e.contact_minor = c.minor;
    e.contact_tolerance = c.tolerance;
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    CW_VIEW_SCOPE;
    (void)event;
    if (!_dispatcher) return;
    // `button` intentionally stays at its default (primary) here -- touch
    // has no button concept, and a Bluetooth mouse/trackpad on iPadOS
    // surfaces as UITouchTypeIndirectPointer / UIPointerInteraction, a
    // separate API this codebase doesn't handle yet.
    for (UITouch* touch in touches)
    {
        Widgets::PointerEvent e{
            .kind        = Widgets::PointerEventKind::down,
            .pointer_id  = [self acquirePointerIdForTouch:touch],
            .position    = [self offsetForTouch:touch],
            .pressure    = [self pressureForTouch:touch],
            .device_kind = [self deviceKindForTouch:touch],
            .tilt        = [self tiltForTouch:touch],
            .tilt_orientation = [self tiltOrientationForTouch:touch],
            .timestamp_ns = [self timestampNsForTouch:touch]};
        [self setContactForTouch:touch onEvent:e];
        _dispatcher->handlePointerEvent(e);
    }
    [self drawForInput];
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    CW_VIEW_SCOPE;
    (void)event;
    if (!_dispatcher) return;
    for (UITouch* touch in touches)
    {
        // The pointer id comes from the main touch: coalesced and predicted
        // touches are separate UITouch objects.
        const int32_t pointer_id = [self acquirePointerIdForTouch:touch];
        const Widgets::PointerDeviceKind device_kind = [self deviceKindForTouch:touch];

        // Every sample since the last event (Apple Pencil: 240 Hz), oldest
        // first; the last one is `touch` itself.
        NSArray<UITouch*>* samples = Widgets::StylusInputOptions::coalesced_samples
            ? [event coalescedTouchesForTouch:touch] : nil;
        if (samples.count == 0) samples = @[touch];

        NSArray<UITouch*>* predicted = Widgets::StylusInputOptions::predicted_samples
            ? [event predictedTouchesForTouch:touch] : nil;

        const NSUInteger last = samples.count - 1;
        for (NSUInteger i = 0; i < samples.count; ++i)
        {
            UITouch* sample = samples[i];
            Widgets::PointerEvent e{
                .kind        = Widgets::PointerEventKind::move,
                .pointer_id  = pointer_id,
                .position    = [self offsetForTouch:sample],
                .pressure    = [self pressureForTouch:sample],
                .device_kind = device_kind,
                .tilt        = [self tiltForTouch:sample],
                .tilt_orientation = [self tiltOrientationForTouch:sample],
                .timestamp_ns = [self timestampNsForTouch:sample]};
            [self setContactForTouch:sample onEvent:e];
            if (i == last)
            {
                for (UITouch* p in predicted)
                {
                    if (e.predicted_count >= Widgets::PointerEvent::kMaxPredictedSamples) break;
                    e.predicted[e.predicted_count++] = {
                        .position         = [self offsetForTouch:p],
                        .pressure         = [self pressureForTouch:p],
                        .tilt             = [self tiltForTouch:p],
                        .tilt_orientation = [self tiltOrientationForTouch:p],
                        .timestamp_ns     = [self timestampNsForTouch:p]};
                }
            }
            _dispatcher->handlePointerEvent(e);
        }
    }
    [self drawForInput];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    CW_VIEW_SCOPE;
    (void)event;
    if (!_dispatcher) return;
    for (UITouch* touch in touches)
    {
        _dispatcher->handlePointerEvent({
            .kind        = Widgets::PointerEventKind::up,
            .pointer_id  = [self acquirePointerIdForTouch:touch],
            .position    = [self offsetForTouch:touch],
            .pressure    = 0.0f,
            .device_kind = [self deviceKindForTouch:touch],
            .timestamp_ns = [self timestampNsForTouch:touch]});
        [self releasePointerIdForTouch:touch];
    }
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    CW_VIEW_SCOPE;
    (void)event;
    if (!_dispatcher) return;
    for (UITouch* touch in touches)
    {
        _dispatcher->handlePointerEvent({
            .kind        = Widgets::PointerEventKind::cancel,
            .pointer_id  = [self acquirePointerIdForTouch:touch],
            .position    = [self offsetForTouch:touch],
            .pressure    = 0.0f,
            .device_kind = [self deviceKindForTouch:touch]});
        [self releasePointerIdForTouch:touch];
    }
}

// ============================================================================
// Physical keyboard (UIPress) — mirrors src/macos/run_app.mm's keyDown:/
// keyUp:. A Bluetooth/Smart Keyboard, or (in Simulator) the host Mac's own
// keyboard, delivers presses here via UIKit's hardware-keyboard API
// (iOS 13.4+) rather than through UIKeyInput, which only ever sees the
// characters a text-composition session accepts. Requires this view to be
// first responder — see CampelloViewController's viewDidLoad, which calls
// becomeFirstResponder proactively (not just reactively when a TextField
// gains focus) so global shortcuts work even with nothing focused.
// ============================================================================

- (void)pressesBegan:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    CW_VIEW_SCOPE;
    // Presses that carry a UIKey are always fully handled below (either
    // routed into text insertion or into FocusManager), so they're removed
    // here before forwarding to super. Any press WITHOUT a UIKey (e.g. from
    // a game controller) is left in and still reaches super's default
    // handling. Forwarding an already-handled UIKey press to super would
    // let UIKit's own UIResponder implementation auto-bridge it into
    // insertText:/deleteBackward a second time — since this view conforms
    // to UIKeyInput — producing a duplicate/garbled character on every
    // hardware keystroke.
    NSMutableSet<UIPress*>* unhandledPresses = [presses mutableCopy];
    for (UIPress* press in presses)
    {
        UIKey* key = press.key;
        if (!key) { continue; }
        [unhandledPresses removeObject:press];

        Widgets::KeyCode keyCode  = iosHIDUsageToKeyCode(key.keyCode);
        uint32_t         modifiers = iosModifiersToKeyModifiers(key.modifierFlags);

        // Mirrors macOS's isNavigationKey/isSpecialKey split: these never
        // flow through UIKeyInput's text-composition pipeline (insertText:/
        // deleteBackward), so they must be routed to FocusManager directly
        // regardless of whether a TextField currently has input focus.
        BOOL isNavigationKey =
            (keyCode == Widgets::KeyCode::left  || keyCode == Widgets::KeyCode::right ||
             keyCode == Widgets::KeyCode::up    || keyCode == Widgets::KeyCode::down  ||
             keyCode == Widgets::KeyCode::home  || keyCode == Widgets::KeyCode::end   ||
             keyCode == Widgets::KeyCode::page_up || keyCode == Widgets::KeyCode::page_down);

        BOOL isSpecialKey =
            (keyCode == Widgets::KeyCode::escape || keyCode == Widgets::KeyCode::tab ||
             keyCode == Widgets::KeyCode::enter  || keyCode == Widgets::KeyCode::backspace ||
             keyCode == Widgets::KeyCode::delete_forward ||
             keyCode == Widgets::KeyCode::f1  || keyCode == Widgets::KeyCode::f2  ||
             keyCode == Widgets::KeyCode::f3  || keyCode == Widgets::KeyCode::f4  ||
             keyCode == Widgets::KeyCode::f5  || keyCode == Widgets::KeyCode::f6  ||
             keyCode == Widgets::KeyCode::f7  || keyCode == Widgets::KeyCode::f8  ||
             keyCode == Widgets::KeyCode::f9  || keyCode == Widgets::KeyCode::f10 ||
             keyCode == Widgets::KeyCode::f11 || keyCode == Widgets::KeyCode::f12);

        // A Command- or Control-held keystroke is an app/system shortcut by
        // convention, never text composition — see macOS's identical
        // hasCommandModifier check for why this must bypass text input even
        // while a TextField holds it.
        BOOL hasShortcutModifier =
            (modifiers & (Widgets::KeyModifiers::meta | Widgets::KeyModifiers::ctrl)) != 0;

        if (_textInputManager && _textInputManager->hasInputTarget() &&
            !hasShortcutModifier && !isNavigationKey && !isSpecialKey)
        {
            // Plain character key while a TextField is focused. Unlike the
            // on-screen keyboard — whose taps call insertText: directly —
            // UIKit does NOT automatically bridge hardware key presses into
            // a custom UITextInput's insertText:/deleteBackward; for a
            // built-in UITextField that translation is hidden inside
            // Apple's own implementation, but ours has to do it explicitly
            // here, or hardware typing does nothing while the on-screen
            // keyboard is showing.
            if (key.characters.length > 0)
                [self insertText:key.characters];
            continue;
        }

        if (_focusManager)
        {
            Widgets::KeyEvent ke;
            ke.kind      = Widgets::KeyEventKind::down;
            ke.key_code  = keyCode;
            ke.modifiers = modifiers;
            ke.character = key.characters.length > 0
                ? (uint32_t)[key.characters characterAtIndex:0] : 0u;
            _focusManager->handleKeyEvent(ke);
        }
    }
    if (unhandledPresses.count > 0)
        [super pressesBegan:unhandledPresses withEvent:event];
}

- (void)pressesEnded:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    CW_VIEW_SCOPE;
    if (_focusManager)
    {
        for (UIPress* press in presses)
        {
            UIKey* key = press.key;
            if (!key) continue;
            Widgets::KeyEvent ke;
            ke.kind      = Widgets::KeyEventKind::up;
            ke.key_code  = iosHIDUsageToKeyCode(key.keyCode);
            ke.modifiers = iosModifiersToKeyModifiers(key.modifierFlags);
            ke.character = 0;
            _focusManager->handleKeyEvent(ke);
        }
    }
    [super pressesEnded:presses withEvent:event];
}

- (void)pressesCancelled:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    // Treat a cancelled press the same as a release — matches
    // touchesCancelled:'s "cancel is a variant of up" handling above.
    [self pressesEnded:presses withEvent:event];
}

// ============================================================================
// UIKeyInput
// ============================================================================

- (BOOL)hasText
{
    auto* controller = _textInputManager->activeController();
    return controller && !controller->text().empty();
}

- (void)insertText:(NSString*)text
{
    CW_VIEW_SCOPE;
    if (!_textInputManager) return;

    // Filter standalone dead keys (e.g. Bluetooth keyboard accents)
    if (text.length == 1 && !_textInputManager->isComposing()) {
        unichar c = [text characterAtIndex:0];
        BOOL isDeadKey = (c == 0x00B4 || c == 0x0060 || c == 0x005E || c == 0x007E ||
                          c == 0x00A8 || c == 0x02C6 || c == 0x02DC || c == 0x02D9 ||
                          c == 0x00B8 || c == 0x02CA || c == 0x02CB);
        if (isDeadKey) return;
    }

    if (_textInputManager->isComposing())
        _textInputManager->commitComposing();

    _textInputManager->insertText([text UTF8String]);
}

- (void)deleteBackward
{
    CW_VIEW_SCOPE;
    auto* controller = _textInputManager->activeController();
    if (controller) controller->deleteBackward();
}

// ============================================================================
// UITextInput
// ============================================================================

- (UITextRange*)selectedTextRange
{
    auto* controller = _textInputManager->activeController();
    if (!controller) return nil;
    int start = controller->selectionStart();
    int end   = controller->selectionEnd();
    return [CampelloTextRange rangeWithNSRange:NSMakeRange(start, end - start)];
}

- (void)setSelectedTextRange:(UITextRange*)selectedTextRange
{
    CW_VIEW_SCOPE;
    auto* controller = _textInputManager->activeController();
    if (!controller) return;
    CampelloTextRange* r = (CampelloTextRange*)selectedTextRange;
    int start = static_cast<int>(r.range.location);
    int end   = static_cast<int>(NSMaxRange(r.range));
    controller->setSelection(start, end);
}

- (UITextRange*)markedTextRange
{
    auto* controller = _textInputManager->activeController();
    if (!controller || !controller->isComposing()) return nil;
    int start = controller->composingStart();
    int end   = controller->composingEnd();
    return [CampelloTextRange rangeWithNSRange:NSMakeRange(start, end - start)];
}

- (void)setMarkedText:(NSString*)markedText selectedRange:(NSRange)selectedRange
{
    CW_VIEW_SCOPE;
    if (!_textInputManager) return;

    // Skip standalone dead-key accents
    if (markedText.length == 1) {
        unichar c = [markedText characterAtIndex:0];
        BOOL isDeadKey = (c == 0x00B4 || c == 0x0060 || c == 0x005E || c == 0x007E ||
                          c == 0x00A8 || c == 0x02C6 || c == 0x02DC || c == 0x02D9 ||
                          c == 0x00B8 || c == 0x02CA || c == 0x02CB);
        if (isDeadKey) return;
    }

    _textInputManager->updateComposingText([markedText UTF8String]);

    auto* controller = _textInputManager->activeController();
    if (controller) {
        int selStart = controller->composingStart() + static_cast<int>(selectedRange.location);
        int selEnd   = selStart + static_cast<int>(selectedRange.length);
        controller->setSelection(selStart, selEnd);
    }
}

- (void)unmarkText
{
    CW_VIEW_SCOPE;
    if (_textInputManager)
        _textInputManager->commitComposing();
}

- (NSDictionary*)markedTextStyle { return nil; }
- (void)setMarkedTextStyle:(NSDictionary*)markedTextStyle { (void)markedTextStyle; }

- (UITextPosition*)beginningOfDocument
{
    return [CampelloTextPosition positionWithIndex:0];
}

- (UITextPosition*)endOfDocument
{
    auto* controller = _textInputManager->activeController();
    NSInteger len = controller ? static_cast<NSInteger>(controller->text().size()) : 0;
    return [CampelloTextPosition positionWithIndex:len];
}

- (UITextRange*)textRangeFromPosition:(UITextPosition*)fromPosition toPosition:(UITextPosition*)toPosition
{
    NSInteger from = ((CampelloTextPosition*)fromPosition).index;
    NSInteger to   = ((CampelloTextPosition*)toPosition).index;
    if (from > to) std::swap(from, to);
    return [CampelloTextRange rangeWithNSRange:NSMakeRange(from, to - from)];
}

- (UITextPosition*)positionFromPosition:(UITextPosition*)position offset:(NSInteger)offset
{
    NSInteger idx = ((CampelloTextPosition*)position).index + offset;
    auto* controller = _textInputManager->activeController();
    NSInteger maxLen = controller ? static_cast<NSInteger>(controller->text().size()) : 0;
    idx = std::max<NSInteger>(0, std::min(idx, maxLen));
    return [CampelloTextPosition positionWithIndex:idx];
}

- (NSComparisonResult)comparePosition:(UITextPosition*)position toPosition:(UITextPosition*)other
{
    NSInteger a = ((CampelloTextPosition*)position).index;
    NSInteger b = ((CampelloTextPosition*)other).index;
    if (a < b) return NSOrderedAscending;
    if (a > b) return NSOrderedDescending;
    return NSOrderedSame;
}

- (NSInteger)offsetFromPosition:(UITextPosition*)from toPosition:(UITextPosition*)toPosition
{
    return ((CampelloTextPosition*)toPosition).index - ((CampelloTextPosition*)from).index;
}

- (UITextPosition*)positionFromPosition:(UITextPosition*)position inDirection:(UITextLayoutDirection)direction offset:(NSInteger)offset
{
    (void)direction;
    return [self positionFromPosition:position offset:offset];
}

- (UITextPosition*)positionWithinRange:(UITextRange*)range farthestInDirection:(UITextLayoutDirection)direction
{
    CampelloTextRange* r = (CampelloTextRange*)range;
    switch (direction) {
        case UITextLayoutDirectionUp:
        case UITextLayoutDirectionLeft:  return r.start;
        case UITextLayoutDirectionDown:
        case UITextLayoutDirectionRight: return r.end;
        default:                         return r.end;
    }
}

- (UITextRange*)characterRangeByExtendingPosition:(UITextPosition*)position inDirection:(UITextLayoutDirection)direction
{
    NSInteger idx = ((CampelloTextPosition*)position).index;
    auto* controller = _textInputManager->activeController();
    NSInteger maxLen = controller ? static_cast<NSInteger>(controller->text().size()) : 0;

    switch (direction) {
        case UITextLayoutDirectionUp:
        case UITextLayoutDirectionLeft:
            if (idx > 0) return [CampelloTextRange rangeWithNSRange:NSMakeRange(idx - 1, 1)];
            return [CampelloTextRange rangeWithNSRange:NSMakeRange(idx, 0)];
        case UITextLayoutDirectionDown:
        case UITextLayoutDirectionRight:
        default:
            if (idx < maxLen) return [CampelloTextRange rangeWithNSRange:NSMakeRange(idx, 1)];
            return [CampelloTextRange rangeWithNSRange:NSMakeRange(idx, 0)];
    }
}

- (NSWritingDirection)baseWritingDirectionForPosition:(UITextPosition*)position inDirection:(UITextStorageDirection)direction
{
    (void)position; (void)direction;
    return NSWritingDirectionLeftToRight;
}

- (void)setBaseWritingDirection:(NSWritingDirection)writingDirection forRange:(UITextRange*)range
{
    (void)writingDirection; (void)range;
}

- (CGRect)firstRectForRange:(UITextRange*)range
{
    auto rect = _textInputManager->getCharacterRect(
        static_cast<int>(((CampelloTextRange*)range).range.location));
    return CGRectMake(rect[0], rect[1], std::max(rect[2], 1.0f), std::max(rect[3], 1.0f));
}

- (CGRect)caretRectForPosition:(UITextPosition*)position
{
    auto rect = _textInputManager->getCharacterRect(
        static_cast<int>(((CampelloTextPosition*)position).index));
    return CGRectMake(rect[0], rect[1], std::max(rect[2], 1.0f), std::max(rect[3], 1.0f));
}

- (UITextPosition*)closestPositionToPoint:(CGPoint)point
{
    if (!_textInputManager) return [self endOfDocument];
    
    int idx = _textInputManager->getPositionForPoint(static_cast<float>(point.x),
                                                      static_cast<float>(point.y));
    auto* controller = _textInputManager->activeController();
    int maxLen = controller ? static_cast<int>(controller->text().size()) : 0;
    idx = std::max(0, std::min(idx, maxLen));
    return [CampelloTextPosition positionWithIndex:idx];
}

- (UITextPosition*)closestPositionToPoint:(CGPoint)point withinRange:(UITextRange*)range
{
    CampelloTextRange* r = (CampelloTextRange*)range;
    if (!_textInputManager) return r.start;
    
    int idx = _textInputManager->getPositionForPoint(static_cast<float>(point.x),
                                                      static_cast<float>(point.y));
    int start = static_cast<int>(r.range.location);
    int end   = static_cast<int>(r.range.location + r.range.length);
    idx = std::max(start, std::min(idx, end));
    return [CampelloTextPosition positionWithIndex:idx];
}

- (UITextRange*)characterRangeAtPoint:(CGPoint)point
{
    if (!_textInputManager) return [CampelloTextRange rangeWithNSRange:NSMakeRange(0, 0)];
    
    int idx = _textInputManager->getPositionForPoint(static_cast<float>(point.x),
                                                      static_cast<float>(point.y));
    auto* controller = _textInputManager->activeController();
    int maxLen = controller ? static_cast<int>(controller->text().size()) : 0;
    idx = std::max(0, std::min(idx, maxLen));
    return [CampelloTextRange rangeWithNSRange:NSMakeRange(idx, 0)];
}

- (NSString*)textInRange:(UITextRange*)range
{
    auto* controller = _textInputManager->activeController();
    if (!controller) return @"";
    CampelloTextRange* r = (CampelloTextRange*)range;
    const std::string& text = controller->text();
    NSUInteger start = r.range.location;
    NSUInteger len   = r.range.length;
    if (start >= text.size()) return @"";
    if (start + len > text.size()) len = text.size() - start;
    std::string sub = text.substr(static_cast<size_t>(start), static_cast<size_t>(len));
    return [NSString stringWithUTF8String:sub.c_str()];
}

- (void)replaceRange:(UITextRange*)range withText:(NSString*)text
{
    CW_VIEW_SCOPE;
    auto* controller = _textInputManager->activeController();
    if (!controller) return;
    CampelloTextRange* r = (CampelloTextRange*)range;
    int start = static_cast<int>(r.range.location);
    int end   = static_cast<int>(NSMaxRange(r.range));
    controller->setSelection(start, end);
    controller->insertText([text UTF8String]);
}

- (NSArray<UITextSelectionRect*>*)selectionRectsForRange:(UITextRange*)range
{
    (void)range;
    return @[];
}

- (id<UITextInputTokenizer>)tokenizer
{
    if (!_tokenizer) {
        _tokenizer = [[UITextInputStringTokenizer alloc] initWithTextInput:self];
    }
    return _tokenizer;
}

@end

// ---------------------------------------------------------------------------
// CampelloUIWindow / CampelloViewController
// ---------------------------------------------------------------------------

@implementation CampelloUIWindow

- (void)sendEvent:(UIEvent*)event
{
    // Touches and presses belong to this window's View (Phase 17).
    Widgets::View::Scope scope(_widgetsView);
    [super sendEvent:event];
}

// A shake, to DeviceShake. Motion goes to the first responder and up from
// there, or to the window if there's none: here it's seen either way.
// Handled, it isn't passed on: UIKit would answer it too, with the
// responder's NSUndoManager.
- (void)motionEnded:(UIEventSubtype)motion withEvent:(UIEvent*)event
{
    if (motion != UIEventSubtypeMotionShake || !Widgets::DeviceShake::handler() ||
        self.rootViewController.presentedViewController)
    {
        [super motionEnded:motion withEvent:event];
        return;
    }
    Widgets::View::Scope scope(_widgetsView);
    Widgets::ShakeEvent e;
    e.undo_enabled = UIAccessibilityIsShakeToUndoEnabled();
    e.timestamp_ns = steadyNsFromMediaTime(event.timestamp);
    Widgets::DeviceShake::dispatch(e);
}

@end

@implementation CampelloViewController
{
    Widgets::View*                       _widgetsView;  // not owned
    std::shared_ptr<GPU::Device>         _device;
    std::shared_ptr<Widgets::RenderBox>  _root;
    CampelloMTKView*                     _metalView;
}

- (instancetype)initWithWidgetsView:(Widgets::View*)view
                             device:(std::shared_ptr<GPU::Device>)device
{
    if (!(self = [super initWithNibName:nil bundle:nil])) return nil;
    _widgetsView = view;
    _device      = std::move(device);
    return self;
}

- (void)viewDidLoad
{
    [super viewDidLoad];

    id<MTLDevice> mtlDevice = MTLCreateSystemDefaultDevice();
    if (!mtlDevice || !_device || !_widgetsView)
    {
        NSLog(@"campello_widgets: Metal is not supported on this device");
        return;
    }

    _metalView = [[CampelloMTKView alloc] initWithFrame:self.view.bounds
                                                 device:mtlDevice
                                            widgetsView:_widgetsView
                                              gpuDevice:_device];
    _metalView.colorPixelFormat         = MTLPixelFormatBGRA8Unorm;
    if (Widgets::DisplayOptions::wide_color && Widgets::screenShowsDisplayP3())
    {
        // Wide colour: 16-bit float, extended-range sRGB (DisplayOptions::wide_color).
        _metalView.colorPixelFormat = MTLPixelFormatRGBA16Float;
        CGColorSpaceRef extended = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
        ((CAMetalLayer*)_metalView.layer).colorspace = extended;
        CGColorSpaceRelease(extended);
    }
    Widgets::DisplayOptions::wide_color_active = _metalView.colorPixelFormat == MTLPixelFormatRGBA16Float;
    _metalView.depthStencilPixelFormat  = MTLPixelFormatInvalid;
    const Widgets::Color background     = self.appearance.background;
    _metalView.background               = background;
    _metalView.clearColor               = MTLClearColorMake(background.r, background.g, background.b, background.a);
    // Also what shows for a moment while the window rotates or resizes.
    self.view.backgroundColor = [UIColor colorWithRed:background.r green:background.g
                                                 blue:background.b alpha:background.a];
    _metalView.autoresizingMask         =
        UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    __weak CampelloViewController* weakSelf = self;
    _metalView.onTraitsChanged = ^{
        CampelloViewController* strongSelf = weakSelf;
        if (strongSelf && strongSelf.onMetricsChanged) strongSelf.onMetricsChanged();
    };
    [self.view addSubview:_metalView];

    if (self.onLoaded) self.onLoaded(self);
    if (_root) [_metalView setRootRenderBox:_root];
    [self updateSafeAreaInsets];
}

- (void)setRootRenderBox:(std::shared_ptr<Widgets::RenderBox>)root
{
    _root = std::move(root);
    if (!_metalView) return;  // applied in viewDidLoad
    [_metalView setRootRenderBox:_root];
    [self updateSafeAreaInsets];
}

- (Widgets::WindowMetrics)windowMetrics
{
    if (!_metalView) return Widgets::WindowMetrics{};
    return [_metalView windowMetrics];
}

- (void)detach
{
    _root.reset();
    [_metalView detach];
    _widgetsView = nullptr;
    self.onLoaded = nil;
    self.onMetricsChanged = nil;
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    // Proactively claim first responder so hardware-keyboard presses
    // (pressesBegan:/pressesEnded: on CampelloMTKView) are delivered from
    // the start — not just once a TextField requests it via
    // setOnInputTargetChanged — so global shortcuts (e.g. the gallery's
    // Cmd/Ctrl+D debug-overlay toggle) work with nothing focused. Done here
    // rather than viewDidLoad: the view isn't guaranteed to be in a window
    // yet at that point, and becomeFirstResponder silently no-ops outside one.
    [_metalView becomeFirstResponder];
}

- (BOOL)prefersStatusBarHidden
{
    return self.appearance.status_bar_hidden ? YES : [super prefersStatusBarHidden];
}

- (BOOL)prefersHomeIndicatorAutoHidden
{
    return self.appearance.home_indicator_auto_hidden ? YES : [super prefersHomeIndicatorAutoHidden];
}

- (void)viewSafeAreaInsetsDidChange
{
    [super viewSafeAreaInsetsDidChange];
    [self updateSafeAreaInsets];
    if (self.onMetricsChanged) self.onMetricsChanged();
}

- (void)viewDidLayoutSubviews
{
    [super viewDidLayoutSubviews];
    [self updateSafeAreaInsets];
    if (self.onMetricsChanged) self.onMetricsChanged();
    // View bounds may have changed (rotation, split-screen resize) — request a
    // frame so the widget tree lays out at the new size.
    if (_widgetsView) _widgetsView->requestFrame();
}

- (void)updateSafeAreaInsets
{
    Widgets::Renderer* renderer = [_metalView renderer];
    if (!renderer) return;

    // Edge to edge: the tree gets the whole window; the safe area stays
    // MediaQuery's padding (windowMetrics) for SafeArea to use.
    if (self.appearance.edge_to_edge)
    {
        renderer->setViewInsets(Widgets::EdgeInsets::zero());
        return;
    }
    // safeAreaInsets are already in logical points; no need to multiply by scale.
    UIEdgeInsets safeInsets = self.view.safeAreaInsets;
    Widgets::EdgeInsets insets;
    insets.left   = static_cast<float>(safeInsets.left);
    insets.top    = static_cast<float>(safeInsets.top);
    insets.right  = static_cast<float>(safeInsets.right);
    insets.bottom = static_cast<float>(safeInsets.bottom);
    renderer->setViewInsets(insets);
}

@end

// ---------------------------------------------------------------------------
// The main window: hosts the widget tree's root View
// ---------------------------------------------------------------------------

namespace {

void mountTreeIfNeeded(CampelloViewController* controller)
{
    if (gApp->root_element) return;

    const Widgets::WindowMetrics m = [controller windowMetrics];
    Widgets::MediaQueryData media;
    media.device_pixel_ratio  = m.device_pixel_ratio;
    media.platform_brightness = getSystemBrightness();
    media.logical_size        = m.logical_size;
    media.padding             = m.padding;
    gApp->media = media;

    auto wrappedRoot = Widgets::mw<Widgets::MediaQuery>(media, gRootWidget);
    gApp->root_element = wrappedRoot->createElement();
    {
        Widgets::View::Scope view_scope(gApp->view.get());
        gApp->root_element->mount(nullptr);
    }

    auto* roe = gApp->root_element->findDescendantRenderObjectElement();
    if (!roe) return;
    gApp->root_box = std::dynamic_pointer_cast<Widgets::RenderBox>(roe->sharedRenderObject());
}

// Size, safe area or brightness of the main window changed: a new MediaQuery.
void updateMainMediaQuery(CampelloViewController* controller)
{
    if (!gApp->root_element) return;
    const Widgets::WindowMetrics m = [controller windowMetrics];
    Widgets::MediaQueryData data = gApp->media;
    data.device_pixel_ratio  = m.device_pixel_ratio;
    data.logical_size        = m.logical_size;
    data.padding             = m.padding;
    data.platform_brightness = getSystemBrightness();
    if (!(data != gApp->media)) return;
    gApp->media = data;
    Widgets::View::Scope view_scope(gApp->view.get());
    gApp->root_element->update(Widgets::mw<Widgets::MediaQuery>(gApp->media, gRootWidget));
    Widgets::FrameScheduler::scheduleFrame();
}

} // namespace

void cwIOSAttachMain(CampelloUIWindow* window)
{
    if (!gApp) return;
    cwIOSDetachMain();
    if (gApp->legacy_window && gApp->legacy_window != window) {
        // A scene took over from the fallback window.
        gApp->legacy_window.hidden = YES;
        gApp->legacy_window.rootViewController = nil;
        gApp->legacy_window = nil;
    }
    auto* controller = [[CampelloViewController alloc] initWithWidgetsView:gApp->view.get()
                                                                    device:gApp->device];
    controller.appearance = gOptions;
    __weak CampelloViewController* weakController = controller;
    controller.onLoaded = ^(CampelloViewController* c) {
        mountTreeIfNeeded(c);
        [c setRootRenderBox:gApp->root_box];
    };
    controller.onMetricsChanged = ^{
        if (CampelloViewController* c = weakController) updateMainMediaQuery(c);
    };
    gApp->main_controller = controller;
    window.widgetsView = gApp->view.get();
    window.rootViewController = controller;
    [window makeKeyAndVisible];
}

void cwIOSDetachMain()
{
    if (!gApp || !gApp->main_controller) return;
    [gApp->main_controller detach];
    gApp->main_controller = nil;
}

bool cwIOSMainAttached()
{
    // Hosted by the no-scene fallback window doesn't count: a scene replaces it.
    return gApp && gApp->main_controller != nil && gApp->legacy_window == nil;
}

std::shared_ptr<GPU::Device> cwIOSDevice()
{
    return gApp ? gApp->device : nullptr;
}

// ---------------------------------------------------------------------------
// CampelloAppDelegate
// ---------------------------------------------------------------------------

@interface CampelloAppDelegate : UIResponder <UIApplicationDelegate>
@property (strong, nonatomic) UIWindow* window;
@end

@implementation CampelloAppDelegate

- (BOOL)application:(UIApplication*)application
    didFinishLaunchingWithOptions:(NSDictionary*)launchOptions
{
    (void)launchOptions;

    // Process-wide state, before any window (scene) connects.
    gApp = new IOSApp();
    gApp->device = GPU::Device::createDefaultDevice(nullptr);
    if (!gApp->device) NSLog(@"campello_widgets: failed to create campello_gpu device");

    // The main window's View owns its dispatcher, focus and text input
    // managers and frame hook; makePrimary() also installs them as the
    // process-wide fallbacks, so code without a window context behaves as
    // before. Created before mounting so render objects register with it.
    gApp->view = std::make_unique<Widgets::View>();
    gApp->view->makePrimary();
    gApp->ticker = std::make_unique<Widgets::TickerScheduler>();
    Widgets::TickerScheduler::setActive(gApp->ticker.get());
    Widgets::ThreadChecker::instance().bindToCurrentThread();
    if (gOptions.keep_display_awake) application.idleTimerDisabled = YES;

    // More windows (iPadOS scenes, external displays), when the app runs
    // with the UIScene lifecycle (UIApplicationSceneManifest in Info.plist).
    if (gApp->device)
    {
        gApp->windowing = makeIOSPlatformWindowing(gApp->device);
        Widgets::PlatformWindowing::setInstance(gApp->windowing.get());
    }

    // Windows come from scenes (CampelloSceneDelegate). Because this
    // delegate implements configurationForConnectingSceneSession:, UIKit
    // uses scenes even without UIApplicationSceneManifest; should no scene
    // connect anyway (the legacy, window-only lifecycle), fall back to one
    // UIWindow of our own once launching is done.
    __weak CampelloAppDelegate* weakSelf = self;
    dispatch_async(dispatch_get_main_queue(), ^{
        CampelloAppDelegate* strongSelf = weakSelf;
        if (!strongSelf || !gApp || gApp->main_controller) return;
        auto* window = [[CampelloUIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
        strongSelf.window   = window;
        gApp->legacy_window = window;
        cwIOSAttachMain(window);
    });
    (void)application;
    return YES;
}

// Files opened in the app without scenes (the legacy lifecycle); with
// scenes they come to CampelloSceneDelegate.
- (BOOL)application:(UIApplication*)application
            openURL:(NSURL*)url
            options:(NSDictionary<UIApplicationOpenURLOptionsKey, id>*)options
{
    (void)application;
    (void)options;
    if (!url.isFileURL) return NO;
    cwIOSOpenURLs(@[url]);
    return YES;
}

// Every scene, whatever its role, is handled by CampelloSceneDelegate:
// configured here so Info.plist doesn't have to name classes.
- (UISceneConfiguration*)application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)connectingSceneSession
                                   options:(UISceneConnectionOptions*)options
{
    (void)application;
    (void)options;
    UISceneConfiguration* config =
        // No name: nothing to look up in Info.plist's UISceneConfigurations.
        [[UISceneConfiguration alloc] initWithName:nil
                                       sessionRole:connectingSceneSession.role];
    config.delegateClass = [CampelloSceneDelegate class];
    return config;
}

@end

// ---------------------------------------------------------------------------
// runApp()
// ---------------------------------------------------------------------------

namespace systems::leal::campello_widgets
{
    // Namespace aliases for use inside this namespace block
    namespace GPU     = ::systems::leal::campello_gpu;
    namespace Widgets = ::systems::leal::campello_widgets;

int runApp(int argc, char** argv, WidgetRef root_widget)
{
    return runApp(argc, argv, std::move(root_widget), IosAppOptions{});
}

int runApp(int argc, char** argv, WidgetRef root_widget, const IosAppOptions& options)
{
    gRootWidget = std::move(root_widget);
    gOptions    = options;

    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil,
            NSStringFromClass([CampelloAppDelegate class]));
    }
}

} // namespace systems::leal::campello_widgets
