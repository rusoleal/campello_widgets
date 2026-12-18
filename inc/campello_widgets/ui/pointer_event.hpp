#pragma once

#include <array>
#include <cstdint>
#include <campello_widgets/ui/offset.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Runtime switches for how platform bridges read stylus/touch
     * input. Main (UI) thread only.
     *
     * Both default to on. They exist so latency experiments can compare
     * the variants on a device without rebuilding.
     */
    struct StylusInputOptions
    {
        /// Deliver every intermediate sample the hardware reported since the
        /// last event as its own `move` event: iOS
        /// `-[UIEvent coalescedTouchesForTouch:]` (Apple Pencil samples at
        /// 240 Hz, the display refreshes at 60/120 Hz) and Android
        /// `AMotionEvent_getHistorical*()`. Off: only the latest sample of
        /// each batch is delivered (the behaviour before this option).
        static inline bool coalesced_samples = true;

        /// Attach the platform's predicted samples to move events (see
        /// `PointerEvent::predicted`). iOS only
        /// (`-[UIEvent predictedTouchesForTouch:]`); Android's NDK has no
        /// motion predictor, so apps predict themselves there.
        static inline bool predicted_samples = true;

        /// Android: deliver pointer events as soon as they arrive instead of
        /// once per frame (`View.requestUnbufferedDispatch`, API 30+). By
        /// default Android batches motion events, resamples them about 5 ms
        /// in the past and hands them over at the start of the next frame,
        /// which for a native app usually means after its own frame was
        /// already built: the newest sample is about one frame + 5 ms old
        /// when painted. Unbuffered, the frame built at each vsync sees
        /// samples a few ms old. Costs more main-thread wakeups (one per
        /// hardware sample, ~240–480 Hz with a pen). Re-read on the next
        /// input event, so it can be toggled at runtime. No effect on iOS,
        /// which always delivers touches immediately.
        static inline bool unbuffered_input = true;

        /// iOS: draw a frame as soon as touches arrive instead of at the next
        /// display-link tick. UIKit delivers touches once per refresh, and
        /// whether that comes just before or just after the display link
        /// varies from session to session; when it comes after, every sample
        /// waits a whole refresh (measured on an iPad 7th gen: input → paint
        /// 26 ms instead of 10 ms). With this on, a frame is drawn right after
        /// each touch delivery (at most one per refresh), and while touches
        /// are down the display-link frames are skipped. No effect on Android,
        /// where unbuffered input already reaches each frame.
        static inline bool draw_on_input = false;
    };

    /**
     * @brief One input sample: a position with its pen properties and time.
     * Used for `PointerEvent::predicted`.
     */
    struct PointerSample
    {
        Offset   position;                 ///< Same space as PointerEvent::position
        float    pressure         = 0.0f;
        float    tilt             = 0.0f;
        float    tilt_orientation = 0.0f;
        uint64_t timestamp_ns     = 0;     ///< steady_clock nanoseconds (see PointerEvent::timestamp_ns)
    };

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
        /// A trackpad's pinch and rotate (macOS): a signal like `scroll`,
        /// not a contact. `pinch_scale` and `pinch_rotation` are this
        /// event's change; `scroll_phase` says began / update / ended.
        /// Like Flutter's PointerPanZoom events, minus the pan (a
        /// trackpad's two-finger pan comes as `scroll`).
        pinch,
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
     * Pinch events: `position` is the cursor location; `pinch_scale` and
     * `pinch_rotation` hold this event's change.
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

        /// When the hardware sampled this event, in
        /// `std::chrono::steady_clock` nanoseconds (the same clock as
        /// `FrameTimings` presentation times), or 0 when the platform
        /// bridge doesn't report it. Unlike `timestamp_ms` this is the
        /// sample's own time, not the time it was dispatched: for coalesced
        /// samples it can be several milliseconds in the past. Used to
        /// measure input-to-display latency.
        uint64_t          timestamp_ns   = 0;

        static constexpr std::size_t kMaxPredictedSamples = 8;

        /// Samples the platform predicts the pointer will reach next, in
        /// time order, valid only for the duration of the event's dispatch.
        /// Set only on `move` events, and only on the last event of each
        /// coalesced batch. They are **not** real input: draw them as a
        /// temporary extension of a stroke and replace them on the next
        /// event; never commit them. Gesture recognizers ignore them.
        /// See `StylusInputOptions::predicted_samples`.
        std::array<PointerSample, kMaxPredictedSamples> predicted{};
        uint8_t           predicted_count = 0;

        /// Stylus barrel buttons held (`StylusButtons` bits), on stylus
        /// events where the platform reports them (Android); 0 otherwise.
        /// Their presses and releases, in contact or hovering, also go to
        /// `PencilInput`'s handler. Appended last (positional aggregate init).
        uint32_t          stylus_buttons = 0;

        /// Pinch events only: this event's change of scale, as a factor
        /// (1 = none; 1.1 = 10% bigger). Multiply them up for the gesture's.
        float             pinch_scale    = 1.0f;

        /// Pinch events only: this event's turn, in radians, clockwise on
        /// screen (y down), as ScaleUpdateDetails::rotation. Add them up
        /// for the gesture's.
        float             pinch_rotation = 0.0f;

        /// Touch only: the finger's contact with the screen, in logical
        /// pixels: its longest width across (`contact_major`) and its width
        /// at right angles to that (`contact_minor`), as the touchscreen
        /// measures them; 0 when the platform doesn't report it (mouse,
        /// stylus, desktop platforms). A finger pressed harder or laid
        /// flatter touches more: apps can use it as a stand-in for the
        /// pressure fingers don't have. Coarse and device-dependent: iOS
        /// reports one radius in steps of about 10 points (both widths are
        /// its diameter), Android the axes its touchscreen measures. Appended
        /// last (positional aggregate init).
        float             contact_major  = 0.0f;
        float             contact_minor  = 0.0f;
        /// How far `contact_major` may be off, either way (iOS's
        /// `majorRadiusTolerance`, as a width); 0 where not reported.
        float             contact_tolerance = 0.0f;
    };

} // namespace systems::leal::campello_widgets
