#include <campello_widgets/ui/animation_controller.hpp>
#include <campello_widgets/ui/ticker.hpp>
#include <campello_widgets/ui/thread_checker.hpp>

#include <algorithm>
#include <cmath>

namespace systems::leal::campello_widgets
{

    AnimationController::AnimationController(double duration_ms,
                                             double lower,
                                             double upper)
        : duration_ms_(duration_ms)
        , lower_(lower)
        , upper_(upper)
        , value_(lower)
    {
    }

    AnimationController::~AnimationController()
    {
        stopTicker();
    }

    // ------------------------------------------------------------------
    // State
    // ------------------------------------------------------------------

    bool AnimationController::isAnimating() const noexcept
    {
        return status_ == AnimationStatus::forward ||
               status_ == AnimationStatus::reverse;
    }

    double AnimationController::normalizedValue() const noexcept
    {
        const double range = upper_ - lower_;
        if (range == 0.0) return 0.0;
        return (value_ - lower_) / range;
    }

    // ------------------------------------------------------------------
    // Control
    // ------------------------------------------------------------------

    void AnimationController::forward(double from)
    {
        ThreadChecker::instance().assertOnBoundThread("AnimationController::forward");
        if (from >= 0.0)
            value_ = std::clamp(from, lower_, upper_);

        went_forward_ = true;
        last_tick_ms_ = 0; // reset so next tick establishes baseline
        startTicker();
        setStatus(AnimationStatus::forward);
        notifyListeners();
    }

    void AnimationController::reverse(double from)
    {
        ThreadChecker::instance().assertOnBoundThread("AnimationController::reverse");
        if (from >= 0.0)
            value_ = std::clamp(from, lower_, upper_);

        went_forward_ = false;
        last_tick_ms_ = 0;
        startTicker();
        setStatus(AnimationStatus::reverse);
        notifyListeners();
    }

    void AnimationController::stop()
    {
        ThreadChecker::instance().assertOnBoundThread("AnimationController::stop");
        if (isAnimating())
        {
            setStatus((value_ >= upper_) ? AnimationStatus::completed
                                         : AnimationStatus::dismissed);
        }
        stopTicker();
    }

    void AnimationController::reset()
    {
        stopTicker();
        value_ = lower_;
        setStatus(AnimationStatus::dismissed);
        notifyListeners();
    }

    void AnimationController::setValue(double v)
    {
        ThreadChecker::instance().assertOnBoundThread("AnimationController::setValue");
        stopTicker();
        value_ = std::clamp(v, lower_, upper_);
        if (value_ <= lower_)      setStatus(AnimationStatus::dismissed);
        else if (value_ >= upper_) setStatus(AnimationStatus::completed);
        else setStatus(went_forward_ ? AnimationStatus::forward : AnimationStatus::reverse);
        notifyListeners();
    }

    uint64_t AnimationController::addStatusListener(std::function<void(AnimationStatus)> fn)
    {
        const uint64_t id = next_listener_id_++;
        status_listeners_.emplace_back(id, std::move(fn));
        return id;
    }

    void AnimationController::removeStatusListener(uint64_t id)
    {
        status_listeners_.erase(
            std::remove_if(status_listeners_.begin(), status_listeners_.end(),
                           [id](const auto& p) { return p.first == id; }),
            status_listeners_.end());
    }

    void AnimationController::setStatus(AnimationStatus status)
    {
        if (status_ == status) return;
        status_ = status;
        fireStatusListeners();
    }

    void AnimationController::fireStatusListeners()
    {
        const AnimationStatus status = status_;
        // As notifyListeners(): a snapshot, re-checked against the live list.
        auto snapshot = status_listeners_;
        for (auto& [id, fn] : snapshot)
        {
            const bool still_registered = std::any_of(status_listeners_.begin(), status_listeners_.end(),
                [id](const auto& p) { return p.first == id; });
            if (still_registered) fn(status);
        }
    }

    // ------------------------------------------------------------------
    // Listeners
    // ------------------------------------------------------------------

    uint64_t AnimationController::addListener(std::function<void()> fn)
    {
        const uint64_t id = next_listener_id_++;
        listeners_.emplace_back(id, std::move(fn));
        return id;
    }

    void AnimationController::removeListener(uint64_t id)
    {
        listeners_.erase(
            std::remove_if(listeners_.begin(), listeners_.end(),
                           [id](const auto& p) { return p.first == id; }),
            listeners_.end());
    }

    // ------------------------------------------------------------------
    // Private
    // ------------------------------------------------------------------

    void AnimationController::onTick(uint64_t now_ms)
    {
        if (last_tick_ms_ == 0)
        {
            last_tick_ms_ = now_ms;
            return; // first tick: establish baseline, don't advance yet
        }

        const AnimationStatus status_before_tick = status_;
        const double dt    = static_cast<double>(now_ms - last_tick_ms_);
        last_tick_ms_       = now_ms;
        const double range  = upper_ - lower_;
        const double run_ms = (status_ == AnimationStatus::reverse) ? reverseDuration() : duration_ms_;
        const double step   = (run_ms > 0.0) ? (dt / run_ms * range) : range;

        if (status_ == AnimationStatus::forward)
        {
            value_ = std::min(upper_, value_ + step);
            if (value_ >= upper_)
            {
                value_  = upper_;
                status_ = AnimationStatus::completed;
                stopTicker();
            }
        }
        else if (status_ == AnimationStatus::reverse)
        {
            value_ = std::max(lower_, value_ - step);
            if (value_ <= lower_)
            {
                value_  = lower_;
                status_ = AnimationStatus::dismissed;
                stopTicker();
            }
        }

        // As Flutter's: the status is already set, value listeners run first,
        // then status listeners.
        const AnimationStatus before = status_before_tick;
        notifyListeners();
        if (status_ != before) fireStatusListeners();
    }

    void AnimationController::startTicker()
    {
        if (ticker_id_ != 0) return; // already subscribed

        auto* scheduler = TickerScheduler::active();
        if (!scheduler) return;

        ticker_id_ = scheduler->subscribe(
            [this](uint64_t now_ms) { onTick(now_ms); });
    }

    void AnimationController::stopTicker()
    {
        if (ticker_id_ == 0) return;

        auto* scheduler = TickerScheduler::active();
        if (scheduler) scheduler->unsubscribe(ticker_id_);
        ticker_id_    = 0;
        last_tick_ms_ = 0;
    }

    void AnimationController::notifyListeners()
    {
        if (notifying_) return;
        notifying_ = true;
        // Snapshot so listeners can safely remove themselves (or others)
        // during notification without invalidating this loop's iteration.
        // That alone isn't sufficient, though: StatefulElement::setState()
        // rebuilds synchronously, so an EARLIER listener in this same batch
        // (e.g. NavigatorState's own, which prunes a just-finished pop
        // transition's route entry on every setState()) can synchronously
        // unmount a widget whose State is a LATER, not-yet-invoked listener
        // in this snapshot (e.g. that route's SlideTransitionState) — its
        // dispose() correctly calls removeListener() before being destroyed,
        // but the snapshot still holds a copy of its now-dangling captured
        // `this`. Re-check membership in the *live* list right before
        // invoking each snapshot entry, so a listener removed mid-batch by
        // an earlier one's cascade is skipped instead of invoked through
        // freed state.
        auto snapshot = listeners_;
        for (auto& [id, fn] : snapshot)
        {
            const bool still_registered = std::any_of(listeners_.begin(), listeners_.end(),
                [id](const auto& p) { return p.first == id; });
            if (still_registered) fn();
        }
        notifying_ = false;
    }

} // namespace systems::leal::campello_widgets
