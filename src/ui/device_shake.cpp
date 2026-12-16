#include <campello_widgets/ui/device_shake.hpp>

#include <mutex>

namespace systems::leal::campello_widgets
{
    namespace
    {
        std::mutex                               s_mutex;
        std::function<void(const ShakeEvent&)>  s_handler;
    }

    void DeviceShake::setHandler(std::function<void(const ShakeEvent&)> handler)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_handler = std::move(handler);
    }

    std::function<void(const ShakeEvent&)> DeviceShake::handler()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_handler;
    }

    void DeviceShake::dispatch(const ShakeEvent& event)
    {
        // Copied out, not called under the lock: the handler may set state
        // (setState) or replace itself.
        const auto h = handler();
        if (h) h(event);
    }

} // namespace systems::leal::campello_widgets
