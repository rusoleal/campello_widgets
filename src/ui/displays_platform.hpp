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
}
