#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <campello_widgets/ui/pointer_event.hpp>
#include <campello_widgets/ui/hit_test.hpp>
#include <campello_widgets/ui/gesture_arena_manager.hpp>
#include <campello_widgets/ui/pointer_signal_resolver.hpp>

namespace systems::leal::campello_widgets
{

    class RenderBox;

    /**
     * @brief Routes pointer events through the render tree via hit-testing.
     *
     * Usage:
     *  1. Construct with the root RenderBox.
     *  2. Call `addHandler()` from any render object that wants to receive events
     *     (GestureDetector's render object will do this).
     *  3. Feed platform events via `handlePointerEvent()`.
     *
     * Pointer capture semantics:
     *  - On `down`: hit-tests the tree, caches the hit path for this pointer_id,
     *    then dispatches to all registered handlers in the path (deepest first).
     *  - On `move` with an active capture: dispatches to the cached path.
     *  - On `move` without an active capture (hover): re-hit-tests each call.
     *  - On `up` / `cancel`: dispatches to the cached path, then clears it.
     */
    class PointerDispatcher
    {
    public:
        using Handler     = std::function<void(const PointerEvent&)>;
        using TickHandler = std::function<void(uint64_t now_ms)>;

        /// Unlike setRoot(), doesn't attach() `root` (tests that build a
        /// render tree by hand attach it themselves).
        explicit PointerDispatcher(std::shared_ptr<RenderBox> root = nullptr);
        ~PointerDispatcher();

        PointerDispatcher(const PointerDispatcher&)            = delete;
        PointerDispatcher& operator=(const PointerDispatcher&) = delete;

        /**
         * @brief Whether `dispatcher` points at a live PointerDispatcher.
         *
         * For objects that remember the dispatcher they registered with
         * (rather than looking one up) and may outlive it, e.g. a render
         * object torn down after its window. Mirrors RenderObject::isAlive().
         */
        static bool isAlive(const PointerDispatcher* dispatcher) noexcept;

        /**
         * @brief Sets (or replaces) the root render box used for hit-testing.
         *
         * Call after the widget tree is mounted and the root RenderBox is known.
         * Clears all active pointer state (captured pointers, hover path, etc.)
         * because the old hit-test tree is no longer valid.
         *
         * A root has no parent, and a render object is otherwise attach()ed
         * only when it gets one (RenderObject::setParent()), so this attaches
         * a parentless root (its pointer handlers, focus node, ... register
         * there) and detaches the root it replaces. Every platform installs
         * its windows' roots here.
         */
        void setRoot(std::shared_ptr<RenderBox> root) noexcept;

        // ------------------------------------------------------------------
        // Handler registration
        // ------------------------------------------------------------------

        /**
         * @brief Registers a handler called whenever `box` is in the hit path.
         *
         * Overwrites any previously registered handler for the same box.
         * Called by GestureDetector's render object on mount/update.
         */
        void addHandler(RenderBox* box, Handler handler);

        /** @brief Removes the handler for `box`, if any. */
        void removeHandler(RenderBox* box);

        // ------------------------------------------------------------------
        // Tick registration (for time-based recognizers, e.g. long press)
        // ------------------------------------------------------------------

        /**
         * @brief Registers a per-frame tick callback for `box`.
         *
         * Called by gesture recognizers that need time-based logic (long press).
         * `now_ms` is milliseconds from std::chrono::steady_clock epoch.
         */
        void addTickHandler(RenderBox* box, TickHandler handler);

        /** @brief Removes the tick handler for `box`, if any. */
        void removeTickHandler(RenderBox* box);

        /**
         * @brief Fires all registered tick handlers.
         *
         * Called once per frame from Renderer::renderFrame.
         *
         * @param now_ms Milliseconds from steady_clock epoch.
         */
        void tick(uint64_t now_ms);

        // ------------------------------------------------------------------
        // Event entry point
        // ------------------------------------------------------------------

        /**
         * @brief Routes a pointer event to any registered handlers in the hit path.
         *
         * Must be called from the render thread (same thread as renderFrame).
         * A scroll gesture (kind == scroll) stays with the boxes that were
         * under the cursor when it began, until the next one: its glide
         * (ScrollPhase::momentum, or the inertia a platform sends as plain
         * wheel events) doesn't pass to whatever the cursor moves over
         * meanwhile. Events without phases (ScrollPhase::none and direct)
         * count as one gesture while less than kScrollGestureGapMs passes
         * between them.
         */
        void handlePointerEvent(const PointerEvent& event);

        /// The pause that ends a scroll gesture without phases.
        static constexpr uint64_t kScrollGestureGapMs = 150;

        /**
         * Blocks (or unblocks) all pointer input, e.g. while a modal window
         * owns the app's attention (Phase 17). Blocking first cancels every
         * pointer in progress and ends hovers, so no gesture is left half
         * done; while blocked, handlePointerEvent() drops events.
         */
        void setInputBlocked(bool blocked);
        bool isInputBlocked() const noexcept { return input_blocked_; }

        /**
         * Observers of every pointer-down this dispatcher receives (before
         * hit testing, even when input is blocked): e.g. a popup window
         * closing when the user presses anywhere in its parent window.
         */
        using DownObserverId = uint64_t;
        DownObserverId addPointerDownObserver(Handler observer);
        void           removePointerDownObserver(DownObserverId id);

        // ------------------------------------------------------------------
        // Global accessor (set by the platform adapter, used by render objects)
        // ------------------------------------------------------------------

        /**
         * @brief Sets the dispatcher available during the current session.
         *
         * Called by the platform adapter (e.g. runApp on macOS) after the
         * dispatcher is created. Render objects call `activeDispatcher()` in
         * their constructor to register gesture handlers.
         */
        static void setActiveDispatcher(PointerDispatcher* dispatcher) noexcept;

        /** @brief Returns the dispatcher set for the current session, or nullptr. */
        static PointerDispatcher* activeDispatcher() noexcept;

        /**
         * @brief Marks a pointer as captured by a specific render box.
         * When captured, only the capturing box receives events for this pointer.
         */
        void capturePointer(int32_t pointer_id, RenderBox* box);

        /**
         * @brief Releases a captured pointer.
         */
        void releasePointer(int32_t pointer_id);

        /**
         * @brief Returns true if the given pointer is captured by any box.
         */
        bool isPointerCaptured(int32_t pointer_id) const;

        /**
         * @brief Returns the box that captured the given pointer, or nullptr.
         */
        RenderBox* getCapturingBox(int32_t pointer_id) const;

        // ------------------------------------------------------------------
        // Gesture arena
        // ------------------------------------------------------------------

        /**
         * @brief The gesture arena shared by recognizers competing for the
         * same pointer (e.g. a Draggable nested inside a scrollable).
         *
         * handlePointerEvent() calls close() once a `down` event has been
         * dispatched to every handler in the hit-test path, and sweep() once
         * `up`/`cancel` has been dispatched. Recognizers add() themselves
         * from within their own pointer-down handling and later resolve()
         * once their own gesture criteria are met.
         */
        GestureArenaManager& arena() noexcept { return arena_; }

        // ------------------------------------------------------------------
        // Pointer signal resolver (scroll/wheel events)
        // ------------------------------------------------------------------

        /**
         * @brief Resolves which handler actually acts on a scroll event
         * when multiple scrollables are in the same hit-test path (e.g. a
         * horizontal ListView nested inside a vertical page) — see
         * PointerSignalResolver's doc. handlePointerEvent() resets and
         * resolves this once per scroll event, around dispatch().
         */
        PointerSignalResolver& signalResolver() noexcept { return signal_resolver_; }

        // ------------------------------------------------------------------
        // Debug: pointer position tracking
        // ------------------------------------------------------------------

        struct PointerPosition {
            float x = 0.0f;
            float y = 0.0f;
            uint64_t timestamp_ms = 0;
        };

        /** @brief Returns the last 16 pointer positions for debug visualization. */
        const std::vector<PointerPosition>& recentPointerPositions() const noexcept
        {
            return recent_positions_;
        }

    private:
        struct ActivePointer
        {
            std::vector<HitTestEntry> path;       ///< Captured hit path (deepest first); local_position is the value at down time
            Offset                    down_position; ///< Global position at the down event, for delta-adjusting local_position on move/up
        };

        /// The scroll gesture in progress, or the last one: see handlePointerEvent().
        struct ScrollGesture
        {
            std::vector<HitTestEntry> path;             ///< Hit path when it began; local_position is the value then
            std::vector<RenderBox*>   scrollables;      ///< Those in the path that asked to scroll
            Offset                    position;         ///< Global position when it began
            uint64_t                  last_ms = 0;      ///< Its latest event
            bool                      phased  = false;  ///< Its events carry began / ended / momentum
            bool                      active  = false;
        };
        void dispatchScroll(const PointerEvent& event);

        /// Dispatches `event` to each target in `path`, setting `local_position`
        /// on the per-target copy from the corresponding HitTestEntry.
        void dispatch(const std::vector<HitTestEntry>& path, const PointerEvent& event);

        /// Returns true if |box| is a live RenderObject.
        static bool isBoxAlive(RenderBox* box) noexcept;

        std::shared_ptr<RenderBox>                       root_;
        /// setRoot() attach()ed root_ (it had no parent to do it).
        bool                                             root_attached_ = false;
        std::unordered_map<int32_t, ActivePointer>       active_pointers_;
        std::unordered_map<RenderBox*, Handler>          handlers_;
        std::unordered_map<RenderBox*, TickHandler>      tick_handlers_;
        std::vector<RenderBox*>                          last_hover_path_;
        std::unordered_map<int32_t, RenderBox*>          captured_pointers_;  ///< pointer_id -> capturing box
        std::vector<PointerPosition>                     recent_positions_;
        GestureArenaManager                              arena_;
        PointerSignalResolver                            signal_resolver_;
        ScrollGesture                                    scroll_gesture_;

        bool                                             input_blocked_ = false;
        std::vector<std::pair<DownObserverId, Handler>>  down_observers_;
        DownObserverId                                   next_down_observer_ = 1;

        static std::atomic<PointerDispatcher*> s_active_dispatcher_;
    };

} // namespace systems::leal::campello_widgets
