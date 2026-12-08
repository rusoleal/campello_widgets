#include <campello_widgets/ui/frame_timings.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>

namespace systems::leal::campello_widgets::FrameTimings
{

    namespace
    {
        std::atomic<uint64_t> g_next_id{1};
        std::atomic<uint64_t> g_last_id{0};
        uint64_t              g_building_id = 0; // UI thread only

        std::mutex                g_listener_mutex;
        std::shared_ptr<Listener> g_listener;
    }

    void setListener(Listener listener)
    {
        std::lock_guard<std::mutex> lock(g_listener_mutex);
        g_listener = listener ? std::make_shared<Listener>(std::move(listener)) : nullptr;
    }

    uint64_t buildingFrameId() noexcept { return g_building_id; }

    uint64_t lastFrameId() noexcept { return g_last_id.load(std::memory_order_acquire); }

    uint64_t nowNs() noexcept
    {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    uint64_t beginFrame() noexcept
    {
        g_building_id = g_next_id.fetch_add(1, std::memory_order_relaxed);
        g_last_id.store(g_building_id, std::memory_order_release);
        return g_building_id;
    }

    void endFrame() noexcept { g_building_id = 0; }

    void reportPresented(uint64_t frame_id, uint64_t present_ns, FramePresentKind kind)
    {
        if (frame_id == 0) return;
        std::shared_ptr<Listener> listener;
        {
            std::lock_guard<std::mutex> lock(g_listener_mutex);
            listener = g_listener;
        }
        if (listener) (*listener)(frame_id, present_ns, kind);
    }

} // namespace systems::leal::campello_widgets::FrameTimings
