#pragma once

#include <campello_widgets/ui/pointer_event.hpp>

namespace systems::leal::campello_widgets::detail
{

    /**
     * @brief Turns the scroll part of one `wl_pointer.frame` into scroll
     * events with a ScrollPhase.
     *
     * Since wl_seat version 5, the compositor groups each logical pointer
     * event into a frame: an optional `axis_source` (wheel, finger,
     * continuous, wheel tilt), the `axis` deltas, and an `axis_stop` per axis
     * when a finger scroll ends (fingers lifted). Compositors send no
     * kinetic events of their own for finger scrolling; toolkits run their
     * own fling. So a touchpad gesture maps onto ScrollPhase like macOS's:
     * the first frame with motion is `began`, later ones `update`, and the
     * frame carrying `axis_stop` `ended` — the scrollables then start their
     * own fling at once, instead of inferring the end from a gap in events
     * (which froze the list ~40ms before the fling started).
     *
     * Wheel, continuous and tilt sources produce phase `none`, as before.
     *
     * Kept free of Wayland types so it can be unit tested on any platform;
     * wayland_window.cpp feeds it from the wl_pointer listener.
     */
    class WaylandScrollFrame
    {
    public:
        enum class Source { unknown, wheel, finger, continuous, wheel_tilt };

        void source(Source s) noexcept { source_ = s; }

        void axis(bool vertical, float value) noexcept
        {
            (vertical ? dy_ : dx_) += value;
            has_axis_ = true;
        }

        void stop() noexcept { stop_ = true; }

        /// Whether a finger scroll is in progress (began, not yet ended).
        bool fingerActive() const noexcept { return finger_active_; }

        /**
         * @brief Ends the frame: calls `emit(dx, dy, phase)` for each scroll
         * event to dispatch, in order (zero, one or two of them), then
         * clears the frame.
         */
        template <class Emit>
        void endFrame(Emit&& emit)
        {
            // Not every compositor repeats axis_source in the frame that
            // carries axis_stop: an unknown source during an active finger
            // scroll still belongs to it.
            const bool finger = source_ == Source::finger ||
                                (source_ == Source::unknown && finger_active_);
            if (finger)
            {
                if (has_axis_ && (dx_ != 0.0f || dy_ != 0.0f))
                {
                    emit(dx_, dy_, finger_active_ ? ScrollPhase::update : ScrollPhase::began);
                    finger_active_ = true;
                }
                if (stop_ && finger_active_)
                {
                    emit(0.0f, 0.0f, ScrollPhase::ended);
                    finger_active_ = false;
                }
            }
            else if (has_axis_)
            {
                // A different source took over mid-gesture: end the finger
                // scroll first (no fling — tracker velocity decides).
                if (finger_active_)
                {
                    emit(0.0f, 0.0f, ScrollPhase::ended);
                    finger_active_ = false;
                }
                emit(dx_, dy_, ScrollPhase::none);
            }
            clearFrame();
        }

        /// Pointer left the surface: end an active finger scroll there.
        template <class Emit>
        void cancel(Emit&& emit)
        {
            if (finger_active_) emit(0.0f, 0.0f, ScrollPhase::ended);
            finger_active_ = false;
            clearFrame();
        }

    private:
        void clearFrame() noexcept
        {
            source_   = Source::unknown;
            dx_       = 0.0f;
            dy_       = 0.0f;
            has_axis_ = false;
            stop_     = false;
        }

        Source source_        = Source::unknown;
        float  dx_            = 0.0f;
        float  dy_            = 0.0f;
        bool   has_axis_      = false;
        bool   stop_          = false;
        bool   finger_active_ = false;
    };

} // namespace systems::leal::campello_widgets::detail
