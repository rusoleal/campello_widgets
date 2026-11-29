#include <gtest/gtest.h>
#include "windows/direct_manipulation_phases.hpp"

#include <vector>

namespace cw = systems::leal::campello_widgets;
using Phases = cw::detail::DirectManipulationPhases;
using Status = Phases::Status;
using Phase  = cw::ScrollPhase;

namespace
{
    struct Out { float dx, dy; Phase phase; };

    struct Harness
    {
        Phases           dm;
        std::vector<Out> out;

        bool status(Status current, Status previous, float x = 0.0f, float y = 0.0f)
        {
            return dm.statusChanged(current, previous, x, y,
                                    [&](float dx, float dy, Phase p) { out.push_back({dx, dy, p}); });
        }
        void content(float x, float y)
        {
            dm.contentUpdated(x, y, [&](float dx, float dy, Phase p) { out.push_back({dx, dy, p}); });
        }
    };
}

TEST(DirectManipulationPhases, GestureMapsToBeganUpdateEnded)
{
    Harness h;
    h.status(Status::running, Status::ready);
    h.content(0.0f, 10.0f);   // fingers (and content) move down 10px
    h.content(0.0f, 25.0f);
    h.status(Status::ready, Status::running);

    ASSERT_EQ(h.out.size(), 4u);
    EXPECT_EQ(h.out[0].phase, Phase::began);
    EXPECT_EQ(h.out[1].phase, Phase::update);
    // Content following the fingers down = the scroll offset going up.
    EXPECT_FLOAT_EQ(h.out[1].dy, -10.0f);
    EXPECT_FLOAT_EQ(h.out[2].dy, -15.0f);
    EXPECT_FLOAT_EQ(h.out[2].dx, 0.0f);
    EXPECT_EQ(h.out[3].phase, Phase::ended);
    EXPECT_FALSE(h.dm.active());
}

TEST(DirectManipulationPhases, InertiaIsDroppedAndEndsTheGesture)
{
    Harness h;
    h.status(Status::running, Status::ready);
    h.content(-30.0f, 0.0f);
    EXPECT_FALSE(h.status(Status::inertia, Status::running));
    h.content(-40.0f, 0.0f);  // DirectManipulation's own inertia: not ours
    h.content(-45.0f, 0.0f);

    ASSERT_EQ(h.out.size(), 3u);
    EXPECT_EQ(h.out[0].phase, Phase::began);
    EXPECT_FLOAT_EQ(h.out[1].dx, 30.0f);
    EXPECT_EQ(h.out[2].phase, Phase::ended);
}

TEST(DirectManipulationPhases, EndOfInertiaResetsAndSwallowsTheReset)
{
    Harness h;
    h.status(Status::running, Status::ready);
    h.content(0.0f, 50.0f);
    h.status(Status::inertia, Status::running);
    EXPECT_TRUE(h.status(Status::ready, Status::inertia));  // caller resets
    const size_t before = h.out.size();

    // The reset's own callbacks: no events, even if it passes RUNNING.
    h.status(Status::running, Status::ready, 0.0f, 50.0f);
    h.content(0.0f, 0.0f);
    h.status(Status::ready, Status::running);
    EXPECT_EQ(h.out.size(), before);

    // The next real gesture works from the reset transform.
    h.status(Status::running, Status::ready, 0.0f, 0.0f);
    h.content(0.0f, 8.0f);
    ASSERT_EQ(h.out.size(), before + 2);
    EXPECT_EQ(h.out[before].phase, Phase::began);
    EXPECT_FLOAT_EQ(h.out[before + 1].dy, -8.0f);
}

TEST(DirectManipulationPhases, FingersDownDuringInertiaBeginFromTheCurrentTransform)
{
    Harness h;
    h.status(Status::running, Status::ready);
    h.content(0.0f, 20.0f);
    h.status(Status::inertia, Status::running);
    h.content(0.0f, 60.0f);  // inertia moved the transform on
    h.status(Status::running, Status::inertia, 0.0f, 60.0f);
    h.content(0.0f, 65.0f);

    ASSERT_EQ(h.out.size(), 5u);
    EXPECT_EQ(h.out[3].phase, Phase::began);  // catches the framework's fling
    EXPECT_FLOAT_EQ(h.out[4].dy, -5.0f);      // no jump from the inertia
}

TEST(DirectManipulationPhases, ContentUpdatesOutsideAGestureAreIgnored)
{
    Harness h;
    h.content(3.0f, 4.0f);
    h.status(Status::ready, Status::enabled);
    h.content(5.0f, 6.0f);
    EXPECT_TRUE(h.out.empty());
}
