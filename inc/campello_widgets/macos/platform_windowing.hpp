#pragma once

#include <campello_widgets/ui/platform_windowing.hpp>

#include <memory>

namespace systems::leal::campello_gpu { class Device; }

namespace systems::leal::campello_widgets
{
    /**
     * @brief The macOS PlatformWindowing, for embedders and tests that don't
     *        go through runApp() (which installs its own).
     *
     * Windows it creates draw with `device`. Install it with
     * PlatformWindowing::setInstance(); keep it alive while its windows are.
     * NSApplication must exist ([NSApplication sharedApplication]).
     */
    std::unique_ptr<PlatformWindowing> createMacPlatformWindowing(std::shared_ptr<campello_gpu::Device> device);
}
