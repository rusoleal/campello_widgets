#include <campello_widgets/ui/pencil_input.hpp>

#include <mutex>

namespace systems::leal::campello_widgets
{
    namespace
    {
        std::mutex                               s_mutex;
        std::function<void(const PencilEvent&)>  s_handler;
    }

    void PencilInput::setHandler(std::function<void(const PencilEvent&)> handler)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_handler = std::move(handler);
    }

    std::function<void(const PencilEvent&)> PencilInput::handler()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_handler;
    }

    void PencilInput::dispatch(const PencilEvent& event)
    {
        // Copied out, not called under the lock: the handler may set state
        // (setState) or replace itself.
        const auto h = handler();
        if (h) h(event);
    }

} // namespace systems::leal::campello_widgets
