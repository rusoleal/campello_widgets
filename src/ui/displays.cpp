#include <campello_widgets/ui/displays.hpp>

#include "displays_platform.hpp"

#include <cstdio>
#include <map>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace systems::leal::campello_widgets
{
    namespace
    {
        struct State
        {
            std::optional<std::vector<DisplayInfo>>   testing;
            std::map<uint64_t, std::function<void()>> subscribers;
            uint64_t                                  next_id  = 1;
            bool                                      watching = false;
        };

        State& state()
        {
            static State s;
            return s;
        }
    }

    std::vector<DisplayInfo> Displays::all()
    {
        auto& s = state();
        if (s.testing) return *s.testing;
        return detail::platformDisplays();
    }

    std::optional<DisplayInfo> Displays::find(std::string_view id)
    {
        if (id.empty()) return std::nullopt;
        for (auto& d : all())
            if (d.id == id) return d;
        return std::nullopt;
    }

    uint64_t Displays::subscribe(std::function<void()> on_changed)
    {
        auto& s = state();
        const uint64_t id = s.next_id++;
        s.subscribers[id] = std::move(on_changed);
        if (!s.watching)
        {
            s.watching = true;
            detail::platformWatchDisplays([] { Displays::notifyChanged(); });
        }
        return id;
    }

    void Displays::unsubscribe(uint64_t id)
    {
        state().subscribers.erase(id);
    }

    void Displays::setForTesting(std::optional<std::vector<DisplayInfo>> displays)
    {
        state().testing = std::move(displays);
        notifyChanged();
    }

    void Displays::notifyChanged()
    {
        // Copy: a subscriber may subscribe or unsubscribe.
        const auto subscribers = state().subscribers;
        for (auto& [id, callback] : subscribers)
            if (callback && state().subscribers.count(id)) callback();
    }

    std::string detail::hardwareDisplayId(std::string_view prefix, uint32_t vendor, uint32_t model,
                                          uint32_t serial, uint32_t unit)
    {
        char buffer[64];
        if (serial != 0)
            std::snprintf(buffer, sizeof buffer, "%x-%x-%x", vendor, model, serial);
        else
            std::snprintf(buffer, sizeof buffer, "%x-%x-u%u", vendor, model, unit);
        return std::string(prefix) + ":" + buffer;
    }

#if !(defined(__APPLE__) && TARGET_OS_OSX) && !defined(_WIN32)
    // Not implemented on this platform yet.
    std::vector<DisplayInfo> detail::platformDisplays() { return {}; }
    void detail::platformWatchDisplays(std::function<void()>) {}
#endif
}
