#include <gtest/gtest.h>
#include "linux/wayland_scroll_frame.hpp"

#include <vector>

namespace cw = systems::leal::campello_widgets;
using Frame  = cw::detail::WaylandScrollFrame;
using Phase  = cw::ScrollPhase;

namespace
{
    struct Out { float dx, dy; Phase phase; };

    std::vector<Out> endFrame(Frame& f)
    {
        std::vector<Out> out;
        f.endFrame([&](float dx, float dy, Phase p) { out.push_back({dx, dy, p}); });
        return out;
    }
}

TEST(WaylandScrollFrame, FingerScrollBecomesBeganUpdateEnded)
{
    Frame f;
    f.source(Frame::Source::finger);
    f.axis(true, 4.0f);
    auto a = endFrame(f);
    ASSERT_EQ(a.size(), 1u);
    EXPECT_EQ(a[0].phase, Phase::began);
    EXPECT_FLOAT_EQ(a[0].dy, 4.0f);

    f.source(Frame::Source::finger);
    f.axis(true, 6.0f);
    f.axis(false, 1.0f);
    auto b = endFrame(f);
    ASSERT_EQ(b.size(), 1u);
    EXPECT_EQ(b[0].phase, Phase::update);
    EXPECT_FLOAT_EQ(b[0].dy, 6.0f);
    EXPECT_FLOAT_EQ(b[0].dx, 1.0f);

    // Stop frame without a repeated axis_source (allowed by the protocol).
    f.stop();
    auto c = endFrame(f);
    ASSERT_EQ(c.size(), 1u);
    EXPECT_EQ(c[0].phase, Phase::ended);
    EXPECT_FALSE(f.fingerActive());
}

TEST(WaylandScrollFrame, MotionAndStopInOneFrameEmitUpdateThenEnded)
{
    Frame f;
    f.source(Frame::Source::finger);
    f.axis(true, 3.0f);
    endFrame(f);

    f.source(Frame::Source::finger);
    f.axis(true, 2.0f);
    f.stop();
    auto out = endFrame(f);
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[0].phase, Phase::update);
    EXPECT_EQ(out[1].phase, Phase::ended);
}

TEST(WaylandScrollFrame, WheelHasNoPhase)
{
    Frame f;
    f.source(Frame::Source::wheel);
    f.axis(true, 15.0f);
    auto out = endFrame(f);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].phase, Phase::none);
    EXPECT_FLOAT_EQ(out[0].dy, 15.0f);

    // No source at all (old compositor behaviour) is not a finger scroll.
    f.axis(true, 5.0f);
    out = endFrame(f);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].phase, Phase::none);
}

TEST(WaylandScrollFrame, FramesWithoutScrollEmitNothing)
{
    Frame f;
    EXPECT_TRUE(endFrame(f).empty());            // e.g. a motion-only frame
    f.source(Frame::Source::finger);
    f.stop();
    EXPECT_TRUE(endFrame(f).empty());            // stop with no gesture
}

TEST(WaylandScrollFrame, LeavingEndsActiveFingerScroll)
{
    Frame f;
    f.source(Frame::Source::finger);
    f.axis(true, 3.0f);
    endFrame(f);

    std::vector<Out> out;
    f.cancel([&](float dx, float dy, Phase p) { out.push_back({dx, dy, p}); });
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].phase, Phase::ended);
    EXPECT_FALSE(f.fingerActive());
}

TEST(WaylandScrollFrame, WheelDuringFingerScrollEndsItFirst)
{
    Frame f;
    f.source(Frame::Source::finger);
    f.axis(true, 3.0f);
    endFrame(f);

    f.source(Frame::Source::wheel);
    f.axis(true, 15.0f);
    auto out = endFrame(f);
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[0].phase, Phase::ended);
    EXPECT_EQ(out[1].phase, Phase::none);
}
