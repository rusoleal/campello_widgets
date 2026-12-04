#include <campello_widgets/ui/gesture_constants.hpp>

#include <atomic>
#include <chrono>

namespace systems::leal::campello_widgets
{
    namespace
    {
        // Defined here, not in the header: an inline function's static would
        // be one copy per shared library on some platforms (Windows DLLs).
        std::atomic<uint64_t (*)()> g_clock_override{nullptr};
    }

    uint64_t currentMonotonicMs() noexcept
    {
        if (auto clock = g_clock_override.load(std::memory_order_acquire)) return clock();
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count());
    }

    void setMonotonicClockForTesting(uint64_t (*clock)()) noexcept
    {
        g_clock_override.store(clock, std::memory_order_release);
    }
} // namespace systems::leal::campello_widgets
