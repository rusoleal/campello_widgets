#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <mutex>

namespace systems::leal::campello_widgets
{
    /**
     * @brief The refresh a paced window's frame is drawn for (see
     * WindowOptions::refresh_paced and View::frameTarget()).
     *
     * Times are std::chrono::steady_clock nanoseconds.
     */
    struct FrameTarget
    {
        /// When the frame being built will reach the display: the display
        /// link's next refresh plus the refreshes frames take to get there
        /// (PacingStats::latency_refreshes). 0 outside a paced frame.
        uint64_t present_ns = 0;
        /// That refresh's number, counted from the window becoming paced
        /// (with gaps where refreshes went by without a frame).
        uint64_t refresh = 0;
        /// present_ns minus the learned latency: the display link's next
        /// refresh when the frame was started.
        uint64_t link_ns = 0;
        /// The display's refresh period: what the next present_ns is ahead.
        uint64_t period_ns = 0;

        bool operator==(const FrameTarget&) const = default;
    };

    /// How well a paced window's frames kept to the display's refreshes
    /// (View::pacingStats()).
    struct PacingStats
    {
        /// Paced frames that reached the display.
        uint64_t frames = 0;
        /// Refreshes that showed a frame again when a new one was meant for
        /// them (the frame after it came a refresh or more late): judder.
        uint64_t missed = 0;
        /// Frames that reached the display after the refresh they were
        /// drawn for (FrameTarget::present_ns).
        uint64_t late = 0;
        /// Frames that never reached the display (a later one replaced it).
        uint64_t dropped = 0;
        /// How many refreshes after the display link's next one frames are
        /// presented (FrameTarget::present_ns): the compositor's pipeline
        /// plus the time to build and draw a frame. Raised at once when a
        /// frame comes late: to the refreshes it took, or, when the GPU
        /// finished it in time and the display held it (a mode change, a
        /// window appearing), only to what the GPU needs plus two of slack,
        /// or by one. Lowered when the GPU finished every recent frame
        /// three refreshes or more before its present time (where the
        /// platform says when, macOS), keeping two of slack, but not back
        /// to a latency that was just lowered to and then had a frame a
        /// refresh or two late: not for a minute, then two, four... up to
        /// 16 while it keeps failing. One such floor at a time: frames late
        /// above it are a busy machine's hiccups, not a reason for another.
        uint32_t latency_refreshes = 0;
        /// The display's real refresh rate over the last 10 seconds of
        /// refreshes (0 until two have been seen). Two displays at "24 Hz"
        /// differ by parts per million; this shows by how much.
        double measured_hz = 0.0;
    };

    /**
     * @brief Counts a paced window's frames, missed refreshes and the
     * display's real rate, and learns how many refreshes frames take to
     * reach the display. Thread-safe: refreshes come from the UI thread,
     * presents from the raster thread.
     */
    class PacingMeter
    {
    public:
        /// A refresh went by at `vsync_ns` (the display's refresh
        /// timestamps, not a timer): for measured_hz.
        void onRefresh(uint64_t vsync_ns, uint64_t period_ns);

        /// The target for a frame built for the display link's next refresh
        /// at `next_refresh_ns`: that refresh plus the learned latency.
        FrameTarget target(uint64_t next_refresh_ns, uint64_t period_ns, uint64_t refresh) const;

        /// Frame `frame_id` was submitted for `target`.
        void expect(uint64_t frame_id, const FrameTarget& target);
        /// Frame `frame_id` reached the display at `actual_ns` (0: never
        /// shown); the GPU finished it at `gpu_done_ns` (0: unknown).
        /// Frames never expect()ed are ignored.
        void onPresented(uint64_t frame_id, uint64_t actual_ns, uint64_t gpu_done_ns = 0);

        PacingStats stats() const;
        /// Clears the counts (the learned latency stays).
        void        reset();

    private:
        mutable std::mutex              mutex_;
        PacingStats                     stats_;
        std::deque<uint64_t>            refreshes_;  // the last 10 s of vsync times
        std::map<uint64_t, FrameTarget> pending_;    // by frame id
        std::deque<uint32_t>            slack_;      // the last frames' whole refreshes ready early
        uint32_t                        latency_ = 0;
        bool                            lowering_ = false;  // lowered at the last window
        bool                            tried_    = false;  // latency_ came from a lowering, no late frame since
        uint32_t                        floor_    = 0;      // the lowest latency to lower to, until floor_until_ns_
        uint64_t                        floor_until_ns_ = 0;
        uint64_t                        hold_ns_  = 0;      // how long floor_ was last held
        FrameTarget                     last_shown_target_;
        uint64_t                        last_shown_ns_ = 0;
    };

} // namespace systems::leal::campello_widgets
