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
    /// One way a display can run: a resolution and a refresh rate (see
    /// Displays::modes() and Displays::setMode(), CAMERA_SYNC_PROPOSAL.md).
    struct DisplayMode
    {
        /// The desktop's size in this mode, logical pixels ("looks like").
        uint32_t width  = 0;
        uint32_t height = 0;
        /// What the display is sent, physical pixels.
        uint32_t pixel_width  = 0;
        uint32_t pixel_height = 0;
        /// The refresh rate exactly: 24000/1001 for "23.976 Hz". Where the
        /// platform gives only a decimal number (macOS), the nearest video
        /// rate (n or n * 1000/1001 Hz) within 0.005 Hz, else rounded to
        /// 1/1000 Hz (see detail::refreshRational()).
        uint32_t refresh_num = 60;
        uint32_t refresh_den = 1;
        bool     interlaced  = false;
        /// The platform's own name for the mode, opaque: tells apart modes
        /// that look the same here. What setMode() looks the mode up by.
        std::string id;

        double refreshHz() const { return refresh_den ? double(refresh_num) / refresh_den : 0.0; }
        bool operator==(const DisplayMode&) const = default;
    };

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
        /// The mode it runs in now (an empty id where the platform can't
        /// tell). `refresh_hz` stays the rate windows draw at, which can be
        /// a variable-refresh panel's highest.
        DisplayMode mode;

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

        /// Every mode `display_id` can run in that the desktop can use, the
        /// platform's order, without duplicates. Empty for a display that
        /// isn't connected, or where the platform can't tell (implemented on
        /// macOS; Windows next).
        static std::vector<DisplayMode> modes(std::string_view display_id);

        /// Switches `display_id` to `mode` (one of modes(), found by its id)
        /// **for this app's lifetime**: when the app quits or crashes, the
        /// system puts back the mode the user chose. The subscribers hear of
        /// it as a change. False if the display isn't connected, the mode
        /// isn't one of its modes, or the system refused it. macOS applies
        /// it only in a regular app that has been active (as runApp()
        /// apps are): a command-line process's switch is reported by
        /// CoreGraphics but the display keeps its timing. It then stays
        /// while other apps are in front.
        static bool setMode(std::string_view display_id, const DisplayMode& mode);

        /// Puts back the mode `display_id` had before this app's first
        /// setMode() on it. Nothing if setMode() never changed it.
        static void restoreMode(std::string_view display_id);

        /// Tests: what all() returns from now on (std::nullopt: the
        /// platform's again, and no test modes). Runs the subscribers.
        static void setForTesting(std::optional<std::vector<DisplayInfo>> displays);

        /// Tests, with setForTesting(): what modes(display_id) returns.
        /// setMode() then changes that display's `mode` and `refresh_hz` in
        /// the test list (and runs the subscribers); restoreMode() puts the
        /// first one back.
        static void setModesForTesting(std::string display_id, std::vector<DisplayMode> modes);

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

        /// A refresh rate given in Hz as a fraction: n/1 or (n * 1000)/1001
        /// when it's within 0.005 Hz of one (23.976 → 24000/1001), else
        /// rounded to 1/1000 Hz and reduced (59.875 → 479/8). 0/1 for 0 or
        /// less.
        struct Rational { uint32_t num = 0; uint32_t den = 1; };
        Rational refreshRational(double hz);
    }
}
