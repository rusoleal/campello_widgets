#pragma once

#include <campello_widgets/ui/rect.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace systems::leal::campello_widgets
{
    /// One connected display (a monitor, a projector, a laptop's panel).
    struct DisplayInfo
    {
        /// Stable: the same physical display keeps its id across reconnects,
        /// restarts and port changes where the platform can tell (it is
        /// built from the display's vendor, model and serial number; without
        /// a serial, two identical displays are told apart by their unit or
        /// connector). What apps store to find a display again.
        std::string id;
        /// For people: "DELL U2720Q", "Built-in Retina Display".
        std::string name;
        /// In the desktop's logical coordinates: (0, 0) is the top-left of
        /// the primary display, y grows down, on every platform.
        Rect     bounds;
        /// `bounds` minus menu bars, docks and task bars.
        Rect     work_area;
        float    device_pixel_ratio = 1.0f;
        /// The current mode, physical pixels.
        uint32_t pixel_width  = 0;
        uint32_t pixel_height = 0;
        float    refresh_hz   = 60.0f;
        bool     primary      = false;
        bool     built_in     = false;  ///< A laptop's own panel.

        bool operator==(const DisplayInfo&) const = default;
    };

    /**
     * @brief The connected displays, and changes to them.
     *
     * Use the ids with WindowOptions::display and
     * PlatformWindow::setFullScreen() to put a window on a display.
     * Implemented on macOS and Windows; other platforms return an empty list for now
     * (see FULLSCREEN_DISPLAYS_PROPOSAL.md).
     */
    class Displays
    {
    public:
        /// Every connected display, the primary first. Empty where the
        /// platform can't tell.
        static std::vector<DisplayInfo> all();
        static std::optional<DisplayInfo> find(std::string_view id);

        /// `on_changed` runs on the UI thread after displays connect,
        /// disconnect, or change mode, scale or arrangement (once per burst
        /// of platform events). Returns an id for unsubscribe().
        static uint64_t subscribe(std::function<void()> on_changed);
        static void     unsubscribe(uint64_t id);

        /// Tests: what all() returns from now on (std::nullopt: the
        /// platform's again). Runs the subscribers.
        static void setForTesting(std::optional<std::vector<DisplayInfo>> displays);

        /// For platform layers: displays changed, run the subscribers.
        static void notifyChanged();
    };

    namespace detail
    {
        /// A display id from hardware identification: "<prefix>:<vendor>-<model>-<serial>"
        /// in hex, or "<prefix>:<vendor>-<model>-u<unit>" when there's no
        /// serial number (0).
        std::string hardwareDisplayId(std::string_view prefix, uint32_t vendor, uint32_t model,
                                      uint32_t serial, uint32_t unit);
    }
}
