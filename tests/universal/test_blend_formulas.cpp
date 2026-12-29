// The blend modes that blend colours (ADVANCED_BLEND_MODES_PROPOSAL.md item
// 1): blendColors() against values worked out by hand from the W3C's
// formulas (https://www.w3.org/TR/compositing-1/#blending). The GPU
// composites are checked against blendColors() in test_layer_blending.cpp.
#include <gtest/gtest.h>
#include "ui/blend_colors.hpp"

namespace cw = systems::leal::campello_widgets;

namespace
{
    cw::Color rgb(float r, float g, float b, float a = 1.0f) { return cw::Color::fromRGBA(r, g, b, a); }

    void expectColour(const cw::Color& got, const cw::Color& want, const char* what)
    {
        SCOPED_TRACE(what);
        EXPECT_NEAR(got.r, want.r, 1e-4f);
        EXPECT_NEAR(got.g, want.g, 1e-4f);
        EXPECT_NEAR(got.b, want.b, 1e-4f);
        EXPECT_NEAR(got.a, want.a, 1e-4f);
    }

    const cw::Color S = rgb(0.2f, 0.8f, 0.5f);
    const cw::Color D = rgb(0.6f, 0.4f, 0.5f);
}

TEST(BlendFormulas, OnlyTheNewModesBlendWithTheDestination)
{
    EXPECT_FALSE(cw::blendsWithDestination(cw::BlendMode::screen));
    EXPECT_FALSE(cw::blendsWithDestination(cw::BlendMode::modulate));
    EXPECT_TRUE(cw::blendsWithDestination(cw::BlendMode::overlay));
    EXPECT_TRUE(cw::blendsWithDestination(cw::BlendMode::multiply));
    EXPECT_TRUE(cw::blendsWithDestination(cw::BlendMode::luminosity));
    // Flutter's values.
    EXPECT_EQ(static_cast<int>(cw::BlendMode::screen), 14);
    EXPECT_EQ(static_cast<int>(cw::BlendMode::multiply), 24);
    EXPECT_EQ(static_cast<int>(cw::BlendMode::luminosity), 28);
}

TEST(BlendFormulas, Separable)
{
    using M = cw::BlendMode;
    expectColour(cw::blendColors(rgb(1, 0.5f, 0), rgb(0.5f, 0.5f, 1), M::multiply), rgb(0.5f, 0.25f, 0), "multiply");
    expectColour(cw::blendColors(S, D, M::darken), rgb(0.2f, 0.4f, 0.5f), "darken");
    expectColour(cw::blendColors(S, D, M::lighten), rgb(0.6f, 0.8f, 0.5f), "lighten");
    expectColour(cw::blendColors(S, D, M::difference), rgb(0.4f, 0.4f, 0.0f), "difference");
    expectColour(cw::blendColors(S, D, M::exclusion), rgb(0.56f, 0.56f, 0.5f), "exclusion");
    expectColour(cw::blendColors(S, D, M::overlay), rgb(0.36f, 0.64f, 0.5f), "overlay: by the destination");
    expectColour(cw::blendColors(S, D, M::hardLight), rgb(0.24f, 0.76f, 0.5f), "hard light: by the source");
    expectColour(cw::blendColors(rgb(0.5f, 0.5f, 1), rgb(0.25f, 0, 0.5f), M::colorDodge), rgb(0.5f, 0, 1), "dodge");
    expectColour(cw::blendColors(rgb(0.5f, 0, 0.5f), rgb(0.75f, 0.5f, 1), M::colorBurn), rgb(0.5f, 0, 1), "burn");
    expectColour(cw::blendColors(rgb(0.25f, 0.75f, 0), rgb(0.5f, 0.64f, 0), M::softLight), rgb(0.375f, 0.72f, 0),
                 "soft light, both branches");
}

TEST(BlendFormulas, NonSeparable)
{
    using M = cw::BlendMode;
    const float g = 0.5f - 0.3f * 0.5f / 0.7f;  // the red's other channels, after clipping
    expectColour(cw::blendColors(rgb(0.5f, 0.5f, 0.5f), rgb(1, 0, 0), M::luminosity), rgb(1, g, g),
                 "luminosity: the destination's colour at the source's brightness");
    expectColour(cw::blendColors(rgb(1, 0, 0), rgb(0.5f, 0.5f, 0.5f), M::color), rgb(1, g, g),
                 "colour: the source's colour at the destination's brightness");
    const cw::Color blue = rgb(0.25f, 0.5f, 0.75f);  // saturation 0.5, luminosity 0.4525
    expectColour(cw::blendColors(rgb(1, 0, 0), blue, M::hue), rgb(0.8025f, 0.3025f, 0.3025f), "hue");
    expectColour(cw::blendColors(rgb(0.5f, 0.5f, 0.5f), blue, M::saturation), rgb(0.4525f, 0.4525f, 0.4525f),
                 "saturation: none, so grey");
}

TEST(BlendFormulas, ClearPartsLeaveTheOtherAsItIs)
{
    using M = cw::BlendMode;
    for (M mode : {M::overlay, M::darken, M::multiply, M::difference, M::hue, M::luminosity})
    {
        expectColour(cw::blendColors(rgb(1, 0, 0, 0), D, mode), D, "a clear source: the destination");
        expectColour(cw::blendColors(S, rgb(0, 0, 0, 0), mode), S, "over nothing: the source");
    }
    // Half the source: half way between the destination and the blend.
    expectColour(cw::blendColors(rgb(1, 0, 0, 0.5f), rgb(0.5f, 0.5f, 0.5f), M::multiply), rgb(0.5f, 0.25f, 0.25f),
                 "half-transparent multiply");
    // Unlike modulate, which clears what it doesn't cover.
    EXPECT_EQ(cw::blendColors(rgb(1, 0, 0, 0), D, M::modulate).a, 0.0f);
}
