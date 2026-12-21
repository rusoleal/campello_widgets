#include <campello_widgets/ui/frame_pacing.hpp>

#include <algorithm>
#include <vector>

namespace systems::leal::campello_widgets
{
    namespace
    {
        constexpr uint64_t    kWindowNs     = 10'000'000'000ull;  // measured_hz's window
        constexpr std::size_t kMaxPending   = 64;                 // presents never reported
        constexpr std::size_t kLatencyFrames = 31;                // the latency's median over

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

    void PacingMeter::onPresented(uint64_t frame_id, uint64_t actual_ns)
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
        if (actual_ns > t.present_ns + p / 2) ++stats_.late;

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

        // The latency: how many refreshes after the link's next one frames
        // reach the display, from the slow end of the last frames (their
        // 90th percentile). Frames are presented at their target, so ones
        // that could have been faster wait for it, and few come late.
        const uint64_t after = actual_ns > t.link_ns ? periods(actual_ns - t.link_ns, p) : 0;
        latencies_.push_back(static_cast<uint32_t>(std::min<uint64_t>(after, 60)));
        while (latencies_.size() > kLatencyFrames) latencies_.pop_front();
        std::vector<uint32_t> sorted(latencies_.begin(), latencies_.end());
        const std::size_t k = (sorted.size() * 9) / 10;
        std::nth_element(sorted.begin(), sorted.begin() + k, sorted.end());
        latency_                 = sorted[k];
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
