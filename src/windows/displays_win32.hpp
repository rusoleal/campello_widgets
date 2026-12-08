#pragma once

// Windows' displays (displays.cpp) as the windowing code needs them: the
// physical rectangles of a display by id, and the id of a window's monitor.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <optional>
#include <string>

namespace systems::leal::campello_widgets::win32
{
    /// A connected display's monitor, in physical desktop pixels.
    struct MonitorRects
    {
        HMONITOR monitor = nullptr;
        RECT     bounds{};     ///< rcMonitor
        RECT     work_area{};  ///< rcWork: without the task bar
    };

    /// The display with DisplayInfo::id `id`, if it is connected.
    std::optional<MonitorRects> monitorForDisplay(const std::string& id);

    /// The DisplayInfo::id of `monitor` (empty if it isn't one of Displays::all()).
    std::string displayIdForMonitor(HMONITOR monitor);
}
