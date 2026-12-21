#include <campello_widgets/ui/displays.hpp>

#include "displays_platform.hpp"

#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>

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
            /// Per display, with `testing`: its modes, and the mode it had
            /// before the first setMode().
            std::map<std::string, std::vector<DisplayMode>, std::less<>> testing_modes;
            std::map<std::string, DisplayMode, std::less<>>              testing_restore;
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

    std::vector<DisplayMode> Displays::modes(std::string_view display_id)
    {
        auto& s = state();
        if (s.testing)
        {
            auto it = s.testing_modes.find(display_id);
            return it == s.testing_modes.end() ? std::vector<DisplayMode>{} : it->second;
        }
        if (display_id.empty()) return {};
        return detail::platformModes(display_id);
    }

    bool Displays::setMode(std::string_view display_id, const DisplayMode& mode)
    {
        auto& s = state();
        if (!s.testing) return !display_id.empty() && detail::platformSetMode(display_id, mode);

        auto modes = s.testing_modes.find(display_id);
        if (modes == s.testing_modes.end()) return false;
        bool known = false;
        for (auto& m : modes->second) known = known || m.id == mode.id;
        if (!known) return false;
        for (auto& d : *s.testing)
        {
            if (d.id != display_id) continue;
            s.testing_restore.try_emplace(std::string(display_id), d.mode);
            d.mode       = mode;
            d.refresh_hz = static_cast<float>(mode.refreshHz());
            notifyChanged();
            return true;
        }
        return false;
    }

    void Displays::restoreMode(std::string_view display_id)
    {
        auto& s = state();
        if (!s.testing)
        {
            if (!display_id.empty()) detail::platformRestoreMode(display_id);
            return;
        }
        auto saved = s.testing_restore.find(display_id);
        if (saved == s.testing_restore.end()) return;
        for (auto& d : *s.testing)
        {
            if (d.id != display_id) continue;
            d.mode       = saved->second;
            d.refresh_hz = static_cast<float>(d.mode.refreshHz());
        }
        s.testing_restore.erase(saved);
        notifyChanged();
    }

    void Displays::setForTesting(std::optional<std::vector<DisplayInfo>> displays)
    {
        auto& s = state();
        s.testing = std::move(displays);
        if (!s.testing)
        {
            s.testing_modes.clear();
            s.testing_restore.clear();
        }
        notifyChanged();
    }

    void Displays::setModesForTesting(std::string display_id, std::vector<DisplayMode> modes)
    {
        state().testing_modes[std::move(display_id)] = std::move(modes);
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

    detail::Rational detail::refreshRational(double hz)
    {
        if (!(hz > 0.0)) return {};
        // A whole rate, or a whole rate slowed by 1000/1001 (NTSC's).
        const double whole = std::round(hz);
        if (std::fabs(hz - whole) < 0.005) return {static_cast<uint32_t>(whole), 1};
        const double ntsc = std::round(hz * 1.001);
        if (std::fabs(hz - ntsc * 1000.0 / 1001.0) < 0.005)
            return {static_cast<uint32_t>(ntsc * 1000.0), 1001};
        const auto milli = static_cast<uint32_t>(std::lround(hz * 1000.0));
        const uint32_t g = std::gcd(milli, 1000u);
        return {milli / g, 1000u / g};
    }

#if !(defined(__APPLE__) && TARGET_OS_OSX)
    // Not implemented on this platform yet (Windows: next, see
    // CAMERA_SYNC_PROPOSAL.md).
    std::vector<DisplayMode> detail::platformModes(std::string_view) { return {}; }
    bool detail::platformSetMode(std::string_view, const DisplayMode&) { return false; }
    void detail::platformRestoreMode(std::string_view) {}
#endif

#if !(defined(__APPLE__) && TARGET_OS_OSX) && !defined(_WIN32)
    // Not implemented on this platform yet.
    std::vector<DisplayInfo> detail::platformDisplays() { return {}; }
    void detail::platformWatchDisplays(std::function<void()>) {}
#endif
}
