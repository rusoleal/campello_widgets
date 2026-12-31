#include <campello_widgets/ui/pointer_dispatcher.hpp>
#include <campello_widgets/ui/focus_manager.hpp>
#include <campello_widgets/ui/microtask.hpp>
#include <utility>
#include <unordered_set>
#include <campello_widgets/ui/view.hpp>
#include <campello_widgets/ui/gesture_constants.hpp>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/render_object.hpp>
#include <campello_widgets/ui/thread_checker.hpp>
#include <campello_widgets/widgets/element.hpp>

#include <algorithm>
#include <iostream>
#include <typeinfo>

namespace systems::leal::campello_widgets
{

    std::atomic<PointerDispatcher*> PointerDispatcher::s_active_dispatcher_{nullptr};

    void PointerDispatcher::setActiveDispatcher(PointerDispatcher* dispatcher) noexcept
    {
        s_active_dispatcher_.store(dispatcher, std::memory_order_release);
    }

    namespace
    {
        // The dispatcher currently delivering an event or tick on this
        // thread (see DispatchScope below). Everything that runs inside
        // dispatch (gesture recognizers joining the arena, handlers capturing
        // the pointer, ...) then talks to the window the event came from,
        // without having to be told which one it is.
        thread_local PointerDispatcher* t_dispatching = nullptr;

        struct DispatchScope
        {
            PointerDispatcher* previous;
            explicit DispatchScope(PointerDispatcher* d) : previous(t_dispatching) { t_dispatching = d; }
            ~DispatchScope() { t_dispatching = previous; }
        };
    }

    PointerDispatcher* PointerDispatcher::activeDispatcher() noexcept
    {
        // 1. the dispatcher delivering the current event/tick, 2. the window
        // an explicit View::Scope made current, 3. the process-wide fallback
        // (single-window apps: the primary view's; unit tests: whatever the
        // test installed).
        if (t_dispatching) return t_dispatching;
        if (View* v = View::scoped()) return &v->pointerDispatcher();
        return s_active_dispatcher_.load(std::memory_order_acquire);
    }

    namespace
    {
        // UI-thread only, like RenderObject::s_alive_.
        std::unordered_set<const PointerDispatcher*>& aliveDispatchers()
        {
            static std::unordered_set<const PointerDispatcher*> s;
            return s;
        }
    }

    PointerDispatcher::PointerDispatcher(std::shared_ptr<RenderBox> root)
        : root_(std::move(root))
    {
        aliveDispatchers().insert(this);
    }

    PointerDispatcher::~PointerDispatcher()
    {
        aliveDispatchers().erase(this);
        if (s_active_dispatcher_.load(std::memory_order_acquire) == this)
            s_active_dispatcher_.store(nullptr, std::memory_order_release);
    }

    bool PointerDispatcher::isAlive(const PointerDispatcher* dispatcher) noexcept
    {
        return dispatcher && aliveDispatchers().count(dispatcher) != 0;
    }

    void PointerDispatcher::setRoot(std::shared_ptr<RenderBox> root) noexcept
    {
        std::shared_ptr<RenderBox> old_root = std::exchange(root_, std::move(root));
        const bool old_attached = std::exchange(root_attached_, false);
        active_pointers_.clear();
        captured_pointers_.clear();
        last_hover_path_.clear();
        scroll_gesture_ = {};
        arena_.reset();

        // A root is attach()ed here, since no parent will (see the header).
        if (old_root == root_)
        {
            root_attached_ = old_attached;
            return;
        }
        if (old_root && old_attached && !old_root->parent()) old_root->detach();
        if (root_ && !root_->parent())
        {
            root_->attach();
            root_attached_ = true;
        }
    }

    void PointerDispatcher::addHandler(RenderBox* box, Handler handler)
    {
        handlers_[box] = std::move(handler);
    }

    void PointerDispatcher::removeHandler(RenderBox* box)
    {
        handlers_.erase(box);
    }

    void PointerDispatcher::addTickHandler(RenderBox* box, TickHandler handler)
    {
        tick_handlers_[box] = std::move(handler);
    }

    void PointerDispatcher::removeTickHandler(RenderBox* box)
    {
        tick_handlers_.erase(box);
    }

    bool PointerDispatcher::isBoxAlive(RenderBox* box) noexcept
    {
        return RenderObject::isAlive(box);
    }

    void PointerDispatcher::tick(uint64_t now_ms)
    {
        Element::SyncBuildDeferral defer_builds;  // see handlePointerEvent()
        DispatchScope dispatch_scope(this);
        // Snapshot alive handlers to avoid iterator invalidation if a callback
        // mutates tick_handlers_ (e.g. calls removeTickHandler).
        std::vector<std::pair<RenderBox*, TickHandler>> snapshot;
        snapshot.reserve(tick_handlers_.size());
        for (auto it = tick_handlers_.begin(); it != tick_handlers_.end(); )
        {
            if (!isBoxAlive(it->first))
                it = tick_handlers_.erase(it);
            else
            {
                snapshot.emplace_back(it->first, it->second);
                ++it;
            }
        }
        for (auto& [box, handler] : snapshot)
        {
            if (isBoxAlive(box))
                handler(now_ms);
        }
    }

    void PointerDispatcher::setInputBlocked(bool blocked)
    {
        if (blocked == input_blocked_) return;
        if (blocked)
        {
            scroll_gesture_ = {};
            // Finish what's in progress first: cancel each active pointer
            // (gestures resolve as cancelled) and end hovers with a move far
            // outside the window.
            std::vector<std::pair<int32_t, Offset>> active;
            for (const auto& [id, pointer] : active_pointers_) active.emplace_back(id, pointer.down_position);
            for (const auto& [id, position] : active)
            {
                PointerEvent cancel;
                cancel.kind       = PointerEventKind::cancel;
                cancel.pointer_id = id;
                cancel.position   = position;
                handlePointerEvent(cancel);
            }
            if (!last_hover_path_.empty())
            {
                PointerEvent away;
                away.kind        = PointerEventKind::move;
                away.position    = {-1.0e6f, -1.0e6f};
                away.pressure    = 0.0f;
                away.device_kind = PointerDeviceKind::mouse;
                handlePointerEvent(away);
            }
        }
        input_blocked_ = blocked;
    }

    PointerDispatcher::DownObserverId PointerDispatcher::addPointerDownObserver(Handler observer)
    {
        const DownObserverId id = next_down_observer_++;
        down_observers_.emplace_back(id, std::move(observer));
        return id;
    }

    void PointerDispatcher::removePointerDownObserver(DownObserverId id)
    {
        std::erase_if(down_observers_, [id](const auto& entry) { return entry.first == id; });
    }

    void PointerDispatcher::handlePointerEvent(const PointerEvent& event)
    {
        ThreadChecker::instance().assertOnBoundThread("PointerDispatcher::handlePointerEvent");
        // Microtasks (Future callbacks) run once the whole event is handled:
        // declared before the build deferral, so it ends after it.
        Microtasks::DrainScope drain_microtasks;
        // Rebuilds a handler asks for run after the whole event (a WidgetTester
        // would otherwise rebuild in the middle of it); declared first, so it
        // ends last.
        Element::SyncBuildDeferral defer_builds;
        DispatchScope dispatch_scope(this);

        // Stamp a real dispatch-time timestamp onto every event that didn't
        // already arrive with one -- the single choke point every real and
        // synthetic PointerEvent passes through, so every gesture
        // recognizer/scrollable downstream can read event.timestamp_ms
        // instead of independently calling steady_clock::now() itself (see
        // VelocityTracker's own doc comment for why that mattered). Tests
        // that want deterministic timing set timestamp_ms explicitly before
        // calling this, and that value is respected as-is.
        PointerEvent stamped = event;
        if (stamped.timestamp_ms == 0)
            // When the input happened, if the platform says so (the same clock):
            // moves handled in one go after a slow frame would otherwise look
            // simultaneous, and a flick's speed come out as nothing or absurd.
            stamped.timestamp_ms = stamped.timestamp_ns != 0 ? stamped.timestamp_ns / 1'000'000
                                                             : currentMonotonicMs();

        // A press hides keyboard focus rings (the highlight mode follows the
        // last kind of input, as Flutter's).
        if (stamped.kind == PointerEventKind::down)
            FocusManager::notePointerInteraction();

        if (stamped.kind == PointerEventKind::down && !down_observers_.empty())
        {
            // A copy: an observer may close a window, removing observers.
            const auto observers = down_observers_;
            for (const auto& [id, observer] : observers)
                if (observer) observer(stamped);
        }
        if (input_blocked_) return;

        // Record position for debug visualization
        if (stamped.kind == PointerEventKind::down ||
            stamped.kind == PointerEventKind::move ||
            stamped.kind == PointerEventKind::up)
        {
            recent_positions_.push_back({stamped.position.x, stamped.position.y, 0});
            if (recent_positions_.size() > 16)
                recent_positions_.erase(recent_positions_.begin());
        }

        switch (stamped.kind)
        {
        case PointerEventKind::down:
        {
            // Hit-test and capture the path for this pointer. Each entry's
            // local_position is exact at this instant (fresh hit test).
            HitTestResult result;
            if (root_) root_->hitTest(result, stamped.position);

            dispatch(result.path(), stamped);
            active_pointers_[stamped.pointer_id] = {result.path(), stamped.position};

            // All recognizers in the hit path have had a chance to add()
            // themselves to the arena by now — close it so it can start
            // resolving as soon as one of them claims a win.
            arena_.close(stamped.pointer_id);
            break;
        }

        case PointerEventKind::move:
        {
            auto it = active_pointers_.find(stamped.pointer_id);
            if (it != active_pointers_.end())
            {
                // Captured move — dispatch to the same path as the down event.
                // Prune any boxes that were destroyed since the down event.
                auto& path = it->second.path;
                path.erase(
                    std::remove_if(path.begin(), path.end(),
                        [](const HitTestEntry& e) { return !isBoxAlive(e.target); }),
                    path.end());

                if (path.empty())
                    active_pointers_.erase(it);
                else
                {
                    // The path's local_position was captured at down time; the
                    // box hasn't moved since (only translations occur between
                    // ancestor and descendant), so local delta == global delta.
                    const Offset delta_since_down = stamped.position - it->second.down_position;
                    std::vector<HitTestEntry> adjusted;
                    adjusted.reserve(path.size());
                    for (const auto& entry : path)
                        adjusted.push_back({entry.target, entry.local_position + delta_since_down});

                    dispatch(adjusted, stamped);
                }
            }
            else
            {
                // Hover move — re-hit-test each call.
                HitTestResult result;
                if (root_) root_->hitTest(result, stamped.position);

                std::vector<RenderBox*> new_targets;
                new_targets.reserve(result.path().size());
                for (const auto& entry : result.path())
                    new_targets.push_back(entry.target);

                // Send cancel to boxes that were hovered last time but are no longer.
                std::unordered_set<RenderBox*> new_set(new_targets.begin(), new_targets.end());
                PointerEvent cancel_event = stamped;
                cancel_event.kind = PointerEventKind::cancel;
                auto old_hover = last_hover_path_; // snapshot in case setRoot() is triggered
                for (RenderBox* box : old_hover)
                {
                    if (!isBoxAlive(box))
                        continue;
                    if (new_set.find(box) == new_set.end())
                    {
                        auto hit = handlers_.find(box);
                        if (hit != handlers_.end())
                            hit->second(cancel_event);
                    }
                }

                dispatch(result.path(), stamped);
                last_hover_path_ = std::move(new_targets);
            }
            break;
        }

        case PointerEventKind::up:
        case PointerEventKind::cancel:
        {
            auto it = active_pointers_.find(stamped.pointer_id);
            if (it != active_pointers_.end())
            {
                // Copy the path and erase the entry BEFORE dispatching.
                // A handler (e.g. RenderTextField::onPointerEvent) may call
                // releasePointer() which mutates active_pointers_, invalidating
                // the iterator we are about to erase.
                auto path = it->second.path;
                const Offset delta_since_down = stamped.position - it->second.down_position;
                active_pointers_.erase(it);
                // Who holds the pointer now: it gets the up; it may release
                // the capture while handling it.
                RenderBox* capturer = nullptr;
                if (auto c = captured_pointers_.find(stamped.pointer_id); c != captured_pointers_.end())
                    capturer = c->second;

                path.erase(
                    std::remove_if(path.begin(), path.end(),
                        [](const HitTestEntry& e) { return !isBoxAlive(e.target); }),
                    path.end());

                if (!path.empty())
                {
                    std::vector<HitTestEntry> adjusted;
                    adjusted.reserve(path.size());
                    for (const auto& entry : path)
                        adjusted.push_back({entry.target, entry.local_position + delta_since_down});

                    dispatch(adjusted, stamped);

                    // A box that captured the pointer while the down was
                    // still going up the path (a TextField) left the boxes
                    // above it with a down and no end: a scroll view then
                    // thought the button was still held and panned on hover.
                    // Every box that saw the down gets a cancel instead.
                    if (capturer)
                    {
                        PointerEvent cancel_event = stamped;
                        cancel_event.kind = PointerEventKind::cancel;
                        for (const auto& entry : adjusted)
                        {
                            if (entry.target == capturer || !isBoxAlive(entry.target))
                                continue;
                            auto handler = handlers_.find(entry.target);
                            if (handler == handlers_.end())
                                continue;
                            PointerEvent local_event = cancel_event;
                            local_event.local_position = entry.local_position;
                            // A copy: a handler may remove handlers.
                            auto call = handler->second;
                            call(local_event);
                        }
                    }
                }
            }

            // The pointer is no longer tracked (lifted/cancelled) — if
            // nobody explicitly resolved the arena, the first member added
            // wins by default.
            arena_.sweep(stamped.pointer_id);
            break;
        }

        case PointerEventKind::scroll:
            dispatchScroll(stamped);
            break;

        case PointerEventKind::pinch:
        {
            // Pinch signals are not captured — re-hit-test each time.
            HitTestResult result;
            if (root_) root_->hitTest(result, stamped.position);

            dispatch(result.path(), stamped);
            signal_resolver_.resolve();
            break;
        }
        }
    }

    void PointerDispatcher::dispatchScroll(const PointerEvent& event)
    {
        ScrollGesture& g = scroll_gesture_;
        const ScrollPhase phase = event.scroll_phase;
        const bool phased   = phase != ScrollPhase::none && phase != ScrollPhase::direct;
        const bool lost     = std::any_of(g.scrollables.begin(), g.scrollables.end(),
                                          [](RenderBox* b) { return !isBoxAlive(b); });
        // What was scrolling is gone (its page closed, say): fingers still
        // moving take what is there now, a leftover glide ends with it.
        if (g.active && lost && phased && phase != ScrollPhase::began && phase != ScrollPhase::update)
        {
            g.last_ms = event.timestamp_ms;
            return;
        }
        const bool paused = !phased && event.timestamp_ms > g.last_ms + kScrollGestureGapMs;
        if (!g.active || phase == ScrollPhase::began || g.phased != phased || paused || lost)
        {
            HitTestResult result;
            if (root_) root_->hitTest(result, event.position);
            g.path     = result.path();
            g.position = event.position;
            g.phased   = phased;
            g.active   = true;
            g.scrollables.clear();
        }
        g.last_ms = event.timestamp_ms;

        // The boxes of the path stay where they are relative to each other:
        // the local positions move as the global one does (as for a move).
        const Offset moved = event.position - g.position;
        std::vector<HitTestEntry> path;
        path.reserve(g.path.size());
        for (const auto& entry : g.path)
            if (isBoxAlive(entry.target))
                path.push_back({entry.target, entry.local_position + moved});

        // dispatch() calls every handler in the path, but a scroll signal
        // should only be acted on once — see PointerSignalResolver's doc for
        // why (nested scrollables with different axes would otherwise both
        // react to the same event). Each scrollable's handler registers a
        // candidate instead of applying its delta directly; resolve() here
        // runs only the first (innermost) one.
        dispatch(path, event);
        signal_resolver_.resolve();
    }

    void PointerDispatcher::dispatch(
        const std::vector<HitTestEntry>& path, const PointerEvent& event)
    {
        // Check if this pointer is captured by a specific box
        auto capture_it = captured_pointers_.find(event.pointer_id);
        if (capture_it != captured_pointers_.end())
        {
            // Only dispatch to the capturing box
            RenderBox* capturing_box = capture_it->second;
            if (!isBoxAlive(capturing_box))
            {
                captured_pointers_.erase(capture_it);
                return;
            }
            auto handler_it = handlers_.find(capturing_box);
            if (handler_it != handlers_.end())
            {
                PointerEvent local_event = event;
                for (const auto& entry : path)
                {
                    if (entry.target == capturing_box)
                    {
                        local_event.local_position = entry.local_position;
                        break;
                    }
                }
                handler_it->second(local_event);
            }
            return;
        }

        // Normal dispatch to all handlers in path
        for (const auto& entry : path)
        {
            if (!isBoxAlive(entry.target))
                continue;
            auto it = handlers_.find(entry.target);
            if (it != handlers_.end())
            {
                PointerEvent local_event = event;
                local_event.local_position = entry.local_position;
                const int registered = signal_resolver_.registered();
                RenderBox* const target = entry.target;
                it->second(local_event);
                if (event.kind == PointerEventKind::scroll && signal_resolver_.registered() > registered)
                {
                    auto& s = scroll_gesture_.scrollables;
                    if (std::find(s.begin(), s.end(), target) == s.end()) s.push_back(target);
                }
            }
        }
    }

    void PointerDispatcher::capturePointer(int32_t pointer_id, RenderBox* box)
    {
        if (box)
            captured_pointers_[pointer_id] = box;
    }

    void PointerDispatcher::releasePointer(int32_t pointer_id)
    {
        captured_pointers_.erase(pointer_id);
    }

    bool PointerDispatcher::isPointerCaptured(int32_t pointer_id) const
    {
        auto it = captured_pointers_.find(pointer_id);
        if (it == captured_pointers_.end())
            return false;
        return isBoxAlive(it->second);
    }

    RenderBox* PointerDispatcher::getCapturingBox(int32_t pointer_id) const
    {
        auto it = captured_pointers_.find(pointer_id);
        if (it != captured_pointers_.end() && isBoxAlive(it->second))
            return it->second;
        return nullptr;
    }

} // namespace systems::leal::campello_widgets
