#import <campello_widgets/macos/run_app.hpp>
#include <algorithm>
#include <cmath>
#import <campello_widgets/campello_widgets.hpp>
#import <campello_widgets/ui/system_mouse_cursor.hpp>
#import <campello_widgets/widgets/window.hpp>
#import <campello_widgets/widgets/element.hpp>
#import <campello_widgets/widgets/render_object_element.hpp>
#import <campello_widgets/widgets/platform_menu_delegate.hpp>
#include <campello_widgets/ui/open_files.hpp>
#import <campello_widgets/ui/renderer.hpp>
#import <campello_widgets/ui/render_box.hpp>
#import <campello_widgets/ui/pointer_event.hpp>
#import <campello_widgets/ui/pointer_dispatcher.hpp>
#import <campello_widgets/ui/pencil_input.hpp>
#import <campello_widgets/ui/frame_timings.hpp>
#import <campello_widgets/ui/view.hpp>
#import <campello_widgets/ui/key_event.hpp>
#import <campello_widgets/ui/focus_manager.hpp>
#import <campello_widgets/ui/text_input_manager.hpp>
#import <campello_widgets/ui/ticker.hpp>
#import <campello_widgets/ui/frame_scheduler.hpp>
#import <campello_widgets/ui/thread_checker.hpp>
#import <campello_widgets/ui/raster_thread.hpp>
#import <campello_widgets/diagnostics/widget_inspector.hpp>

#include <chrono>

#import <campello_gpu/device.hpp>
#import <campello_gpu/texture_view.hpp>
#import <campello_gpu/constants/pixel_format.hpp>

#import "../gpu/metal/metal_draw_backend.hpp"
#import "macos_window_internal.h"
#include "../ui/pen_lean.hpp"
#import <campello_widgets/ui/platform_windowing.hpp>
#import <campello_gpu/surface.hpp>

#import <Cocoa/Cocoa.h>
#import <MetalKit/MetalKit.h>

// Forward declaration for PlatformMenuDelegate initialization
extern "C" void campello_widgets_initialize_macos_menu_delegate();

// Namespace aliases - using global qualification to work correctly in Unity Build
namespace GPU     = ::systems::leal::campello_gpu;
namespace Widgets = ::systems::leal::campello_widgets;

// ---------------------------------------------------------------------------
// Internal state passed from runApp() to the delegates
// ---------------------------------------------------------------------------
namespace {
    Widgets::WidgetRef gRootWidget;
    std::string        gTitle;
    float              gWidth  = 800.0f;
    float              gHeight = 600.0f;
    MTKView*           gMetalView = nullptr;  // Global access for requestRefresh()
    std::shared_ptr<Widgets::Renderer> gRenderer;  // Global access for requestRefresh()
    Widgets::MediaQueryData gMediaData;

    // When non-null, runApp() will use this device instead of creating one.
    // This lets the host application share its GPU device with the widget framework.
    std::shared_ptr<GPU::Device> gExternalDevice;
    std::unique_ptr<Widgets::PlatformWindowing> gWindowing;  // secondary windows (Phase 17)

    static Widgets::Brightness getSystemBrightness()
    {
        if (@available(macOS 10.14, *)) {
            NSAppearance* appearance = NSApp.effectiveAppearance;
            if (appearance) {
                NSAppearanceName name = appearance.name;
                if ([name isEqualToString:NSAppearanceNameDarkAqua]) {
                    return Widgets::Brightness::dark;
                }
            }
        }
        return Widgets::Brightness::light;
    }
}

// ---------------------------------------------------------------------------
// Tablet pens (Wacom and the like)
// ---------------------------------------------------------------------------

// A tablet's driver moves the cursor with ordinary mouse events, and adds the
// pen's pressure, lean and buttons to them (subtype TabletPoint). Which end of
// the pen it is comes apart, as it nears the tablet (proximity).
namespace {
    bool     gPenIsEraser = false;
    uint32_t gPenButton   = Widgets::StylusButtons::none;   // held, sent to PencilInput
    id       gPenLocalMonitor  = nil;
    id       gPenGlobalMonitor = nil;

    // NSEvent.timestamp is seconds of system uptime, as CACurrentMediaTime()
    // and UITouch's: converted to steady_clock by its age now (see ios/run_app.mm).
    uint64_t steadyNsFromEventTime(NSTimeInterval t)
    {
        const double  age_s  = NSProcessInfo.processInfo.systemUptime - t;
        const int64_t now_ns = (int64_t)Widgets::FrameTimings::nowNs();
        return (uint64_t)std::max<int64_t>(0, now_ns - (int64_t)(std::max(0.0, age_s) * 1e9));
    }

    // Mouse events only: the others have no subtype to ask for.
    bool macosEventIsPen(NSEvent* event)
    {
        return event.subtype == NSEventSubtypeTabletPoint;
    }

    uint32_t macosPenButton(NSEvent* event)
    {
        const NSEventButtonMask mask = event.buttonMask;
        if (mask & NSEventButtonMaskPenLowerSide) return Widgets::StylusButtons::primary;
        if (mask & NSEventButtonMaskPenUpperSide) return Widgets::StylusButtons::secondary;
        // Not said which: the right click is the first, any other the second.
        return event.buttonNumber == 1 ? Widgets::StylusButtons::primary : Widgets::StylusButtons::secondary;
    }

    void macosFillPen(Widgets::PointerEvent& e, NSEvent* event)
    {
        e.device_kind  = gPenIsEraser ? Widgets::PointerDeviceKind::invertedStylus : Widgets::PointerDeviceKind::stylus;
        e.pressure     = std::clamp((float)event.pressure, 0.0f, 1.0f);
        e.timestamp_ns = steadyNsFromEventTime(event.timestamp);
        const NSEventButtonMask mask = event.buttonMask;
        if (mask & NSEventButtonMaskPenLowerSide) e.stylus_buttons |= Widgets::StylusButtons::primary;
        if (mask & NSEventButtonMaskPenUpperSide) e.stylus_buttons |= Widgets::StylusButtons::secondary;
        e.stylus_buttons |= gPenButton;
        // The lean along each axis, -1..1 for 60 degrees each way, x to the
        // right and y up the tablet.
        const NSPoint lean = event.tilt;
        constexpr double kMax = 60.0 * M_PI / 180.0;
        const auto l = Widgets::PenLean::fromAxes(lean.x * kMax, -lean.y * kMax);
        e.tilt             = l.tilt;
        e.tilt_orientation = l.orientation;
    }

    // The pen nears or leaves. Near, every sample is delivered (125 to 200 a
    // second) rather than the last of each batch: a stroke's corners are in
    // them. The app may be behind others as it happens, so both monitors.
    void macosPenProximity(NSEvent* event)
    {
        gPenIsEraser = event.enteringProximity && event.pointingDeviceType == NSPointingDeviceTypeEraser;
        NSEvent.mouseCoalescingEnabled = !(event.enteringProximity && Widgets::StylusInputOptions::coalesced_samples);
    }

    void macosWatchPen()
    {
        if (gPenLocalMonitor) return;
        gPenLocalMonitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskTabletProximity
                                                                handler:^NSEvent*(NSEvent* e) { macosPenProximity(e); return e; }];
        gPenGlobalMonitor = [NSEvent addGlobalMonitorForEventsMatchingMask:NSEventMaskTabletProximity
                                                                  handler:^(NSEvent* e) { macosPenProximity(e); }];
    }
}

// ---------------------------------------------------------------------------
// MTKView subclass — forwards mouse events to the PointerDispatcher
// ---------------------------------------------------------------------------

// CampelloMTKView, CampelloMTKDelegate and CampelloWindow are declared in
// macos_window_internal.h (shared with platform_windowing.mm).

CampelloWindow* campelloWindowForView(const Widgets::View* view)
{
    if (!view) return nil;
    for (NSWindow* w in NSApp.windows)
        if ([w isKindOfClass:CampelloWindow.class] && ((CampelloWindow*)w).widgetsView == view)
            return (CampelloWindow*)w;
    return nil;
}

@implementation CampelloWindow

- (BOOL)canBecomeKeyWindow
{
    return self.acceptsKey || [super canBecomeKeyWindow];
}

- (void)sendEvent:(NSEvent*)event
{
    // Everything AppKit dispatches for this window (keys, text input,
    // mouse...) runs with this window's View ambient (Phase 17).
    Widgets::View* view = Widgets::View::isAlive(_widgetsView) ? _widgetsView : Widgets::View::current();

    // A modal window blocks this one: a click or key press here brings the
    // modal forward instead (the View drops the input anyway).
    if (view && view == _widgetsView && view->isInputBlocked())
    {
        switch (event.type)
        {
        case NSEventTypeLeftMouseDown:
        case NSEventTypeRightMouseDown:
        case NSEventTypeOtherMouseDown:
        case NSEventTypeKeyDown:
            if (CampelloWindow* modal = campelloWindowForView(view->inputBlocker()))
                [modal makeKeyAndOrderFront:nil];
            NSBeep();
            return;
        default:
            break;
        }
    }

    Widgets::View::Scope scope(view);
    [super sendEvent:event];
}

@end

@implementation CampelloMTKView {
    Widgets::PointerDispatcher* _dispatcher;
    Widgets::FocusManager*      _focusManager;
    Widgets::TextInputManager*  _textInputManager;
    std::function<void()>       _appearanceChangedCallback;
    Widgets::View*              _widgetsView;
    // A trackpad pinch: magnify and rotate come as two event streams that
    // overlap; one gesture from the first began to the last ended.
    BOOL                        _magnifying;
    BOOL                        _rotating;
}

- (void)setWidgetsView:(Widgets::View*)view
{
    _widgetsView = view;
    _dispatcher       = view ? &view->pointerDispatcher() : nullptr;
    _focusManager     = view ? &view->focusManager() : nullptr;
    _textInputManager = view ? &view->textInputManager() : nullptr;
}

- (void)setDispatcher:(Widgets::PointerDispatcher*)dispatcher
{
    _dispatcher = dispatcher;
}

- (void)setFocusManager:(Widgets::FocusManager*)focusManager
{
    _focusManager = focusManager;
}

- (void)setTextInputManager:(Widgets::TextInputManager*)textInputManager
{
    _textInputManager = textInputManager;
}

- (void)setAppearanceChangedCallback:(std::function<void()>)callback
{
    _appearanceChangedCallback = std::move(callback);
}

- (void)viewDidChangeEffectiveAppearance
{
    [super viewDidChangeEffectiveAppearance];
    if (_appearanceChangedCallback) {
        _appearanceChangedCallback();
    }
}

- (BOOL)acceptsFirstResponder { return YES; }

// With several windows (Phase 17), a click on a background window (e.g. a
// button in an inspector) should act immediately, not just activate it.
- (BOOL)acceptsFirstMouse:(NSEvent*)event { (void)event; return YES; }

- (Widgets::Offset)pointerOffsetForEvent:(NSEvent*)event
{
    // Return coordinates in logical pixels (points), not physical pixels.
    // The Renderer converts to physical pixels internally using DPR.
    const CGPoint pt = [self convertPoint:event.locationInWindow fromView:nil];
    const float flipped_y = (float)(self.bounds.size.height - pt.y);

    // generateDrawList() paints the root tree offset by (view_insets_.left,
    // .top) — the safe-area inset (e.g. the camera housing on notched
    // MacBook Pros) — so the tree's own local origin sits that far in from
    // the view's top-left. PointerDispatcher::hitTest() expects positions in
    // that same tree-local space, so this must subtract the same insets, or
    // clicks land offset from what's visually under the cursor whenever the
    // inset is non-zero.
    // This window's renderer (Phase 17); the main window's global as fallback.
    Widgets::Renderer* renderer = Widgets::View::isAlive(_widgetsView) ? _widgetsView->renderer() : nullptr;
    if (!renderer) renderer = gRenderer.get();
    Widgets::EdgeInsets insets = renderer ? renderer->viewInsets() : Widgets::EdgeInsets::zero();
    return { (float)pt.x - insets.left, flipped_y - insets.top };
}

// One mouse event, the mouse's or a tablet pen's, as a PointerEvent.
- (void)sendPointer:(Widgets::PointerEventKind)kind event:(NSEvent*)event button:(Widgets::PointerButton)button
{
    if (!_dispatcher) return;
    Widgets::PointerEvent e;
    e.kind        = kind;
    e.position    = [self pointerOffsetForEvent:event];
    e.pressure    = event.type == NSEventTypeMouseMoved ? 0.0f : 1.0f;
    e.device_kind = Widgets::PointerDeviceKind::mouse;
    e.button      = button;
    if (macosEventIsPen(event))
        macosFillPen(e, event);
    _dispatcher->handlePointerEvent(e);
}

// A pen's barrel button, when its driver makes it a right or a middle click.
// With a PencilInput handler it goes there, as on Android, and the pen's
// position stays a hover (or its stroke, if the tip is down); without one
// it's the click, as a mouse's.
- (BOOL)sendPenButton:(NSEvent*)event down:(BOOL)down
{
    if (!macosEventIsPen(event) || !Widgets::PencilInput::handler()) return NO;
    if (!down && !gPenButton) return NO;   // pressed before there was a handler
    if (down) gPenButton = macosPenButton(event);
    Widgets::PencilEvent pe;
    pe.kind               = down ? Widgets::PencilEventKind::button_down : Widgets::PencilEventKind::button_up;
    pe.button             = gPenButton;
    pe.has_hover_position = true;
    pe.hover_position     = [self pointerOffsetForEvent:event];
    pe.timestamp_ns       = steadyNsFromEventTime(event.timestamp);
    if (!down) gPenButton = Widgets::StylusButtons::none;
    Widgets::PencilInput::dispatch(pe);
    return YES;
}

// The pen moving with that button held: a move, whatever the tip does.
- (BOOL)sendPenButtonDrag:(NSEvent*)event
{
    if (!gPenButton || !macosEventIsPen(event)) return NO;
    [self sendPointer:Widgets::PointerEventKind::move event:event button:Widgets::PointerButton::primary];
    return YES;
}

- (void)mouseDown:(NSEvent*)event
{
    [self sendPointer:Widgets::PointerEventKind::down event:event button:Widgets::PointerButton::primary];
}

- (void)mouseMoved:(NSEvent*)event
{
    [self sendPointer:Widgets::PointerEventKind::move event:event button:Widgets::PointerButton::primary];
}

- (void)mouseDragged:(NSEvent*)event
{
    [self sendPointer:Widgets::PointerEventKind::move event:event button:Widgets::PointerButton::primary];
}

- (void)mouseUp:(NSEvent*)event
{
    [self sendPointer:Widgets::PointerEventKind::up event:event button:Widgets::PointerButton::primary];
}

// AppKit only calls -mouseDown:/-mouseDragged:/-mouseUp: for the primary
// (left) button; right/middle clicks arrive on these separate selectors,
// which previously weren't implemented at all -- so right/middle clicks
// produced zero PointerEvents. NSEvent.buttonNumber: 0=left, 1=right,
// 2=middle, 3+=further side buttons (mapped to secondary/tertiary too,
// since PointerButton has no "further" slot -- see PointerButton's doc
// comment).
- (void)rightMouseDown:(NSEvent*)event
{
    if ([self sendPenButton:event down:YES]) return;
    [self sendPointer:Widgets::PointerEventKind::down event:event button:Widgets::PointerButton::secondary];
}

- (void)rightMouseDragged:(NSEvent*)event
{
    if ([self sendPenButtonDrag:event]) return;
    [self sendPointer:Widgets::PointerEventKind::move event:event button:Widgets::PointerButton::secondary];
}

- (void)rightMouseUp:(NSEvent*)event
{
    if ([self sendPenButton:event down:NO]) return;
    [self sendPointer:Widgets::PointerEventKind::up event:event button:Widgets::PointerButton::secondary];
}

static Widgets::PointerButton otherButton(NSEvent* event)
{
    return event.buttonNumber == 2 ? Widgets::PointerButton::tertiary : Widgets::PointerButton::unknown;
}

- (void)otherMouseDown:(NSEvent*)event
{
    if ([self sendPenButton:event down:YES]) return;
    [self sendPointer:Widgets::PointerEventKind::down event:event button:otherButton(event)];
}

- (void)otherMouseDragged:(NSEvent*)event
{
    if ([self sendPenButtonDrag:event]) return;
    [self sendPointer:Widgets::PointerEventKind::move event:event button:otherButton(event)];
}

- (void)otherMouseUp:(NSEvent*)event
{
    if ([self sendPenButton:event down:NO]) return;
    [self sendPointer:Widgets::PointerEventKind::up event:event button:otherButton(event)];
}

static Widgets::KeyCode macosKeyCodeToKeyCode(unsigned short kc)
{
    switch (kc) {
        case 0:  return Widgets::KeyCode::a;
        case 1:  return Widgets::KeyCode::s;
        case 2:  return Widgets::KeyCode::d;
        case 3:  return Widgets::KeyCode::f;
        case 4:  return Widgets::KeyCode::h;
        case 5:  return Widgets::KeyCode::g;
        case 6:  return Widgets::KeyCode::z;
        case 7:  return Widgets::KeyCode::x;
        case 8:  return Widgets::KeyCode::c;
        case 9:  return Widgets::KeyCode::v;
        case 11: return Widgets::KeyCode::b;
        case 12: return Widgets::KeyCode::q;
        case 13: return Widgets::KeyCode::w;
        case 14: return Widgets::KeyCode::e;
        case 15: return Widgets::KeyCode::r;
        case 16: return Widgets::KeyCode::y;
        case 17: return Widgets::KeyCode::t;
        case 18: return Widgets::KeyCode::digit_1;
        case 19: return Widgets::KeyCode::digit_2;
        case 20: return Widgets::KeyCode::digit_3;
        case 21: return Widgets::KeyCode::digit_4;
        case 22: return Widgets::KeyCode::digit_6;
        case 23: return Widgets::KeyCode::digit_5;
        case 25: return Widgets::KeyCode::digit_9;
        case 26: return Widgets::KeyCode::digit_7;
        case 28: return Widgets::KeyCode::digit_8;
        case 29: return Widgets::KeyCode::digit_0;
        case 31: return Widgets::KeyCode::o;
        case 32: return Widgets::KeyCode::u;
        case 34: return Widgets::KeyCode::i;
        case 35: return Widgets::KeyCode::p;
        case 36: return Widgets::KeyCode::enter;
        case 37: return Widgets::KeyCode::l;
        case 38: return Widgets::KeyCode::j;
        case 40: return Widgets::KeyCode::k;
        case 45: return Widgets::KeyCode::n;
        case 46: return Widgets::KeyCode::m;
        case 48: return Widgets::KeyCode::tab;
        case 49: return Widgets::KeyCode::space;
        case 51: return Widgets::KeyCode::backspace;
        case 53: return Widgets::KeyCode::escape;
        case 56: return Widgets::KeyCode::left_shift;
        case 57: return Widgets::KeyCode::caps_lock;
        case 58: return Widgets::KeyCode::left_alt;
        case 59: return Widgets::KeyCode::left_ctrl;
        case 60: return Widgets::KeyCode::right_shift;
        case 61: return Widgets::KeyCode::right_alt;
        case 62: return Widgets::KeyCode::right_ctrl;
        case 117: return Widgets::KeyCode::delete_forward;
        case 115: return Widgets::KeyCode::home;
        case 116: return Widgets::KeyCode::page_up;
        case 119: return Widgets::KeyCode::end;
        case 121: return Widgets::KeyCode::page_down;
        case 122: return Widgets::KeyCode::f1;
        case 120: return Widgets::KeyCode::f2;
        case 99:  return Widgets::KeyCode::f3;
        case 118: return Widgets::KeyCode::f4;
        case 96:  return Widgets::KeyCode::f5;
        case 97:  return Widgets::KeyCode::f6;
        case 98:  return Widgets::KeyCode::f7;
        case 100: return Widgets::KeyCode::f8;
        case 101: return Widgets::KeyCode::f9;
        case 109: return Widgets::KeyCode::f10;
        case 103: return Widgets::KeyCode::f11;
        case 111: return Widgets::KeyCode::f12;
        case 123: return Widgets::KeyCode::left;
        case 124: return Widgets::KeyCode::right;
        case 125: return Widgets::KeyCode::down;
        case 126: return Widgets::KeyCode::up;
        default:  return Widgets::KeyCode::unknown;
    }
}

static uint32_t macosModifiersToKeyModifiers(NSEventModifierFlags flags)
{
    uint32_t mods = Widgets::KeyModifiers::none;
    if (flags & NSEventModifierFlagShift)   mods |= Widgets::KeyModifiers::shift;
    if (flags & NSEventModifierFlagControl) mods |= Widgets::KeyModifiers::ctrl;
    if (flags & NSEventModifierFlagOption)  mods |= Widgets::KeyModifiers::alt;
    if (flags & NSEventModifierFlagCommand) mods |= Widgets::KeyModifiers::meta;
    return mods;
}

// Falls back to NSScreen.mainScreen (never nil while any display is
// attached) when `screen` is nil — e.g. before the window has been placed
// on a screen yet — and to a hardcoded 60 pre-macOS 12, where
// maximumFramesPerSecond doesn't exist.
float campelloScreenRefreshHz(NSScreen* screen)
{
    NSScreen* effective = screen ?: NSScreen.mainScreen;
    if (@available(macOS 12.0, *))
        return effective ? static_cast<float>(effective.maximumFramesPerSecond) : 60.0f;
    return 60.0f;
}

static float macosScreenRefreshHz(NSScreen* screen)
{
    NSScreen* effective = screen ?: NSScreen.mainScreen;
    if (@available(macOS 12.0, *))
        return effective ? static_cast<float>(effective.maximumFramesPerSecond) : 60.0f;
    return 60.0f;
}

- (void)keyDown:(NSEvent*)event
{
    // Global debug shortcut: F12 dumps the widget and render trees
    if (event.keyCode == 111) // F12
    {
        Widgets::WidgetInspector::instance().dumpWidgetTree();
        Widgets::WidgetInspector::instance().dumpRenderObjectTree();
        return;
    }

    // For IME (Input Method Editor) support, we route text input through
    // the NSTextInputClient protocol by calling interpretKeyEvents:.
    // This allows proper handling of dead keys, accented characters, and CJK input.
    //
    // A Command-held keystroke is never text composition input — it's
    // always an app/system command by macOS convention — so it must reach
    // FocusManager::handleKeyEvent() (below) even while a text field has
    // IME's input target, or app-wide Cmd+<key> shortcuts (see
    // FocusManager::setGlobalKeyHandler()) would silently stop firing
    // the moment any TextField gains focus.
    const BOOL hasCommandModifier = (event.modifierFlags & NSEventModifierFlagCommand) != 0;

    if (_textInputManager && _textInputManager->hasInputTarget() && !hasCommandModifier)
    {
        // Check if this is a special key that should NOT go through IME
        // Arrow keys, Escape, Enter, Tab, Function keys, etc. should be handled directly
        Widgets::KeyCode keyCode = macosKeyCodeToKeyCode(event.keyCode);
        
        BOOL isNavigationKey = (keyCode == Widgets::KeyCode::left ||
                                keyCode == Widgets::KeyCode::right ||
                                keyCode == Widgets::KeyCode::up ||
                                keyCode == Widgets::KeyCode::down ||
                                keyCode == Widgets::KeyCode::home ||
                                keyCode == Widgets::KeyCode::end ||
                                keyCode == Widgets::KeyCode::page_up ||
                                keyCode == Widgets::KeyCode::page_down);
        
        BOOL isSpecialKey = (keyCode == Widgets::KeyCode::escape ||
                             keyCode == Widgets::KeyCode::tab ||
                             keyCode == Widgets::KeyCode::enter ||
                             keyCode == Widgets::KeyCode::backspace ||
                             keyCode == Widgets::KeyCode::delete_forward ||
                             keyCode == Widgets::KeyCode::f1 ||
                             keyCode == Widgets::KeyCode::f2 ||
                             keyCode == Widgets::KeyCode::f3 ||
                             keyCode == Widgets::KeyCode::f4 ||
                             keyCode == Widgets::KeyCode::f5 ||
                             keyCode == Widgets::KeyCode::f6 ||
                             keyCode == Widgets::KeyCode::f7 ||
                             keyCode == Widgets::KeyCode::f8 ||
                             keyCode == Widgets::KeyCode::f9 ||
                             keyCode == Widgets::KeyCode::f10 ||
                             keyCode == Widgets::KeyCode::f11 ||
                             keyCode == Widgets::KeyCode::f12);
        
        // If it's a navigation or special key, handle directly
        if (isNavigationKey || isSpecialKey)
        {
            if (_focusManager)
            {
                Widgets::KeyEvent ke;
                ke.kind      = event.isARepeat ? Widgets::KeyEventKind::repeat
                                               : Widgets::KeyEventKind::down;
                ke.key_code  = keyCode;
                ke.modifiers = macosModifiersToKeyModifiers(event.modifierFlags);
                ke.character = 0;
                _focusManager->handleKeyEvent(ke);
            }
            return;
        }
        
        // Route text input through NSTextInputClient protocol
        // This will call setMarkedText:, insertText:, unmarkText, etc.
        [self interpretKeyEvents:@[event]];
        return;
    }
    
    // No text input target, use regular key handling
    if (_focusManager)
    {
        Widgets::KeyEvent ke;
        ke.kind      = event.isARepeat ? Widgets::KeyEventKind::repeat
                                       : Widgets::KeyEventKind::down;
        ke.key_code  = macosKeyCodeToKeyCode(event.keyCode);
        ke.modifiers = macosModifiersToKeyModifiers(event.modifierFlags);
        NSString* chars = event.characters;
        ke.character = (chars.length > 0) ? (uint32_t)[chars characterAtIndex:0] : 0u;
        _focusManager->handleKeyEvent(ke);
    }
}

- (void)keyUp:(NSEvent*)event
{
    if (!_focusManager) return;
    Widgets::KeyEvent ke;
    ke.kind      = Widgets::KeyEventKind::up;
    ke.key_code  = macosKeyCodeToKeyCode(event.keyCode);
    ke.modifiers = macosModifiersToKeyModifiers(event.modifierFlags);
    ke.character = 0;
    _focusManager->handleKeyEvent(ke);
}

// A *bare* modifier press/release (Cmd alone, no other key) never reaches
// keyDown:/keyUp: at all -- AppKit only reports it here. Updates
// HardwareKeyboard directly rather than synthesizing a KeyEvent: there's no
// well-defined KeyCode/down-vs-up pairing worth inventing for a bare
// modifier transition, and nothing besides HardwareKeyboard needs to
// observe it. See HardwareKeyboard::updateModifiers()'s doc comment for why
// this handler exists at all -- without it, "hold Cmd, then click" (e.g.
// Cmd+Click in an editor) would see stale modifier state.
- (void)flagsChanged:(NSEvent*)event
{
    Widgets::HardwareKeyboard::current().updateModifiers(
        macosModifiersToKeyModifiers(event.modifierFlags));
}

- (void)scrollWheel:(NSEvent*)event
{
    if (!_dispatcher) return;
    const Widgets::Offset pos = [self pointerOffsetForEvent:event];
    // Scroll deltas are in logical pixels (points), matching pointer coordinates.
    // Note: On macOS, scrollingDeltaY is positive when scrolling down (with Natural
    // Scrolling enabled). We negate the values to match the framework's expectation
    // that positive delta = scroll up (consistent with Windows and the internal
    // applyScrollDelta logic which adds the delta to the scroll offset).
    Widgets::PointerEvent e;
    e.kind           = Widgets::PointerEventKind::scroll;
    e.pointer_id     = 0;
    e.position       = pos;
    e.pressure       = 0.0f;
    e.device_kind    = Widgets::PointerDeviceKind::mouse;
    e.scroll_delta_x = -(float)event.scrollingDeltaX;
    e.scroll_delta_y = -(float)event.scrollingDeltaY;
    // Trackpad / Magic Mouse gestures carry phases; a classic wheel has
    // NSEventPhaseNone for both. See Widgets::ScrollPhase.
    if (event.momentumPhase != NSEventPhaseNone)
        e.scroll_phase = Widgets::ScrollPhase::momentum;
    else if (event.phase & (NSEventPhaseMayBegin | NSEventPhaseBegan))
        e.scroll_phase = Widgets::ScrollPhase::began;
    else if (event.phase & NSEventPhaseChanged)
        e.scroll_phase = Widgets::ScrollPhase::update;
    else if (event.phase & (NSEventPhaseEnded | NSEventPhaseCancelled))
        e.scroll_phase = Widgets::ScrollPhase::ended;
    _dispatcher->handlePointerEvent(e);
}

// A trackpad's pinch and rotate, as PointerEventKind::pinch signals.
// AppKit sends them as two streams (magnifyWithEvent:, rotateWithEvent:),
// each with its own phases, often overlapping: they go out as one gesture,
// began when the first begins and ended when both have ended.
- (void)sendPinchFor:(NSEvent*)event scale:(float)scale rotation:(float)rotation magnify:(BOOL)magnify
{
    if (!_dispatcher) return;
    const BOOL wasActive = _magnifying || _rotating;
    BOOL& mine = magnify ? _magnifying : _rotating;
    Widgets::ScrollPhase phase = Widgets::ScrollPhase::update;
    if (event.phase & (NSEventPhaseMayBegin | NSEventPhaseBegan))
    {
        mine  = YES;
        phase = wasActive ? Widgets::ScrollPhase::update : Widgets::ScrollPhase::began;
    }
    else if (event.phase & (NSEventPhaseEnded | NSEventPhaseCancelled))
    {
        mine = NO;
        if (_magnifying || _rotating) return;   // the other stream goes on
        phase = Widgets::ScrollPhase::ended;
    }
    else if (event.phase == NSEventPhaseNone)
        phase = Widgets::ScrollPhase::none;     // not from a trackpad gesture
    Widgets::PointerEvent e;
    e.kind           = Widgets::PointerEventKind::pinch;
    e.pointer_id     = 0;
    e.position       = [self pointerOffsetForEvent:event];
    e.pressure       = 0.0f;
    e.device_kind    = Widgets::PointerDeviceKind::trackpad;
    e.scroll_phase   = phase;
    e.pinch_scale    = scale;
    e.pinch_rotation = rotation;
    _dispatcher->handlePointerEvent(e);
}

- (void)magnifyWithEvent:(NSEvent*)event
{
    // magnification: this event's change, added to 1 (0.1 = 10% bigger).
    [self sendPinchFor:event scale:std::max(0.01f, 1.0f + (float)event.magnification) rotation:0.0f magnify:YES];
}

- (void)rotateWithEvent:(NSEvent*)event
{
    // rotation: degrees, counterclockwise; ours are radians, clockwise (y down).
    [self sendPinchFor:event scale:1.0f rotation:-(float)event.rotation * (float)M_PI / 180.0f magnify:NO];
}

// ============================================================================
// NSTextInputClient Protocol Implementation (for IME support)
// ============================================================================

/**
 * Returns YES if the receiver has marked text (is in the middle of a composition).
 * The marked text is the text currently being composed by the IME.
 */
- (BOOL)hasMarkedText
{
    if (!_textInputManager) return NO;
    return _textInputManager->isComposing();
}

/**
 * Returns the range of the marked text (composition in progress).
 * Returns {NSNotFound, 0} if there is no marked text.
 */
- (NSRange)markedRange
{
    if (!_textInputManager) return NSMakeRange(NSNotFound, 0);
    
    auto* controller = _textInputManager->activeController();
    if (!controller || !controller->isComposing())
    {
        return NSMakeRange(NSNotFound, 0);
    }
    
    int start = controller->composingStart();
    int end = controller->composingEnd();
    return NSMakeRange(static_cast<NSUInteger>(start), static_cast<NSUInteger>(end - start));
}

/**
 * Returns the range of the selected text.
 */
- (NSRange)selectedRange
{
    if (!_textInputManager) return NSMakeRange(NSNotFound, 0);
    
    auto* controller = _textInputManager->activeController();
    if (!controller) return NSMakeRange(NSNotFound, 0);
    
    int start = controller->selectionStart();
    int end = controller->selectionEnd();
    return NSMakeRange(static_cast<NSUInteger>(start), static_cast<NSUInteger>(end - start));
}

/**
 * Replaces a specified range in the receiver's text storage with the given string
 * and sets the selection.
 * 
 * This is called by the IME to update the composition text as the user types
 * dead keys or uses CJK input methods.
 */
- (void)setMarkedText:(id)string
        selectedRange:(NSRange)selectedRange
       replacementRange:(NSRange)replacementRange
{
    if (!_textInputManager) return;
    
    // Extract the string
    NSString* markedText;
    if ([string isKindOfClass:[NSAttributedString class]])
    {
        markedText = [(NSAttributedString*)string string];
    }
    else
    {
        markedText = (NSString*)string;
    }
    
    // Check if this is a standalone dead key character
    // Dead keys are accent characters that should not be inserted standalone
    if (markedText.length == 1)
    {
        unichar c = [markedText characterAtIndex:0];
        BOOL isDeadKey = (c == 0x00B4 || // ´ (acute accent)
                          c == 0x0060 || // ` (grave accent)
                          c == 0x005E || // ^ (circumflex)
                          c == 0x007E || // ~ (tilde)
                          c == 0x00A8 || // ¨ (diaeresis/umlaut)
                          c == 0x02C6 || // ˆ (modifier letter circumflex)
                          c == 0x02DC || // ˜ (small tilde)
                          c == 0x02D9 || // ˙ (dot above)
                          c == 0x00B8 || // ¸ (cedilla)
                          c == 0x02CA || // ˊ (modifier letter acute accent)
                          c == 0x02CB);  // ˋ (modifier letter grave accent)
        
        if (isDeadKey)
        {
            return;
        }
    }
    
    // Convert to UTF-8 and update composing text
    std::string utf8Text = [markedText UTF8String];
    _textInputManager->updateComposingText(utf8Text);
}

/**
 * Unmarks the marked text.
 * 
 * Called by the IME when the composition is committed (e.g., user presses
 * Return or Space to confirm the composed character).
 */
- (void)unmarkText
{
    if (!_textInputManager) return;
    _textInputManager->commitComposing();
}

/**
 * Returns an array of attribute names recognized by the receiver.
 * We don't support any special attributes for marked text.
 */
- (NSArray*)validAttributesForMarkedText
{
    return @[];
}

/**
 * Returns the first logical boundary rectangle for characters in the given range.
 * 
 * This is used by the IME to position the candidate window (where the user
 * selects from composition options).
 */
- (NSRect)firstRectForCharacterRange:(NSRange)range
                          actualRange:(NSRangePointer)actualRange
{
    if (!_textInputManager) return NSZeroRect;
    
    // Get the rect from the text input manager
    auto rect = _textInputManager->getCharacterRect(static_cast<int>(range.location));
    
    // Convert from view coordinates to window coordinates
    NSRect result = NSMakeRect(rect[0], rect[1], rect[2], rect[3]);
    
    // Adjust for view position
    result = [self convertRect:result toView:nil];
    
    if (actualRange)
    {
        *actualRange = range;
    }
    
    return result;
}

/**
 * Returns an attributed string derived from the given range in the receiver's
 * text storage.
 * 
 * Optional method - we return nil as we don't store attributed text.
 */
- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range
                                                actualRange:(NSRangePointer)actualRange
{
    // We don't support attributed text, return nil
    if (actualRange)
    {
        *actualRange = NSMakeRange(NSNotFound, 0);
    }
    return nil;
}

/**
 * Returns the index of the character whose bounding rectangle includes the given point.
 * 
 * Optional method for precise cursor positioning.
 */
- (NSUInteger)characterIndexForPoint:(NSPoint)point
{
    if (!_textInputManager) return NSNotFound;
    
    // Convert from view coordinates to the coordinate space used by getPositionForPoint
    NSPoint local = [self convertPoint:point fromView:nil];
    int idx = _textInputManager->getPositionForPoint(static_cast<float>(local.x),
                                                      static_cast<float>(local.y));
    return static_cast<NSUInteger>(idx);
}

/**
 * Returns the fraction of the distance from the left side of the character to
 * the right side that a given point lies.
 * 
 * Optional method for precise cursor positioning within characters.
 */
- (CGFloat)fractionOfDistanceThroughGlyphForPoint:(NSPoint)point
{
    return 0.5; // Default: point is in the middle of the character
}

/**
 * Returns the window level of the receiver.
 * 
 * Optional method - we return the normal window level.
 */
- (NSInteger)windowLevel
{
    return NSNormalWindowLevel;
}

/**
 * Invokes the action specified by the given selector.
 * 
 * This is called for special key combinations that the IME doesn't handle.
 */
- (void)doCommandBySelector:(SEL)selector
{
    // Pass through to the responder chain
    [super doCommandBySelector:selector];
}

/**
 * Inserts the given string into the receiver, replacing the specified content.
 * 
 * This is called for direct text insertion (e.g., when the user confirms
 * composition with the Return key, or pastes text).
 */
- (void)insertText:(id)string replacementRange:(NSRange)replacementRange
{
    if (!_textInputManager) return;
    
    // Extract the string from either NSString or NSAttributedString
    NSString* text;
    if ([string isKindOfClass:[NSAttributedString class]])
    {
        text = [(NSAttributedString*)string string];
    }
    else
    {
        text = (NSString*)string;
    }
    
    // Check if this is a standalone dead key character that shouldn't be inserted
    // When a dead key is pressed, macOS may call insertText with just the accent,
    // then immediately start composition. We should skip the standalone accent.
    if (text.length == 1 && !_textInputManager->isComposing())
    {
        unichar c = [text characterAtIndex:0];
        // Check for common accent characters that are typically dead keys
        if (c == 0x00B4 || // ´ (acute accent)
            c == 0x0060 || // ` (grave accent)
            c == 0x005E || // ^ (circumflex)
            c == 0x007E || // ~ (tilde)
            c == 0x00A8 || // ¨ (diaeresis/umlaut)
            c == 0x02C6 || // ˆ (modifier letter circumflex)
            c == 0x02DC || // ˜ (small tilde)
            c == 0x02D9 || // ˙ (dot above)
            c == 0x00B8 || // ¸ (cedilla)
            c == 0x02CA || // ˊ (modifier letter acute accent)
            c == 0x02CB)   // ˋ (modifier letter grave accent)
        {
            return;
        }
    }
    
    // Convert to UTF-8 and insert
    std::string utf8Text = [text UTF8String];
    
    // If we were composing, commit first
    if (_textInputManager->isComposing())
    {
        _textInputManager->commitComposing();
    }
    
    _textInputManager->insertText(utf8Text);
}

@end

// ---------------------------------------------------------------------------
// MTKView delegate — per-frame rendering
// ---------------------------------------------------------------------------

@implementation CampelloMTKDelegate {
    std::shared_ptr<GPU::Device>           _device;
    std::shared_ptr<Widgets::Renderer>     _renderer;
    std::shared_ptr<GPU::Surface>          _surface;  // per-window present path (may be null)
    Widgets::View*                         _widgetsView;  // for paced frames (may be null)
    // Declared last so its destructor (stop()+join) runs before _device/
    // _renderer would otherwise be released by ARC's reverse-declaration-
    // order ivar teardown — but -dealloc below resets it explicitly first
    // anyway, so this ordering is belt-and-suspenders, not load-bearing.
    std::unique_ptr<Widgets::RasterThread> _rasterThread;
}

- (instancetype)initWithDevice:(std::shared_ptr<GPU::Device>)device
                      renderer:(std::shared_ptr<Widgets::Renderer>)renderer
{
    if (!(self = [super init])) return nil;
    _device   = device;
    _renderer = renderer;

    _rasterThread = std::make_unique<Widgets::RasterThread>(
        [renderer = _renderer](const Widgets::FramePackage& pkg) {
            // Exact display times (Metal's presentedTime through the
            // surface): tag the present with the frame id, then report the
            // frames that have reached the display, for latency measurement
            // and to a paced window's meter.
            const bool timed = pkg.surface && pkg.surface->supportsPresentTiming();
            if (timed && pkg.frame_id != 0)
                pkg.surface->setNextPresentId(static_cast<uint32_t>(pkg.frame_id));
            renderer->rasterFrame(pkg);
            if (timed)
                for (const auto& t : pkg.surface->getPastPresentTimings())
                {
                    if (t.actualPresentTimeNs != 0)
                        Widgets::FrameTimings::reportPresented(t.presentId, t.actualPresentTimeNs,
                                                               Widgets::FramePresentKind::displayed);
                    if (pkg.pacing) pkg.pacing->onPresented(t.presentId, t.actualPresentTimeNs, t.gpuDoneNs);
                }
        });
    _rasterThread->start();

    return self;
}

- (instancetype)initWithDevice:(std::shared_ptr<GPU::Device>)device
                      renderer:(std::shared_ptr<Widgets::Renderer>)renderer
                       surface:(std::shared_ptr<GPU::Surface>)surface
{
    if (!(self = [self initWithDevice:device renderer:renderer])) return nil;
    _surface = std::move(surface);
    return self;
}

- (void)stopRasterThread
{
    _rasterThread.reset();
}

- (void)setWidgetsView:(Widgets::View*)view
{
    _widgetsView = view;
}

- (void)dealloc
{
    // Must run before _renderer/_device are released: stop() blocks until
    // any in-flight raster work finishes and joins the worker thread, so
    // no raster call can ever observe a half-destroyed Renderer/Device.
    [self stopRasterThread];
#if !__has_feature(objc_arc)
    [super dealloc];
#endif
}

- (void)drawInMTKView:(MTKView *)view
{
    if (!_renderer) return;

    if (_surface) {
        // Per-window path (Phase 17): build here on the UI thread; the raster
        // thread acquires this window's image from its Surface and presents
        // it with its own command buffer (FramePackage::surface).
        const CGSize drawableSize = view.drawableSize;
        if (drawableSize.width < 1.0 || drawableSize.height < 1.0) return;
        _renderer->setDevicePixelRatio(static_cast<float>(view.window.backingScaleFactor));
        auto package = _renderer->buildFrame((float)drawableSize.width, (float)drawableSize.height);
        if (!package) return;
        package->surface = _surface;
        if (_widgetsView && _widgetsView->frameTarget().present_ns)
        {
            // Held for its refresh: presented at present_ns, the link's
            // next refresh plus the refreshes frames take to get there.
            package->present_at_ns  = _widgetsView->frameTarget().present_ns;
            package->present_target = _widgetsView->frameTarget();
            package->pacing         = _widgetsView->pacingMeter();
        }
        if (_rasterThread) _rasterThread->submit(std::move(*package));
        else               _renderer->rasterFrame(*package);
        return;
    }

    id<CAMetalDrawable> drawable = view.currentDrawable;
    if (!drawable) return;

    CGFloat scale = view.window.backingScaleFactor;
    CGSize drawableSize = view.drawableSize;

    // Use drawableSize (physical pixels) for both renderer and backend.
    // The Renderer internally divides by DPR to get logical constraints,
    // but the draw commands and viewport must be in the same coordinate system.
    float w = (float)drawableSize.width;
    float h = (float)drawableSize.height;

    // Still UI-thread state: marks the root dirty on change, read back by
    // the next buildFrame()/layoutPass() call on this same thread.
    _renderer->setDevicePixelRatio(static_cast<float>(scale));

    // Note: PointerDispatcher/TickerScheduler are ticked inside
    // Renderer::buildFrame() itself — don't duplicate that here.
    auto colorView = GPU::TextureView::fromNative((__bridge void *)drawable.texture);
    if (!colorView) return;

    auto package = _renderer->buildFrame(w, h);
    if (!package) {
        // buildFrame skipped (widget tree not dirty) — clear the scheduled
        // present so the pointer doesn't dangle into the next frame.
        _device->scheduleNextPresent(nullptr);
        return;
    }

    package->target = colorView;

    // The drawable must stay alive until the raster thread has scheduled
    // its presentation and submitted the command buffer — which may run
    // well past this call's autorelease pool. CFBridgingRetain()/
    // CFBridgingRelease() (the *functions*, not the __bridge_retained cast
    // qualifier) correctly retain/release under both ARC and MRC, so this
    // keeps working unchanged regardless of this file's ARC setting.
    // Tying the retain to the package's shared_ptr<void> ties the
    // drawable's lifetime to the FramePackage itself, not to this stack
    // frame, and releases it automatically (even on an early return inside
    // rasterFrame()) when the package is destroyed.
    package->retained_drawable = std::shared_ptr<void>(
        (void*)CFBridgingRetain(drawable),
        [](void* p) { if (p) CFBridgingRelease(p); });

    if (_rasterThread) {
        _rasterThread->submit(std::move(*package));
    } else {
        _renderer->rasterFrame(*package);
    }
}

- (void)mtkView:(MTKView *)view drawableSizeWillChange:(CGSize)size
{
    // No-op: under the depth-1 UI/raster handoff, at most one stale-sized
    // FramePackage can ever be in flight, and the next drawInMTKView: call
    // simply reads the new drawableSize — there's no separate "current
    // size" state here to invalidate.
    (void)view;
    (void)size;
}

@end

// ---------------------------------------------------------------------------
// Application delegate — creates the window and sets up the GPU
// ---------------------------------------------------------------------------

@interface CampelloAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end

@implementation CampelloAppDelegate {
    NSWindow*                             _window;
    CampelloMTKView*                      _metalView;
    GPU::PixelFormat                      _pixelFormat;   // the window's surface: bgra8unorm, or wide colour's rgba16float
    CampelloMTKDelegate*                  _mtkDelegate;

    // Declared first so it is destroyed last (C++ ivars are destroyed in
    // reverse declaration order): the element/render trees below may still
    // reference it while they're torn down.
    std::unique_ptr<Widgets::View>             _view;
    std::shared_ptr<GPU::Device>               _device;
    std::shared_ptr<GPU::Surface>              _surface;
    std::shared_ptr<Widgets::Renderer>         _renderer;
    std::shared_ptr<Widgets::Element>          _rootElement;
    std::shared_ptr<Widgets::PointerDispatcher>  _dispatcher;
    std::shared_ptr<Widgets::FocusManager>       _focusManager;
    std::shared_ptr<Widgets::TextInputManager>   _textInputManager;
    std::unique_ptr<Widgets::TickerScheduler>    _tickerScheduler;
}

- (void)dealloc
{
    // Clean up KVO observer
    if (@available(macOS 12.1, *)) {
        @try {
            [_window.contentView removeObserver:self forKeyPath:@"safeAreaInsets"];
        } @catch (NSException *exception) {
            // Observer may not have been added
        }
    }
    // Null out globals so late FrameScheduler callbacks don't message a
    // deallocated view or use a destroyed renderer.
    gMetalView = nullptr;
    gRenderer.reset();
    // The renderer ivar is destroyed after this body; detach it first so the
    // View never holds a dangling Renderer*.
    if (_view) _view->setRenderer(nullptr);
    Widgets::PlatformWindowing::setInstance(nullptr);
#if !__has_feature(objc_arc)
    [super dealloc];
#endif
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
    (void)notification;

    // Initialize the platform menu delegate
    campello_widgets_initialize_macos_menu_delegate();
    macosWatchPen();

    // -----------------------------------------------------------------------
    // Create window
    // -----------------------------------------------------------------------
    NSRect frame = NSMakeRect(0, 0, (CGFloat)gWidth, (CGFloat)gHeight);
    NSWindowStyleMask style =
        NSWindowStyleMaskTitled         |
        NSWindowStyleMaskClosable       |
        NSWindowStyleMaskMiniaturizable |
        NSWindowStyleMaskResizable;

    _window = [[CampelloWindow alloc] initWithContentRect:frame
                                          styleMask:style
                                            backing:NSBackingStoreBuffered
                                              defer:NO];
    _window.title = [NSString stringWithUTF8String:gTitle.c_str()];

    // -----------------------------------------------------------------------
    // Create Metal view
    // -----------------------------------------------------------------------
    id<MTLDevice> mtlDevice = MTLCreateSystemDefaultDevice();
    if (!mtlDevice) {
        NSLog(@"campello_widgets: Metal is not available on this device");
        return;
    }

    _metalView = [[CampelloMTKView alloc] initWithFrame:frame device:mtlDevice];
    gMetalView = _metalView;  // Store globally for requestRefresh()
    // bgra8unorm, or wide colour's rgba16float (DisplayOptions::wide_color).
    _pixelFormat = campello_widgets_macos_apply_wide_color(_metalView);
    Widgets::DisplayOptions::wide_color_active = _pixelFormat == GPU::PixelFormat::rgba16float;
    _metalView.depthStencilPixelFormat  = MTLPixelFormatInvalid;
    _metalView.clearColor               = MTLClearColorMake(1.0, 1.0, 1.0, 1.0);
    _metalView.preferredFramesPerSecond = static_cast<NSInteger>(macosScreenRefreshHz(nil));
    _metalView.autoresizingMask         = NSViewWidthSizable | NSViewHeightSizable;

    // On-demand rendering: stop the continuous display link.  Frames are now
    // produced only when setNeedsDisplay:YES is called — matching Flutter's
    // idle behaviour where the GPU is completely quiet when nothing changes.
    _metalView.paused               = YES;
    _metalView.enableSetNeedsDisplay = YES;

    // This window's View (Phase 17): owns its pointer dispatcher, focus and
    // text input managers, and its frame-request hook. makePrimary() also
    // installs them as the process-wide fallbacks, so code without a window
    // context behaves exactly as before.
    _view = std::make_unique<Widgets::View>();
    _view->makePrimary();

    // Register the frame-request hook before mounting the widget tree so
    // that markNeedsPaint() calls triggered during mount already reach the view.
    _view->setFrameRequestCallback([] {
        if (gMetalView) [gMetalView setNeedsDisplay:YES];
    });

    _window.contentView = _metalView;
    _window.delegate = self;  // For window resize notifications

    // -----------------------------------------------------------------------
    // Use externally-provided device or create one
    // -----------------------------------------------------------------------
    if (gExternalDevice) {
        _device = gExternalDevice;
        NSLog(@"campello_widgets: using externally-provided device=%s",
              _device->getName().c_str());
    } else {
        _device = GPU::Device::createDefaultDevice(nullptr);
        if (!_device) {
            NSLog(@"campello_widgets: failed to create campello_gpu device");
            return;
        }
        NSLog(@"campello_widgets: device=%s  engine=%s",
              _device->getName().c_str(),
              GPU::Device::getEngineVersion().c_str());
    }

    // -----------------------------------------------------------------------
    // Create PointerDispatcher and FocusManager early so render objects can
    // register during widget tree mount.
    // -----------------------------------------------------------------------
    _dispatcher = _view->sharedPointerDispatcher();
    [_metalView setDispatcher:_dispatcher.get()];

    _focusManager = _view->sharedFocusManager();
    [_metalView setFocusManager:_focusManager.get()];

    _textInputManager = _view->sharedTextInputManager();
    [_metalView setTextInputManager:_textInputManager.get()];

    // Per-window event routing (Phase 17): insets from this window's
    // renderer, and every AppKit event scoped to this window's View.
    [_metalView setWidgetsView:_view.get()];
    ((CampelloWindow*)_window).widgetsView = _view.get();

    // Secondary windows (WindowController / Window widget). Installed before
    // the tree mounts, since a State's initState() may open one.
    gWindowing = makeMacPlatformWindowing(_device);
    Widgets::PlatformWindowing::setInstance(gWindowing.get());

    _tickerScheduler = std::make_unique<Widgets::TickerScheduler>();
    Widgets::TickerScheduler::setActive(_tickerScheduler.get());

    // -----------------------------------------------------------------------
    // Wrap root widget with MediaQuery and mount the element tree
    // -----------------------------------------------------------------------
    Widgets::MediaQueryData mediaData;
    mediaData.device_pixel_ratio = static_cast<float>(_window.backingScaleFactor);
    mediaData.platform_brightness = getSystemBrightness();
    mediaData.logical_size = Widgets::Size{
        static_cast<float>(_metalView.bounds.size.width),
        static_cast<float>(_metalView.bounds.size.height) };
    if (@available(macOS 12.1, *)) {
        NSEdgeInsets safeInsets = _window.contentView.safeAreaInsets;
        mediaData.padding.left   = static_cast<float>(safeInsets.left);
        mediaData.padding.top    = static_cast<float>(safeInsets.top);
        mediaData.padding.right  = static_cast<float>(safeInsets.right);
        mediaData.padding.bottom = static_cast<float>(safeInsets.bottom);
    }
    gMediaData = mediaData;
    
    // Wrap the root widget with MediaQuery
    auto wrappedRoot = Widgets::mw<Widgets::MediaQuery>(
        mediaData, gRootWidget);
    
    Widgets::ThreadChecker::instance().bindToCurrentThread();

    _rootElement = wrappedRoot->createElement();
    {
        // Elements and render objects created during the initial mount
        // belong to this window.
        Widgets::View::Scope view_scope(_view.get());
        _rootElement->mount(nullptr);
    }

    Widgets::WidgetInspector::instance().setRootElement(_rootElement);

    auto* roe = _rootElement->findDescendantRenderObjectElement();
    if (!roe) {
        NSLog(@"campello_widgets: widget tree produced no RenderObjectElement");
        return;
    }

    auto renderBox = std::dynamic_pointer_cast<Widgets::RenderBox>(
        roe->sharedRenderObject());
    if (!renderBox) {
        NSLog(@"campello_widgets: root render object is not a RenderBox");
        return;
    }

    // Now that the root RenderBox is known, wire it into the dispatcher.
    _dispatcher->setRoot(renderBox);

    // -----------------------------------------------------------------------
    // Create MetalDrawBackend + Renderer
    // -----------------------------------------------------------------------
    const Widgets::Color bgColor = Widgets::Color::white();
    const GPU::PixelFormat pixelFmt = _pixelFormat;

    auto backendOwned = std::make_unique<Widgets::MetalDrawBackend>(
        _device, bgColor, pixelFmt);

    _renderer = std::make_shared<Widgets::Renderer>(
        _device, renderBox, bgColor);
    _renderer->setDrawBackend(std::move(backendOwned));
    _view->setRenderer(_renderer.get());
    gRenderer = _renderer;  // Store globally for requestRefresh()

    // Seeds the performance overlay's budget line with this window's
    // actual starting screen — windowDidChangeScreen: below keeps it
    // correct if the window is later dragged to a different display.
    _renderer->setDisplayRefreshHz(macosScreenRefreshHz(_window.screen));

    // -----------------------------------------------------------------------
    // Wire up appearance change detection
    // -----------------------------------------------------------------------
    [_metalView setAppearanceChangedCallback:^() {
        [self updateMediaQueryBrightness];
    }];

    // -----------------------------------------------------------------------
    // Wire up the MTKView delegate
    // -----------------------------------------------------------------------
    // Present through this window's own campello_gpu Surface (over the
    // MTKView's CAMetalLayer) rather than the device-wide present slot: with
    // secondary windows on their own raster threads, the slot would let one
    // window's submit present another window's drawable.
    _surface = _device->createSurface((__bridge void*)_metalView.layer);
    if (_surface) {
        _mtkDelegate = [[CampelloMTKDelegate alloc] initWithDevice:_device renderer:_renderer surface:_surface];
    } else {
        _mtkDelegate = [[CampelloMTKDelegate alloc] initWithDevice:_device renderer:_renderer];
    }
    _metalView.delegate = _mtkDelegate;

    // -----------------------------------------------------------------------
    // Set up safe area handling
    // -----------------------------------------------------------------------
    [self updateSafeAreaInsets];
    
    // Observe safe area changes on macOS 12.1+
    if (@available(macOS 12.1, *)) {
        [_window.contentView addObserver:self
                              forKeyPath:@"safeAreaInsets"
                                 options:NSKeyValueObservingOptionNew
                                 context:nullptr];
    }

    // -----------------------------------------------------------------------
    // Show window
    // -----------------------------------------------------------------------
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [_window setAcceptsMouseMovedEvents:YES];
    [NSApp activateIgnoringOtherApps:YES];

    // Register the macOS cursor handler
    Widgets::registerCursorHandler([](Widgets::SystemMouseCursor c) {
        // Hidden: AppKit counts hide/unhide, so keep them balanced.
        static bool hidden = false;
        if (c == Widgets::SystemMouseCursor::none)
        {
            if (!hidden) [NSCursor hide];
            hidden = true;
            return;
        }
        if (hidden) [NSCursor unhide];
        hidden = false;
        NSCursor* cursor = nil;
        switch (c) {
            case Widgets::SystemMouseCursor::pointer:
                cursor = [NSCursor pointingHandCursor]; break;
            case Widgets::SystemMouseCursor::text:
                cursor = [NSCursor IBeamCursor]; break;
            case Widgets::SystemMouseCursor::forbidden:
                cursor = [NSCursor operationNotAllowedCursor]; break;
            case Widgets::SystemMouseCursor::resize_ns:
                cursor = [NSCursor resizeUpDownCursor]; break;
            case Widgets::SystemMouseCursor::resize_ew:
                cursor = [NSCursor resizeLeftRightCursor]; break;
            case Widgets::SystemMouseCursor::resize_nwse:
            case Widgets::SystemMouseCursor::resize_nesw:
                // AppKit's diagonal resize cursors came with macOS 15; before
                // it there's no public one: the crosshair, as precise.
#if defined(__MAC_15_0)
                if (@available(macOS 15.0, *)) {
                    cursor = [NSCursor frameResizeCursorFromPosition:c == Widgets::SystemMouseCursor::resize_nwse
                                                                         ? NSCursorFrameResizePositionTopLeft
                                                                         : NSCursorFrameResizePositionTopRight
                                                        inDirections:NSCursorFrameResizeDirectionsAll];
                    break;
                }
#endif
                cursor = [NSCursor crosshairCursor]; break;
            case Widgets::SystemMouseCursor::grab:
                cursor = [NSCursor openHandCursor]; break;
            case Widgets::SystemMouseCursor::grabbing:
                cursor = [NSCursor closedHandCursor]; break;
            case Widgets::SystemMouseCursor::crosshair:
                cursor = [NSCursor crosshairCursor]; break;
            case Widgets::SystemMouseCursor::move:
                // No public four-way cursor in AppKit: the open hand.
                cursor = [NSCursor openHandCursor]; break;
            default:
                cursor = [NSCursor arrowCursor]; break;
        }
        [cursor set];
    });
}



// The close button on the main window. When that quits the app, it is a
// quit: ask through terminate: (applicationShouldTerminate:, below), which
// closes every window if the app agrees; the window stays if it doesn't.
- (BOOL)windowShouldClose:(NSWindow*)sender
{
    if (sender != _window) return YES;
    if (Widgets::WindowController::mainWindowClosePolicy() !=
        Widgets::WindowController::MainWindowClose::quit_app) return YES;
    dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    return NO;
}

// Quit, ⌘Q, the Dock's Quit, the last window closing: the app may cancel
// (WindowController::setQuitRequestHandler(), say to save first). Not asked
// when the system logs out or shuts down: macOS asks apps itself then and
// a modal dialog would hold it up.
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender
{
    (void)sender;
    NSAppleEventDescriptor* event = [[NSAppleEventManager sharedAppleEventManager] currentAppleEvent];
    const bool system_quit = event && [event attributeDescriptorForKeyword:kAEQuitReason] != nil;
    if (system_quit) return NSTerminateNow;
    return Widgets::WindowController::confirmQuit() ? NSTerminateNow : NSTerminateCancel;
}

// The main window closed: by default the app quits, closing every window
// (WindowController::setMainWindowClosePolicy(): keep_running leaves the
// others open; then the app quits after the last one).
- (void)windowWillClose:(NSNotification*)notification
{
    if (notification.object != _window) return;
    if (Widgets::WindowController::mainWindowClosePolicy() ==
        Widgets::WindowController::MainWindowClose::quit_app)
    {
        dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    }
}

// Documents opened from Finder, the Dock or `open -a` (not argv): to the
// app's open-files handler, queued until it sets one.
- (void)application:(NSApplication *)application openURLs:(NSArray<NSURL *> *)urls
{
    (void)application;
    std::vector<std::string> paths;
    for (NSURL* url in urls) {
        if (url.isFileURL && url.path) paths.emplace_back(url.path.UTF8String);
    }
    Widgets::deliverOpenFiles(paths);
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender
{
    (void)sender;
    return YES;
}

- (void)applicationWillTerminate:(NSNotification *)notification
{
    (void)notification;
    // Defensive: NSApp terminate: can short-circuit straight to exit()
    // without guaranteeing -dealloc runs on the delegate chain. Stop the
    // raster thread explicitly here too, so it's never left running
    // against a Renderer/Device that's about to be torn down.
    [_mtkDelegate stopRasterThread];
}

// ---------------------------------------------------------------------------
// System brightness / dark-mode handling
// ---------------------------------------------------------------------------

- (void)updateMediaQueryBrightness
{
    Widgets::Brightness newBrightness = getSystemBrightness();
    if (gMediaData.platform_brightness == newBrightness) return;

    gMediaData.platform_brightness = newBrightness;
    [self rebuildRootMediaQuery];
}

- (void)updateWindowMetrics
{
    Widgets::MediaQueryData newData = gMediaData;
    newData.logical_size = Widgets::Size{
        static_cast<float>(_metalView.bounds.size.width),
        static_cast<float>(_metalView.bounds.size.height) };
    if (@available(macOS 12.1, *)) {
        NSEdgeInsets safeInsets = _window.contentView.safeAreaInsets;
        newData.padding.left   = static_cast<float>(safeInsets.left);
        newData.padding.top    = static_cast<float>(safeInsets.top);
        newData.padding.right  = static_cast<float>(safeInsets.right);
        newData.padding.bottom = static_cast<float>(safeInsets.bottom);
    }
    if (newData != gMediaData) {
        gMediaData = newData;
        [self rebuildRootMediaQuery];
    }
}

- (void)rebuildRootMediaQuery
{
    if (!_rootElement) return;

    auto newMediaQuery = Widgets::mw<Widgets::MediaQuery>(
        gMediaData, gRootWidget);

    _rootElement->update(newMediaQuery);
    Widgets::FrameScheduler::scheduleFrame();
}

// ---------------------------------------------------------------------------
// Safe area handling (for notched MacBook Pros and future displays)
// ---------------------------------------------------------------------------

- (void)updateSafeAreaInsets
{
    if (!_renderer) return;
    
    Widgets::EdgeInsets insets = Widgets::EdgeInsets::zero();
    
    // macOS 12.1+ supports safeAreaInsets on NSView
    if (@available(macOS 12.1, *)) {
        // Get the content view's safeAreaInsets
        // These are in logical points already; no need to multiply by scale
        NSEdgeInsets safeInsets = _window.contentView.safeAreaInsets;

        insets.left   = static_cast<float>(safeInsets.left);
        insets.top    = static_cast<float>(safeInsets.top);
        insets.right  = static_cast<float>(safeInsets.right);
        insets.bottom = static_cast<float>(safeInsets.bottom);
    }

    // An app that has made its title bar transparent (fullSizeContentView
    // + titlebarAppearsTransparent, e.g. to draw its own toolbar flush
    // with the traffic lights like Xcode) has explicitly opted into
    // owning that space itself. Continuing to report it here as inset
    // would defeat that: Renderer::layoutPass()/generateDrawList() apply
    // view_insets_ as an unconditional, renderer-level canvas shrink and
    // paint-origin offset *before* any widget (including a SafeArea with
    // top=false) gets a chance to opt out -- so once reported, it's a
    // permanently unreclaimable blank strip no widget tree can undo.
    if (_window.titlebarAppearsTransparent) {
        insets.top = 0.0f;
    }

    _renderer->setViewInsets(insets);
}

// NSWindowDelegate method for frame changes
- (void)windowDidResize:(NSNotification *)notification
{
    (void)notification;
    [self updateSafeAreaInsets];
    // Request a redraw so the widget tree lays out at the new size.
    // updateSafeAreaInsets may not mark the tree dirty if insets are unchanged.
    Widgets::FrameScheduler::scheduleFrame();
}

// NSWindowDelegate method fired when the window moves to a different
// display (e.g. dragged from a 60Hz monitor onto a 144Hz one) — AppKit
// already vsync-paces actual presentation to whichever screen the window
// is now on, with no action needed here; this just keeps the performance
// overlay's budget line (Renderer::setDisplayRefreshHz()) and MTKView's
// own pacing hint in sync with that same reality.
- (void)windowDidChangeScreen:(NSNotification *)notification
{
    (void)notification;
    const float hz = macosScreenRefreshHz(_window.screen);
    _metalView.preferredFramesPerSecond = static_cast<NSInteger>(hz);
    if (_renderer) _renderer->setDisplayRefreshHz(hz);
}

// KVO for safeAreaInsets changes (macOS 12.1+)
- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey,id> *)change
                       context:(void *)context
{
    (void)object;
    (void)change;
    (void)context;
    
    if ([keyPath isEqualToString:@"safeAreaInsets"]) {
        [self updateSafeAreaInsets];
    }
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

int runApp(WidgetRef   root_widget,
           const char* title,
           float       width,
           float       height)
{
    gRootWidget = std::move(root_widget);
    gTitle      = title ? title : "campello_widgets";
    gWidth      = width;
    gHeight     = height;

    @autoreleasepool {
        NSApplication *app      = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];

        CampelloAppDelegate *delegate = [[CampelloAppDelegate alloc] init];
        [app setDelegate:delegate];

        [app run];
    }
    return 0;
}

int runApp(std::shared_ptr<campello_gpu::Device> device,
           WidgetRef                             root_widget,
           const char*                           title,
           float                                 width,
           float                                 height)
{
    gExternalDevice = std::move(device);
    int result = runApp(std::move(root_widget), title, width, height);
    gExternalDevice.reset();
    return result;
}

void requestRefresh()
{
    // forceRefresh() calls markNeedsLayout() → markNeedsPaint() which calls
    // FrameScheduler::scheduleFrame() → [gMetalView setNeedsDisplay:YES].
    // No manual draw call needed in on-demand rendering mode.
    if (gRenderer) {
        gRenderer->forceRefresh();
    }
}

} // namespace systems::leal::campello_widgets
