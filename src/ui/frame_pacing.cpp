#include <campello_widgets/ui/frame_pacing.hpp>

#include <algorithm>

namespace systems::leal::campello_widgets
{
    namespace
    {
        constexpr uint64_t    kWindowNs     = 10'000'000'000ull;  // measured_hz's window
        constexpr std::size_t kMaxPending   = 64;                 // presents never reported
        constexpr std::size_t kSlackFrames  = 31;                 // frames ready early before lowering
        constexpr std::size_t kStepFrames   = 8;                  // the same, right after a lowering
        constexpr uint64_t    kHoldNs       = 60'000'000'000ull;  // a latency found too low isn't tried for this long,
        constexpr uint64_t    kMaxHoldNs    = 16 * kHoldNs;       // doubling up to this while it keeps failing
        constexpr uint32_t    kKeepSlack    = 2;                  // refreshes kept between GPU done and present

        /// Whole periods in `ns`, rounded to the nearest.
        uint64_t periods(uint64_t ns, uint64_t period_ns)
        {
            return period_ns ? (ns + period_ns / 2) / period_ns : 0;
        }
    }

    void PacingMeter::onRefresh(uint64_t vsync_ns, uint64_t period_ns)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!refreshes_.empty() && vsync_ns <= refreshes_.back()) return;
        refreshes_.push_back(vsync_ns);
        while (refreshes_.size() > 2 && refreshes_.back() - refreshes_.front() > kWindowNs)
            refreshes_.pop_front();
        if (refreshes_.size() < 2 || period_ns == 0) return;

        // A least-squares line through the refreshes' times against their
        // numbers (counting the ones that went by without a callback): its
        // slope is the real period, steady to parts per million even when
        // each timestamp jitters.
        const uint64_t t0 = refreshes_.front();
        double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (uint64_t t : refreshes_)
        {
            const double x = double(periods(t - t0, period_ns));
            const double y = double(t - t0);
            n += 1; sx += x; sy += y; sxx += x * x; sxy += x * y;
        }
        const double d = n * sxx - sx * sx;
        if (d <= 0) return;
        const double slope = (n * sxy - sx * sy) / d;
        if (slope > 0) stats_.measured_hz = 1e9 / slope;
    }

    FrameTarget PacingMeter::target(uint64_t next_refresh_ns, uint64_t period_ns, uint64_t refresh) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        FrameTarget t;
        t.link_ns    = next_refresh_ns;
        t.present_ns = next_refresh_ns + uint64_t(latency_) * period_ns;
        t.period_ns  = period_ns;
        t.refresh    = refresh + latency_;
        return t;
    }

    void PacingMeter::expect(uint64_t frame_id, const FrameTarget& target)
    {
        if (frame_id == 0 || target.present_ns == 0) return;
        std::lock_guard<std::mutex> lock(mutex_);
        pending_[frame_id] = target;
        while (pending_.size() > kMaxPending) pending_.erase(pending_.begin());
    }

    void PacingMeter::onPresented(uint64_t frame_id, uint64_t actual_ns, uint64_t gpu_done_ns)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = pending_.find(frame_id);
        if (it == pending_.end()) return;
        const FrameTarget t = it->second;
        pending_.erase(it);
        if (actual_ns == 0)
        {
            ++stats_.dropped;
            return;
        }
        ++stats_.frames;
        const uint64_t p = t.period_ns;
        if (p == 0) return;

        // Late: after the refresh it was drawn for.
        const bool late = actual_ns > t.present_ns + p / 2;
        if (late) ++stats_.late;

        // Repeats: the refreshes between this frame and the one shown before
        // it, beyond the refreshes between the ones they were drawn for.
        if (last_shown_ns_ != 0 && actual_ns > last_shown_ns_ && t.link_ns > last_shown_target_.link_ns)
        {
            const uint64_t shown = periods(actual_ns - last_shown_ns_, p);
            const uint64_t meant = periods(t.link_ns - last_shown_target_.link_ns, p);
            if (shown > meant) stats_.missed += shown - meant;
        }
        last_shown_ns_     = actual_ns;
        last_shown_target_ = t;

        // The latency. Frames are presented at their target, so when they
        // are shown says only that they weren't late: it can't tell that a
        // lower latency would do. So it goes up as soon as a frame is late,
        // and down only on the GPU's word: when every one of the last frames
        // was finished more than kKeepSlack refreshes before its present
        // time, keeping kKeepSlack (macOS's compositor needs one, and a busy
        // frame some more).
        //
        // How far up: to the refreshes that frame took, but no further
        // than what the GPU needed for it plus the slack (or one more, when
        // the latency already is that: a compositor that needs more is
        // learned a refresh at a time). A frame the GPU finished early and
        // the display still held (a window appearing, a display changing
        // mode) says nothing a higher latency would help with, and a stall
        // a second long would otherwise raise it to dozens of refreshes.
        // Where the platform doesn't say when the GPU finished, to the
        // refreshes the frame took.
        if (late)
        {
            const uint64_t after = actual_ns > t.link_ns ? periods(actual_ns - t.link_ns, p) : 0;
            uint64_t raise = after;
            if (gpu_done_ns != 0)
            {
                const uint64_t gpu  = gpu_done_ns > t.link_ns ? (gpu_done_ns - t.link_ns + p - 1) / p : 0;
                const uint64_t need = gpu + kKeepSlack;
                raise = std::min(after, latency_ < need ? need : uint64_t(latency_) + 1);
            }
            // A frame a refresh or two late at a latency it was lowered to:
            // that latency is too low, though the GPU's slack said it would
            // do (the compositor now and then needs one more). Not tried
            // again for a while, or every lowering to it costs a repeated
            // frame. Frames late by more were held by a stall, and say
            // nothing about it; so does a frame late above a floor still
            // held (a busy machine's hiccup: marking each would ratchet the
            // latency up).
            const bool held = actual_ns < floor_until_ns_;
            if (tried_ && after <= uint64_t(latency_) + 2 && !(held && latency_ + 1 > floor_))
            {
                const uint32_t floor = latency_ + 1;
                hold_ns_       = floor == floor_ && hold_ns_ != 0 ? std::min(hold_ns_ * 2, kMaxHoldNs) : kHoldNs;
                floor_         = floor;
                floor_until_ns_ = actual_ns + hold_ns_;
            }
            tried_ = false;
            latency_ = std::max<uint32_t>(latency_, static_cast<uint32_t>(std::min<uint64_t>(raise, 60)));
            slack_.clear();
            lowering_ = false;
        }
        else if (gpu_done_ns != 0)
        {
            const uint64_t early = gpu_done_ns < t.present_ns ? (t.present_ns - gpu_done_ns) / p : 0;
            slack_.push_back(static_cast<uint32_t>(std::min<uint64_t>(early, 60)));
            if (slack_.size() > kSlackFrames) slack_.pop_front();
            // Right after a lowering, a short window decides the next step:
            // a high latency comes down only a frame's refreshes at a time
            // (frames queued for far-off presents hold the window's
            // drawables, so each new frame waits for one and the GPU finishes
            // it about a frame before its present, however high the latency).
            // Once a window says no lower, or a frame comes late, back to the
            // long one.
            const std::size_t window = lowering_ ? kStepFrames : kSlackFrames;
            if (slack_.size() >= window)
            {
                const uint32_t least = *std::min_element(slack_.end() - std::ptrdiff_t(window), slack_.end());
                uint32_t lower = least >= kKeepSlack + 1 ? latency_ - std::min(latency_, least - kKeepSlack) : latency_;
                if (actual_ns < floor_until_ns_) lower = std::max(lower, std::min(floor_, latency_));
                if (lower < latency_)
                {
                    latency_ = lower;
                    slack_.clear();  // a new window at the new latency
                    lowering_ = true;
                    tried_    = true;
                }
                else lowering_ = false;
            }
        }
        stats_.latency_refreshes = latency_;
    }

    PacingStats PacingMeter::stats() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return stats_;
    }

    void PacingMeter::reset()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stats_ = {};
        stats_.latency_refreshes = latency_;
        refreshes_.clear();
        pending_.clear();
        last_shown_ns_     = 0;
        last_shown_target_ = {};
    }

} // namespace systems::leal::campello_widgets
