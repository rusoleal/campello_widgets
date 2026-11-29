#pragma once

#include <campello_widgets/ui/pointer_event.hpp>

namespace systems::leal::campello_widgets::detail
{

    /**
     * @brief Turns DirectManipulation viewport callbacks for a precision
     * touchpad into scroll events with a ScrollPhase.
     *
     * Windows only reports a precision-touchpad gesture's phases (fingers
     * down, moving, lifted) through DirectManipulation: the legacy
     * WM_MOUSEWHEEL messages carry deltas and nothing else, so scrollables
     * had to guess the end of a gesture from a gap in events, and the
     * list froze for that gap before flinging. With a DirectManipulation
     * viewport on the window, the gesture maps onto ScrollPhase like
     * macOS's (and like Flutter's Windows embedder, which this mirrors):
     *
     *  - status RUNNING            → `began` (fingers down; catches a fling)
     *  - content updates RUNNING   → `update`, delta = −(change in the
     *                                content translation), physical pixels
     *  - RUNNING → anything else   → `ended` (fingers lifted): the
     *                                scrollables start their own fling
     *  - INERTIA content updates   → dropped: DirectManipulation's own
     *                                inertia would stack on the framework's
     *                                fling (the "double momentum" glitch)
     *  - INERTIA → anything else   → the caller resets the content transform
     *                                (statusChanged() returns true); the
     *                                callbacks that reset causes are ignored
     *                                until it brings the viewport to READY
     *
     * The status values mirror DIRECTMANIPULATION_STATUS so the caller can
     * cast them. Kept free of Windows types so it can be unit tested on any
     * platform; direct_manipulation.cpp feeds it from the COM callbacks.
     */
    class DirectManipulationPhases
    {
    public:
        enum class Status
        {
            building  = 0,
            enabled   = 1,
            disabled  = 2,
            running   = 3,
            inertia   = 4,
            ready     = 5,
            suspended = 6,
        };

        /**
         * @brief Viewport status changed. `pan_x`/`pan_y` are the content
         * transform's current translation. Calls `emit(dx, dy, phase)` for
         * the scroll event to dispatch, if any. Returns true when the caller
         * must reset the content transform (ZoomToRect to the viewport).
         */
        template <class Emit>
        bool statusChanged(Status current, Status previous,
                           float pan_x, float pan_y, Emit&& emit)
        {
            if (resetting_)
            {
                resetting_ = current != Status::ready;
                return false;
            }
            if (current == Status::running)
            {
                last_x_ = pan_x;
                last_y_ = pan_y;
                active_ = true;
                emit(0.0f, 0.0f, ScrollPhase::began);
                return false;
            }
            if (previous == Status::running && active_)
            {
                active_ = false;
                emit(0.0f, 0.0f, ScrollPhase::ended);
            }
            if (previous == Status::inertia)
            {
                // The reset (ZoomToRect) runs the viewport through status
                // changes of its own, back to READY: swallow them all.
                resetting_ = true;
                return true;
            }
            return false;
        }

        /// The content transform's translation changed.
        template <class Emit>
        void contentUpdated(float pan_x, float pan_y, Emit&& emit)
        {
            if (resetting_ || !active_) return;
            const float dx = pan_x - last_x_;
            const float dy = pan_y - last_y_;
            last_x_ = pan_x;
            last_y_ = pan_y;
            // The content moves with the fingers; the scroll offset the
            // other way (ScrollPhase deltas add to it).
            if (dx != 0.0f || dy != 0.0f) emit(-dx, -dy, ScrollPhase::update);
        }

        /// Whether the fingers are on the touchpad (began, not yet ended).
        bool active() const noexcept { return active_; }

    private:
        float last_x_    = 0.0f;
        float last_y_    = 0.0f;
        bool  active_    = false;
        bool  resetting_ = false;
    };

} // namespace systems::leal::campello_widgets::detail
