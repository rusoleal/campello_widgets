#include <gtest/gtest.h>
#include "gpu/reduced_blur.hpp"

#include <cmath>

namespace cwd = systems::leal::campello_widgets::detail;

// A narrow blur runs at full size, unchanged.
TEST(ReducedBlur, NarrowBlurStaysFullSize)
{
    const auto plan = cwd::planBlurLevels(200, 100, 2.0f, 1.5f);
    EXPECT_EQ(plan.levels, 0);
    EXPECT_FLOAT_EQ(plan.sigma_x, 2.0f);
    EXPECT_FLOAT_EQ(plan.sigma_y, 1.5f);
}

// A wide one halves until the sigma left is at most 2 texels.
TEST(ReducedBlur, WideBlurHalvesUntilTheSigmaIsSmall)
{
    EXPECT_EQ(cwd::planBlurLevels(512, 512, 3.0f, 3.0f).levels, 1);
    EXPECT_EQ(cwd::planBlurLevels(512, 512, 6.0f, 6.0f).levels, 2);
    EXPECT_EQ(cwd::planBlurLevels(512, 512, 12.0f, 12.0f).levels, 3);
    EXPECT_EQ(cwd::planBlurLevels(512, 512, 64.0f, 64.0f).levels, 4);  // at most 4
    EXPECT_LE(cwd::planBlurLevels(512, 512, 12.0f, 12.0f).sigma_x, 2.0f);
}

// A small texture stops halving before a level gets under 4 texels.
TEST(ReducedBlur, SmallTexturesStopHalving)
{
    EXPECT_EQ(cwd::planBlurLevels(16, 16, 30.0f, 30.0f).levels, 2);  // 16 -> 8 -> 4
    EXPECT_EQ(cwd::planBlurLevels(7, 300, 30.0f, 30.0f).levels, 0);
    EXPECT_EQ(cwd::blurLevelSize(101, 2), 25u);
    EXPECT_EQ(cwd::blurLevelSize(3, 4), 1u);
}

// The halvings' own blur plus the one left add up to the sigma asked for.
TEST(ReducedBlur, TheVariancesAddUpToTheSigmaAsked)
{
    for (const float sigma : {3.0f, 6.0f, 10.0f, 24.0f})
    {
        const auto plan = cwd::planBlurLevels(1024, 1024, sigma, sigma);
        float variance = 0.0f;
        for (int level = 1; level <= plan.levels; ++level)
        {
            const float texel = static_cast<float>(1 << (level - 1));
            variance += (cwd::BlurLevels::kDownSigma * cwd::BlurLevels::kDownSigma + 0.25f) * texel * texel;
        }
        const float scale = static_cast<float>(1 << plan.levels);
        variance += (plan.sigma_x * scale) * (plan.sigma_x * scale);
        EXPECT_NEAR(std::sqrt(variance), sigma, 1e-3f) << "sigma " << sigma;
    }
}
