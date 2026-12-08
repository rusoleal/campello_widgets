#pragma once

#include <campello_widgets/ui/platform_windowing.hpp>

#include <memory>

namespace systems::leal::campello_gpu { class Device; }

namespace systems::leal::campello_widgets
{
    /**
     * @brief Windows' PlatformWindowing, without runApp(): native windows
     * (WindowController) from a process that runs its own message loop, such
     * as a test.
     *
     * The first call sets up the windowing host with `device` (later calls
     * keep that device); install the result with
     * PlatformWindowing::setInstance() and keep it alive while its windows
     * are. Windows' messages must be pumped on this thread. runApp() needs
     * none of this.
     */
    std::unique_ptr<PlatformWindowing> createWin32PlatformWindowing(std::shared_ptr<campello_gpu::Device> device);
}
