#pragma once

#include <functional>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Runs `task` soon, but not now: Dart's `scheduleMicrotask`.
     *
     * Microtasks run on the UI thread in the order they were scheduled, once
     * the work in hand is done: after the pointer or key event being handled
     * (the outermost one, if one handler dispatches another), and at the
     * start of every frame. Microtasks a microtask schedules run in the same
     * drain, before anything else happens, as in Dart. Scheduling one asks
     * for a frame, so it runs even with no event coming.
     *
     * Future's callbacks run as microtasks: never inside the call that
     * completes the future, nor inside then() on one already complete.
     *
     * UI thread only (like FrameScheduler): Dart's futures belong to one
     * isolate. From a worker thread, hand the work over with
     * PlatformWindowing::postTask() first.
     */
    void scheduleMicrotask(std::function<void()> task);

    /** @brief The microtask queue scheduleMicrotask() feeds. */
    class Microtasks
    {
    public:
        /**
         * @brief Runs every pending microtask, and those they schedule,
         * until none is left. A no-op when called from inside a microtask
         * (the drain in progress takes the new ones). An exception a
         * microtask throws is reported (stderr) and the rest still run.
         */
        static void drain();

        /** @brief Whether any microtask is waiting to run. */
        static bool hasPending();

        /**
         * @brief Drains when the outermost scope ends: what an event handler
         * declares (PointerDispatcher::handlePointerEvent,
         * FocusManager::handleKeyEvent), so microtasks run once the whole
         * event has been handled.
         */
        class DrainScope
        {
        public:
            DrainScope() noexcept;
            ~DrainScope();
            DrainScope(const DrainScope&)            = delete;
            DrainScope& operator=(const DrainScope&) = delete;
        };
    };

} // namespace systems::leal::campello_widgets
