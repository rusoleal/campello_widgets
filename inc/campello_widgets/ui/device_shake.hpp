#pragma once

#include <cstdint>
#include <functional>

namespace systems::leal::campello_widgets
{

    /** @brief The device was shaken (one event a shake, as it ends). */
    struct ShakeEvent
    {
        /// Whether the user has the system's Shake to Undo on (iPadOS and
        /// iOS: Settings > Accessibility > Touch). An app that answers a
        /// shake with undo should do nothing when it's off.
        bool     undo_enabled = true;
        uint64_t timestamp_ns = 0;   ///< steady_clock; 0 if not reported
    };

    /**
     * @brief The app's handler for shakes of the device, as the system
     * recognises them (iOS: `UIEventSubtypeMotionShake`; how hard is its
     * choice).
     *
     * One process-wide handler, called on the UI thread, like `PencilInput`;
     * pass nullptr to remove it. Without one a shake goes on to UIKit. It
     * isn't called while a system controller is over the window (an alert, a
     * picker, the share sheet). Platforms without such input never call it.
     */
    class DeviceShake
    {
    public:
        static void setHandler(std::function<void(const ShakeEvent&)> handler);
        static std::function<void(const ShakeEvent&)> handler();
        /** @brief Called by the platform adapters. */
        static void dispatch(const ShakeEvent& event);
    };

} // namespace systems::leal::campello_widgets
