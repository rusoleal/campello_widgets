#include <gtest/gtest.h>

#include "../../src/ui/touch_contact.hpp"

using systems::leal::campello_widgets::TouchContact;

TEST(TouchContact, NothingReportedIsZero)
{
    const auto a = TouchContact::fromRadius(0, 5);
    EXPECT_EQ(a.major, 0.0f);
    EXPECT_EQ(a.minor, 0.0f);
    EXPECT_EQ(a.tolerance, 0.0f);
    EXPECT_EQ(TouchContact::fromAxes(0, 10, 2).major, 0.0f);
    EXPECT_EQ(TouchContact::fromAxes(10, 10, 0).major, 0.0f);
}

TEST(TouchContact, ARadiusIsACircleOfItsDiameter)
{
    // An iPad finger: 31.29 points, give or take 5.21.
    const auto c = TouchContact::fromRadius(31.29, 5.21);
    EXPECT_NEAR(c.major, 62.58f, 1e-3f);
    EXPECT_NEAR(c.minor, 62.58f, 1e-3f);
    EXPECT_NEAR(c.tolerance, 10.42f, 1e-3f);
}

TEST(TouchContact, AxesAreInLogicalPixels)
{
    const auto c = TouchContact::fromAxes(40, 30, 2);
    EXPECT_FLOAT_EQ(c.major, 20.0f);
    EXPECT_FLOAT_EQ(c.minor, 15.0f);
    EXPECT_EQ(c.tolerance, 0.0f);
}

TEST(TouchContact, AMissingOrLargerMinorIsTheMajor)
{
    EXPECT_FLOAT_EQ(TouchContact::fromAxes(40, 0, 2).minor, 20.0f);
    EXPECT_FLOAT_EQ(TouchContact::fromAxes(40, 50, 2).minor, 20.0f);
}
