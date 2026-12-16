#include <gtest/gtest.h>

#include "../../src/ui/pen_lean.hpp"

using systems::leal::campello_widgets::PenLean;

TEST(PenLean, UprightHasNone)
{
    const auto l = PenLean::fromAxes(0, 0);
    EXPECT_EQ(l.tilt, 0.0f);
    EXPECT_EQ(l.orientation, 0.0f);
}

TEST(PenLean, AlongOneAxisItsThatAngle)
{
    EXPECT_NEAR(PenLean::fromAxes(0.5, 0).tilt, 0.5f, 1e-5f);
    EXPECT_NEAR(PenLean::fromAxes(0.5, 0).orientation, 0.0f, 1e-5f);              // to the right
    EXPECT_NEAR(PenLean::fromAxes(0, 0.7).tilt, 0.7f, 1e-5f);
    EXPECT_NEAR(PenLean::fromAxes(0, 0.7).orientation, 1.5707963f, 1e-5f);        // towards the hand
    EXPECT_NEAR(std::abs(PenLean::fromAxes(-0.3, 0).orientation), 3.1415927f, 1e-5f);
    EXPECT_NEAR(PenLean::fromAxes(0, -0.3).orientation, -1.5707963f, 1e-5f);
}

TEST(PenLean, AlongBothItLeansMoreAndBetweenThem)
{
    const auto l = PenLean::fromAxes(0.5, 0.5);
    EXPECT_GT(l.tilt, 0.5f);
    EXPECT_LT(l.tilt, 1.5708f);
    EXPECT_NEAR(l.orientation, 0.7853982f, 1e-5f);
}
