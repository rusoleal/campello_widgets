#pragma once

#include <cstdint>
#include <campello_widgets/ui/offset.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief The phase of a pointer contact event.
     *
     *  down    — pointer touched / mouse button pressed
     *  move    — pointer moved while down, or hover move while up
     *  up      — pointer lifted / mouse button released
     *  cancel  — system cancelled the pointer sequence (e.g. app lost focus)
     *  scroll  — scroll-wheel or trackpad scroll; use scroll_delta_x/y
     */
    enum class PointerEventKind : uint8_t
    {
        down,
        move,
        up,
        cancel,
        scroll,
    };

    /**
     * @brief Gesture phase of a scroll event (PointerEventKind::scroll).
     *
     * Hosts that know when the fingers touch and leave a scroll surface
     * (macOS trackpad / Magic Mouse via NSEvent.phase/momentumPhase) report
     * it so scrollables can treat the gesture like a drag, as Flutter does
     * (its PointerPanZoomStart/Update/End): deltas follow the fingers,
     * finger-up starts the framework's own fling from the velocity measured
     * while the fingers moved, and the OS's own momentum events are ignored.
     * Applying the OS momentum *and* handing off to our own momentum made
     * flings slow down, speed up again, and slow down a second time.
     *
     *  none     — no phase information (classic mouse wheel, or a host that
     *             doesn't report phases); scrollables fall back to inferring
     *             the end of the gesture from a gap in events.
     *  began    — fingers touched the surface (stops a running fling).
     *  update   — fingers moving; apply the delta.
     *  ended    — fingers lifted (or the gesture was cancelled): start the fling.
     *  momentum — OS-generated inertia after `ended`; ignored.
     *  direct   — no phase information, but the platform already supplies
     *             any inertia in the delta stream itself (browsers: a DOM
     *             `wheel` event stream includes macOS trackpad / Magic
     *             Mouse momentum). Applied as is; scrollables add no
     *             momentum of their own — the gap-based handoff `none`
     *             uses would start a second fling on top of the
     *             platform's (speed nearly doubling partway through the
     *             glide). Same as Flutter web.
     */
    enum class ScrollPhase : uint8_t
    {
        none,
        began,
        update,
        ended,
        momentum,
        direct,
    };

    /**
     * @brief The kind of input device that produced a PointerEvent.
     *
     * Mirrors Flutter's `PointerDeviceKind`. Used to pick gesture slop
     * thresholds (see gesture_constants.hpp): touch contact is imprecise and
     * needs a larger slop, while mouse/trackpad-cursor input is precise and
     * uses a much smaller one.
     */
    enum class PointerDeviceKind : uint8_t
    {
        touch,
        mouse,
        stylus,
        invertedStylus,
        trackpad,
        unknown,
    };

    /**
     * @brief Which mouse button produced a PointerEvent.
     *
     * Meaningless for touch/stylus contacts (always `primary`). Mirrors
     * Flutter's kPrimaryButton/kSecondaryButton/kTertiaryButton, simplified
     * to an enum since this codebase only ever needs to know "which one",
     * not a bitmask of simultaneously-held buttons.
     */
    enum class PointerButton : uint8_t
    {
        primary,    ///< Left click / single-finger touch / stylus tip.
        secondary,  ///< Right click.
        tertiary,   ///< Middle click.
        unknown,
    };

    /**
     * @brief A single platform-agnostic pointer contact or scroll event.
     *
     * Produced by platform adapters (macOS, iOS, Android, …) and fed into
     * PointerDispatcher for routing through the widget tree.
     *
     * Coordinate system: origin at the top-left of the widget surface,
     * x increasing right, y increasing down, in logical pixels.
     *
     * For scroll events: `position` is the cursor location; `scroll_delta_x`
     * and `scroll_delta_y` hold the scroll amounts (positive = scroll right/down).
     */
    struct PointerEvent
    {
        PointerEventKind  kind           = PointerEventKind::move;
        int32_t           pointer_id     = 0;      ///< Finger/stylus ID; 0 for mouse
        Offset            position;                ///< Logical pixels from surface origin
        float             pressure       = 1.0f;   ///< 0.0–1.0; 1.0 for mouse, 0.0 for hover
        PointerDeviceKind device_kind    = PointerDeviceKind::touch; ///< Selects gesture slop
        PointerButton     button         = PointerButton::primary;  ///< Which mouse button (mouse events only)
        float             scroll_delta_x = 0.0f;   ///< Scroll amount, x axis (scroll events only)
        float             scroll_delta_y = 0.0f;   ///< Scroll amount, y axis (scroll events only)

        /// Stylus tilt magnitude, in radians: 0 = perpendicular to the
        /// surface, pi/2 = flat against it. 0.0 (the default) for any
        /// device that doesn't report tilt (mouse, touch, or a platform
        /// bridge that hasn't wired this up yet) — not just for a stylus
        /// held perfectly upright, so callers modulating stroke width from
        /// this must treat 0.0 as "no tilt data," not "definitely upright."
        /// Only device_kind == stylus/invertedStylus events currently ever
        /// set this to a nonzero value.
        float             tilt           = 0.0f;

        /// Compass-style direction the stylus is leaning, in radians,
        /// range -pi to pi. Meaningless when `tilt` is 0.0 (either the
        /// stylus is genuinely upright, or tilt isn't reported at all —
        /// see `tilt`'s doc comment). iOS sources this from
        /// `UITouch.azimuthAngle` (0 to 2*pi there; rebased into -pi..pi
        /// here) and Android from `AMOTION_EVENT_AXIS_ORIENTATION` — the
        /// two platforms' zero-direction reference does not necessarily
        /// agree, so treat exact values as approximate until verified
        /// against real hardware (this repo's Android tablet + iPad).
        float             tilt_orientation = 0.0f;

        /// Position in the recipient render box's own coordinate space, i.e.
        /// relative to its top-left corner. Filled in per-target by
        /// PointerDispatcher::dispatch() from the hit-test path, mirroring
        /// Flutter's `localPosition` on PointerEvent/DragDetails.
        Offset            local_position;

        /// Milliseconds since std::chrono::steady_clock's epoch, when this
        /// event occurred. 0 (the default) means "unset" --
        /// PointerDispatcher::handlePointerEvent() stamps it with the
        /// current time if still 0 by the time it reaches there, so real
        /// platform events (which don't currently set this) keep working
        /// unchanged. Tests wanting deterministic gesture timing (velocity,
        /// momentum) set this explicitly instead of relying on real elapsed
        /// wall-clock time between synthetic events. Appended last, not
        /// inserted, since some platform adapters (e.g. macOS's run_app.mm)
        /// construct PointerEvents via positional aggregate init.
        uint64_t          timestamp_ms   = 0;

        /// Scroll events only: gesture phase — see ScrollPhase. Appended
        /// last for the same positional-aggregate-init reason as
        /// timestamp_ms.
        ScrollPhase       scroll_phase   = ScrollPhase::none;
    };

} // namespace systems::leal::campello_widgets
