#include <campello_widgets/ui/microtask.hpp>
#include <campello_widgets/ui/frame_scheduler.hpp>
#include <campello_widgets/ui/thread_checker.hpp>

#include <cstdio>
#include <deque>
#include <exception>
#include <utility>

namespace systems::leal::campello_widgets
{

    namespace
    {
        std::deque<std::function<void()>> g_queue;
        bool                              g_draining = false;
        int                               g_scopes   = 0;
    } // namespace

    void scheduleMicrotask(std::function<void()> task)
    {
        ThreadChecker::instance().assertOnBoundThread("scheduleMicrotask");
        if (!task) return;
        g_queue.push_back(std::move(task));
        // So it runs even when no event is coming: the next frame drains.
        FrameScheduler::scheduleFrame();
    }

    void Microtasks::drain()
    {
        if (g_draining) return;
        g_draining = true;
        while (!g_queue.empty())
        {
            auto task = std::move(g_queue.front());
            g_queue.pop_front();
            try
            {
                task();
            }
            catch (const std::exception& e)
            {
                std::fprintf(stderr, "campello_widgets: an exception escaped a microtask: %s\n", e.what());
            }
            catch (...)
            {
                std::fprintf(stderr, "campello_widgets: an exception escaped a microtask\n");
            }
        }
        g_draining = false;
    }

    bool Microtasks::hasPending()
    {
        return !g_queue.empty();
    }

    Microtasks::DrainScope::DrainScope() noexcept
    {
        ++g_scopes;
    }

    Microtasks::DrainScope::~DrainScope()
    {
        if (--g_scopes == 0) drain();
    }

} // namespace systems::leal::campello_widgets
