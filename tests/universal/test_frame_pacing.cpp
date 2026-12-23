// Refresh-paced windows (CAMERA_SYNC_PROPOSAL.md, items 2 and 4): the
// pacing meter, the View's paced frames, and WindowController's forwarding.
// A real paced window: tests/platform/test_displays.mm.

#include <algorithm>
#include <gtest/gtest.h>
#include <campello_widgets/ui/frame_pacing.hpp>
#include <campello_widgets/ui/platform_windowing.hpp>
#include <campello_widgets/ui/view.hpp>
#include <campello_widgets/widgets/window.hpp>

namespace cw = systems::leal::campello_widgets;

namespace
{
    constexpr uint64_t kMs     = 1'000'000;
    constexpr uint64_t kPeriod = 41'666'667;  // 24 Hz
}

TEST(FramePacing, MeasuresTheDisplaysRateFromItsRefreshes)
{
    cw::PacingMeter meter;
    EXPECT_EQ(meter.stats().measured_hz, 0.0);
    // 24 Hz running 100 ppm fast.
    const double period = 1e9 / (24.0 * 1.0001);
    for (int i = 0; i < 240; ++i) meter.onRefresh(1'000 * kMs + uint64_t(i * period), kPeriod);
    EXPECT_NEAR(meter.stats().measured_hz, 24.0024, 0.0005);
}

TEST(FramePacing, RefreshesWithNoCallbackStillCountInTheRate)
{
    cw::PacingMeter meter;
    uint64_t t = 1'000 * kMs;
    meter.onRefresh(t, kPeriod);
    meter.onRefresh(t += kPeriod, kPeriod);
    meter.onRefresh(t += 3 * kPeriod, kPeriod);  // two went by without a callback
    EXPECT_NEAR(meter.stats().measured_hz, 24.0, 0.001);
    // Out of order or repeated: ignored.
    meter.onRefresh(t, kPeriod);
    meter.onRefresh(t - kPeriod, kPeriod);
    EXPECT_NEAR(meter.stats().measured_hz, 24.0, 0.001);
}

namespace
{
    /// Frames drawn for consecutive refreshes from `first`, each shown at
    /// `shown[i]` (0: never), through `meter`.
    void run(cw::PacingMeter& meter, uint64_t first_id, uint64_t link0, const std::vector<int64_t>& shown_after)
    {
        for (std::size_t i = 0; i < shown_after.size(); ++i)
        {
            const uint64_t link = link0 + i * kPeriod;
            const auto target   = meter.target(link, kPeriod, i);
            meter.expect(first_id + i, target);
            meter.onPresented(first_id + i, shown_after[i] < 0 ? 0 : link + uint64_t(shown_after[i]));
        }
    }
}

TEST(FramePacing, LearnsHowManyRefreshesFramesTakeToBeShown)
{
    cw::PacingMeter meter;
    const auto first = meter.target(1'000 * kMs, kPeriod, 0);
    EXPECT_EQ(first.present_ns, 1'000 * kMs);  // nothing learned yet
    EXPECT_EQ(first.link_ns, 1'000 * kMs);

    // Every frame shows 3 refreshes after the link's next one (a
    // compositor), with a little jitter.
    std::vector<int64_t> after;
    for (int i = 0; i < 40; ++i) after.push_back(3 * int64_t(kPeriod) + (i % 3) * int64_t(kMs));
    run(meter, 1, 1'000 * kMs, after);
    EXPECT_EQ(meter.stats().latency_refreshes, 3u);
    const auto t = meter.target(5'000 * kMs, kPeriod, 100);
    EXPECT_EQ(t.link_ns, 5'000 * kMs);
    EXPECT_EQ(t.present_ns, 5'000 * kMs + 3 * kPeriod);
    EXPECT_EQ(t.refresh, 103u);

    // Once learned, frames are on time and none repeats.
    meter.reset();
    EXPECT_EQ(meter.stats().latency_refreshes, 3u);  // kept
    run(meter, 100, 6'000 * kMs, after);
    EXPECT_EQ(meter.stats().frames, 40u);
    EXPECT_EQ(meter.stats().late, 0u);
    EXPECT_EQ(meter.stats().missed, 0u);
    EXPECT_EQ(meter.stats().dropped, 0u);
}

namespace
{
    /// `n` frames for consecutive refreshes from `link0`, each finished by
    /// the GPU `ready` after its link refresh and shown at its target (on
    /// time), or `ready` plus a refresh when that's past its target.
    uint64_t runReady(cw::PacingMeter& meter, uint64_t first_id, uint64_t link0, int n, uint64_t ready)
    {
        for (int i = 0; i < n; ++i)
        {
            const uint64_t link = link0 + uint64_t(i) * kPeriod;
            const auto target   = meter.target(link, kPeriod, uint64_t(i));
            meter.expect(first_id + uint64_t(i), target);
            const uint64_t done  = link + ready;
            const uint64_t shown = std::max(target.present_ns, done + kPeriod);
            meter.onPresented(first_id + uint64_t(i), shown, done);
        }
        return first_id + uint64_t(n);
    }
}

TEST(FramePacing, ALateFrameRaisesTheLatencyAtOnceAndTheGpusSlackLowersIt)
{
    cw::PacingMeter meter;
    // A slow start (shaders compiling): one frame shown 9 refreshes late.
    meter.expect(1, meter.target(1'000 * kMs, kPeriod, 0));
    meter.onPresented(1, 1'000 * kMs + 9 * kPeriod, 1'000 * kMs + 8 * kPeriod);
    EXPECT_EQ(meter.stats().latency_refreshes, 9u);
    EXPECT_EQ(meter.stats().late, 1u);

    // Then every frame is finished half a refresh after its link refresh:
    // 8 refreshes early for a present 9 after. A window of them, and the
    // latency comes down, keeping two refreshes of slack.
    uint64_t id = runReady(meter, 2, 2'000 * kMs, 30, kPeriod / 2);
    EXPECT_EQ(meter.stats().latency_refreshes, 9u) << "not before a full window";
    id = runReady(meter, id, 4'000 * kMs, 1, kPeriod / 2);
    EXPECT_EQ(meter.stats().latency_refreshes, 3u);
    // There it stays: frames ready two refreshes early are on time.
    id = runReady(meter, id, 5'000 * kMs, 100, kPeriod / 2);
    EXPECT_EQ(meter.stats().latency_refreshes, 3u);
    EXPECT_EQ(meter.stats().late, 1u) << "none late on the way down";

    // Heavier frames (ready 2.6 refreshes after the link): late at 3, so
    // up to 4 at once, and back down only when they're light again.
    id = runReady(meter, id, 10'000 * kMs, 40, 13 * kPeriod / 5);
    EXPECT_EQ(meter.stats().latency_refreshes, 4u);
    EXPECT_EQ(meter.stats().late, 2u) << "one late frame, then on time";
}

TEST(FramePacing, ADisplayHoldingFramesTheGpuFinishedInTimeRaisesTheLatencyLittle)
{
    cw::PacingMeter meter;
    // A display changing mode holds every frame for a second (144 of its
    // refreshes), though the GPU finished each half a refresh after its
    // link refresh: up to what the GPU needs plus two of slack, then a
    // refresh a frame, not to the 144 the stall took.
    for (uint64_t i = 0; i < 6; ++i)
    {
        const uint64_t link = 1'000 * kMs + i * kPeriod;
        meter.expect(i + 1, meter.target(link, kPeriod, i));
        meter.onPresented(i + 1, 1'000 * kMs + 144 * kPeriod, link + kPeriod / 2);
    }
    EXPECT_EQ(meter.stats().late, 6u);
    EXPECT_EQ(meter.stats().latency_refreshes, 8u) << "3, then one more for each of the other five";

    // Then frames are on time again, and a window of them brings it back.
    uint64_t id = runReady(meter, 10, 3'000 * kMs, 31, kPeriod / 2);
    EXPECT_EQ(meter.stats().latency_refreshes, 3u);
    id = runReady(meter, id, 5'000 * kMs, 100, kPeriod / 2);
    EXPECT_EQ(meter.stats().late, 6u);
}

TEST(FramePacing, AHighLatencyComesDownInQuickStepsWhenFramesWaitForDrawables)
{
    cw::PacingMeter meter;
    // A start-up stall left the latency at 26 refreshes. A frame every 6
    // refreshes (24 fps at 144 Hz) queued that far ahead holds the
    // drawables, so the GPU finishes each one 6 refreshes before its
    // present (or half a refresh after its link refresh, when it needn't
    // wait): the slack says only "4 lower" at each window.
    meter.expect(1, meter.target(1'000 * kMs, kPeriod, 0));
    meter.onPresented(1, 1'000 * kMs + 26 * kPeriod);
    ASSERT_EQ(meter.stats().latency_refreshes, 26u);

    uint64_t id   = 2;
    uint64_t link = 2'000 * kMs;
    auto frames   = [&](int n) {
        for (int i = 0; i < n; ++i, ++id, link += 6 * kPeriod)
        {
            const auto t        = meter.target(link, kPeriod, id);
            const uint64_t done = std::max(link + kPeriod / 2, t.present_ns - 6 * kPeriod);
            meter.expect(id, t);
            meter.onPresented(id, t.present_ns, done);
        }
    };
    frames(31);
    EXPECT_EQ(meter.stats().latency_refreshes, 22u) << "a full window first";
    frames(8);
    EXPECT_EQ(meter.stats().latency_refreshes, 18u) << "then short ones while it comes down";
    frames(8 * 4);
    EXPECT_EQ(meter.stats().latency_refreshes, 3u);
    frames(200);
    EXPECT_EQ(meter.stats().latency_refreshes, 3u) << "and there it stays";
    EXPECT_EQ(meter.stats().late, 1u);
}

TEST(FramePacing, ALatencyThatWasJustTooLowIsNotTriedAgainForAWhile)
{
    cw::PacingMeter meter;
    // The GPU finishes every frame half a refresh after its link refresh, so
    // its slack says 3 refreshes will do; but at 3 the compositor shows
    // every 40th frame a refresh late. A frame each refresh, for 10 minutes.
    meter.expect(1, meter.target(1'000 * kMs, kPeriod, 0));
    meter.onPresented(1, 1'000 * kMs + 4 * kPeriod, 1'000 * kMs + 3 * kPeriod / 2);  // a heavier first frame
    ASSERT_EQ(meter.stats().latency_refreshes, 4u);

    uint64_t id = 2, link = 2'000 * kMs;
    int at3 = 0;
    std::vector<uint32_t> latency;  // each minute
    for (int frame = 0; frame < 24 * 600; ++frame, ++id, link += kPeriod)
    {
        const auto t = meter.target(link, kPeriod, id);
        const bool slow = meter.stats().latency_refreshes == 3 && ++at3 % 40 == 0;
        meter.expect(id, t);
        meter.onPresented(id, t.present_ns + (slow ? kPeriod : 0), link + kPeriod / 2);
        if (frame % (24 * 60) == 24 * 60 - 1) latency.push_back(meter.stats().latency_refreshes);
    }
    // Lowered to 3, late there once: 4 for a minute, then 3 tried again and
    // late again, held for 2, then 4 minutes. Without the hold: a late frame
    // every couple of seconds, about 200 in 10 minutes.
    EXPECT_EQ(meter.stats().late, 1u + 4u) << "the first, then one at each try";
    EXPECT_EQ(meter.stats().latency_refreshes, 4u);
    EXPECT_EQ(std::count(latency.begin(), latency.end(), 4u), 10) << "4 at every minute's end";

    // A stall (a frame held 40 refreshes) marks nothing: once it passes the
    // latency comes down again as far as the hold allows.
    meter.expect(id, meter.target(link, kPeriod, id));
    meter.onPresented(id, link + 40 * kPeriod, link + kPeriod / 2);
    ++id; link += kPeriod;
    for (int frame = 0; frame < 200; ++frame, ++id, link += kPeriod)
    {
        const auto t = meter.target(link, kPeriod, id);
        meter.expect(id, t);
        meter.onPresented(id, t.present_ns, link + kPeriod / 2);
    }
    EXPECT_EQ(meter.stats().latency_refreshes, 4u) << "raised to 5 by the stall, then back to 4 but not 3: the hold stands";
}

TEST(FramePacing, HiccupsAboveAHeldLatencyDontRatchetItUp)
{
    cw::PacingMeter meter;
    // 3 was found too low: 4 is held. Then a busy machine makes every 50th
    // frame a refresh late, whatever the latency.
    meter.expect(1, meter.target(1'000 * kMs, kPeriod, 0));
    meter.onPresented(1, 1'000 * kMs + 4 * kPeriod, 1'000 * kMs + 3 * kPeriod / 2);
    uint64_t id = 2, link = 2'000 * kMs;
    auto frames = [&](int n, int every) {
        for (int i = 0; i < n; ++i, ++id, link += kPeriod)
        {
            const auto t = meter.target(link, kPeriod, id);
            meter.expect(id, t);
            meter.onPresented(id, t.present_ns + (id % every == 0 ? kPeriod : 0), link + kPeriod / 2);
        }
    };
    frames(31 + 39, 1'000'000);  // lowered to 3...
    frames(1, 1);                // ...and late there
    ASSERT_EQ(meter.stats().latency_refreshes, 4u);

    uint32_t most = 0;
    for (int i = 0; i < 24 * 50; ++i)  // 50 s, within the hold
    {
        frames(1, 50);
        most = std::max(most, meter.stats().latency_refreshes);
    }
    EXPECT_LE(most, 5u) << "up a refresh at a hiccup, and back";
    frames(40, 1'000'000);
    EXPECT_EQ(meter.stats().latency_refreshes, 4u) << "back at the held 4: no floor set above it";
}

TEST(FramePacing, WithoutTheGpusTimesTheLatencyOnlyRises)
{
    cw::PacingMeter meter;
    meter.expect(1, meter.target(1'000 * kMs, kPeriod, 0));
    meter.onPresented(1, 1'000 * kMs + 5 * kPeriod);
    EXPECT_EQ(meter.stats().latency_refreshes, 5u);
    // On time ever after, but nothing says how early they could have been.
    std::vector<int64_t> after(60, 5 * int64_t(kPeriod));
    run(meter, 2, 2'000 * kMs, after);
    EXPECT_EQ(meter.stats().latency_refreshes, 5u);
}

TEST(FramePacing, FramesLateOrNeverShown)
{
    cw::PacingMeter meter;
    const int64_t P = int64_t(kPeriod);
    // Frames 1 and 2 on time (latency 0), frame 3 a refresh late, frame 4
    // never shown, frames 5 and 6 on time.
    run(meter, 1, 1'000 * kMs, {2 * int64_t(kMs), 0, P, -1, 0, 0});
    const auto s = meter.stats();
    EXPECT_EQ(s.frames, 5u);
    EXPECT_EQ(s.dropped, 1u);
    EXPECT_EQ(s.late, 1u);
    // Frame 3 came a refresh late, so refresh 3 showed frame 2 again: one
    // repeat. Frame 3 then took refresh 4, frame 4's, which is why frame 4
    // was never shown (dropped, not a repeat).
    EXPECT_EQ(s.missed, 1u);

    meter.onPresented(99, 1'000 * kMs);  // never expected: ignored
    meter.onPresented(1, 1'000 * kMs);   // reported twice: ignored
    EXPECT_EQ(meter.stats().frames, 5u);

    meter.reset();
    EXPECT_EQ(meter.stats().frames, 0u);
    EXPECT_EQ(meter.stats().missed, 0u);
}

TEST(FramePacing, RefreshesLeftWithoutAFrameOnPurposeAreNotMissed)
{
    cw::PacingMeter meter;
    // Frames for refreshes 0 and 3 only (nothing changed in between): each
    // shown on its refresh.
    const uint64_t link0 = 1'000 * kMs;
    meter.expect(1, meter.target(link0, kPeriod, 0));
    meter.onPresented(1, link0);
    meter.expect(2, meter.target(link0 + 3 * kPeriod, kPeriod, 3));
    meter.onPresented(2, link0 + 3 * kPeriod);
    EXPECT_EQ(meter.stats().missed, 0u);
    EXPECT_EQ(meter.stats().frames, 2u);
}

TEST(FramePacing, UnpacedFramesAreNotExpected)
{
    cw::PacingMeter meter;
    meter.expect(1, cw::FrameTarget{});  // no target
    meter.expect(0, meter.target(1'000 * kMs, kPeriod, 0));  // no frame id
    meter.onPresented(1, 1'000 * kMs);
    meter.onPresented(0, 1'000 * kMs);
    EXPECT_EQ(meter.stats().frames, 0u);
}

TEST(FramePacing, AViewsPacedFrameSetsItsTargetAndRunsTheCallback)
{
    cw::View view;
    EXPECT_EQ(view.frameTarget(), cw::FrameTarget{});

    cw::FrameTarget seen;
    cw::View* current = nullptr;
    view.setPacedFrameCallback([&](const cw::FrameTarget& t) {
        seen    = t;
        current = cw::View::current();
    });
    const cw::FrameTarget target{1'000 * kMs, 7, kPeriod, 1'000 * kMs};
    view.beginPacedFrame(target);
    EXPECT_EQ(seen, target);
    EXPECT_EQ(current, &view);  // inside the view's scope
    EXPECT_EQ(view.frameTarget(), target);
    view.endPacedFrame();
    EXPECT_EQ(view.frameTarget(), cw::FrameTarget{});

    // The meter is the view's, and shared (the raster thread keeps it).
    ASSERT_NE(view.pacingMeter(), nullptr);
    view.pacingMeter()->expect(1, target);
    view.pacingMeter()->onPresented(1, target.present_ns);
    EXPECT_EQ(view.pacingStats().frames, 1u);
    view.resetPacingStats();
    EXPECT_EQ(view.pacingStats().frames, 0u);
}

TEST(FramePacing, PlatformWindowsWithoutPacingIgnoreIt)
{
    class Plain : public cw::PlatformWindow
    {
    public:
        cw::View& view() override { return view_; }
        void setRootRenderBox(std::shared_ptr<cw::RenderBox>) override {}
        void setTitle(const std::string&) override {}
        void setSize(cw::Size) override {}
        cw::WindowMetrics metrics() const override { return {}; }
        void show() override {}
        void requestClose() override {}
        cw::View view_;
    } plain;
    plain.setRefreshPaced(true);
    EXPECT_FALSE(plain.isRefreshPaced());
    EXPECT_FALSE(cw::WindowOptions{}.refresh_paced);
}

TEST(FramePacing, WindowControllerForwardsPacing)
{
    class Paced : public cw::PlatformWindow
    {
    public:
        cw::View& view() override { return view_; }
        void setRootRenderBox(std::shared_ptr<cw::RenderBox>) override {}
        void setTitle(const std::string&) override {}
        void setSize(cw::Size) override {}
        cw::WindowMetrics metrics() const override { return {}; }
        void show() override {}
        void requestClose() override {}
        void setRefreshPaced(bool paced) override { paced_ = paced; }
        bool isRefreshPaced() const override { return paced_; }
        cw::View view_;
        bool     paced_ = false;
    };
    auto controller = cw::WindowController::adopt(std::make_unique<Paced>());
    ASSERT_NE(controller, nullptr);
    EXPECT_FALSE(controller->isRefreshPaced());
    controller->setRefreshPaced(true);
    EXPECT_TRUE(controller->isRefreshPaced());
    controller->setRefreshPaced(false);
    EXPECT_FALSE(controller->isRefreshPaced());
}
