// Private: what each platform provides to Displays (src/ui/displays.cpp).
// macOS: src/macos/displays.mm. Others: empty stubs in displays.cpp.
#pragma once

#include <campello_widgets/ui/displays.hpp>

#include <functional>
#include <vector>

namespace systems::leal::campello_widgets::detail
{
    std::vector<DisplayInfo> platformDisplays();
    /// Called once, by the first Displays::subscribe(): from then on call
    /// `changed` on the UI thread when displays change.
    void platformWatchDisplays(std::function<void()> changed);
    /// Displays::modes(), setMode() and restoreMode() for a connected
    /// display's id. macOS: src/macos/displays.mm; others: stubs.
    std::vector<DisplayMode> platformModes(std::string_view display_id);
    bool platformSetMode(std::string_view display_id, const DisplayMode& mode);
    void platformRestoreMode(std::string_view display_id);
}
