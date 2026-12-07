// registerFont(): reading font files and picking a face for a style. No GPU;
// tests/platform/test_registered_font.cpp draws with them.

#include <gtest/gtest.h>
#include <campello_widgets/ui/font_registry.hpp>
#include "ui/font_registry_internal.hpp"
#include "test_font_data.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

namespace cw = systems::leal::campello_widgets;

namespace
{
    std::vector<std::uint8_t> testFont() { return {std::begin(kTestFontData), std::end(kTestFontData)}; }
}

TEST(FontRegistry, ReadsAFontsFamilyWeightAndLineMetrics)
{
    std::string error;
    const auto faces = cw::detail::parseFontFaces(testFont(), error);
    ASSERT_EQ(faces.size(), 1u) << error;
    EXPECT_EQ(faces[0].family, "JetBrains Mono");
    EXPECT_EQ(faces[0].weight, 400);
    EXPECT_FALSE(faces[0].italic);
    EXPECT_EQ(faces[0].units_per_em, 1000);
    EXPECT_FLOAT_EQ(faces[0].ascent(20.0f), 20.4f);
    EXPECT_FLOAT_EQ(faces[0].descent(20.0f), 6.0f);
    EXPECT_FLOAT_EQ(faces[0].leading(20.0f), 0.0f);
}

TEST(FontRegistry, SomethingElseIsNotAFont)
{
    const std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 0};
    const auto result = cw::registerFont(png);
    EXPECT_FALSE(result.ok());
    EXPECT_TRUE(result.faces.empty());
    const auto font = testFont();
    const auto truncated = cw::registerFont(std::vector<std::uint8_t>(font.begin(), font.begin() + 40));
    EXPECT_FALSE(truncated.ok());
}

TEST(FontRegistry, RegistersUnderItsOwnNameOrTheOneGiven)
{
    const auto own = cw::registerFont(testFont());
    ASSERT_TRUE(own.ok()) << own.error;
    ASSERT_EQ(own.faces.size(), 1u);
    EXPECT_EQ(own.faces[0], (cw::RegisteredFont{"JetBrains Mono", 400, false}));

    const auto named = cw::registerFont(testFont(), "Registry Test Mono");
    ASSERT_TRUE(named.ok());
    EXPECT_EQ(named.faces[0].family, "Registry Test Mono");

    const auto families = cw::registeredFontFamilies();
    EXPECT_NE(std::find(families.begin(), families.end(), "Registry Test Mono"), families.end());
}

TEST(FontRegistry, PicksAFaceByFamilyWithoutCaseAndSynthesizesAMissingBold)
{
    ASSERT_TRUE(cw::registerFont(testFont(), "Registry Pick Mono").ok());
    cw::TextStyle style;
    style.font_family = "registry pick MONO";
    const auto regular = cw::detail::matchRegisteredFace(style);
    ASSERT_TRUE(regular.has_value());
    EXPECT_FALSE(regular->synthetic_bold);

    style.font_weight = cw::FontWeight::bold;
    const auto bold = cw::detail::matchRegisteredFace(style);
    ASSERT_TRUE(bold.has_value());
    EXPECT_TRUE(bold->synthetic_bold) << "no bold face registered: bold is synthesized";
    EXPECT_EQ(bold->face->id, regular->face->id);

    style.font_family = "Not Registered";
    EXPECT_FALSE(cw::detail::matchRegisteredFace(style).has_value());
}

TEST(FontRegistry, ABoldFaceIsPickedForBoldInsteadOfSynthesizing)
{
    // The same file registered as a bold face of another family (a stand-in
    // for a real Bold file): bold picks it, regular the regular face.
    auto data = testFont();
    std::string error;
    auto faces = cw::detail::parseFontFaces(data, error);
    ASSERT_EQ(faces.size(), 1u);
    ASSERT_TRUE(cw::registerFont(data, "Registry Weights").ok());
    // Patch OS/2 usWeightClass to 700 in a copy, as a Bold file would have.
    const auto u32 = [&](std::size_t at) {
        return std::uint32_t(data[at]) << 24 | std::uint32_t(data[at + 1]) << 16 | std::uint32_t(data[at + 2]) << 8 | data[at + 3];
    };
    const std::uint16_t tables = std::uint16_t(data[4] << 8 | data[5]);
    for (std::uint16_t i = 0; i < tables; ++i)
    {
        const std::size_t rec = 12 + std::size_t(i) * 16;
        if (data[rec] == 'O' && data[rec + 1] == 'S' && data[rec + 2] == '/' && data[rec + 3] == '2')
        {
            const std::size_t os2 = u32(rec + 8);
            data[os2 + 4] = 700 >> 8;
            data[os2 + 5] = 700 & 0xFF;
        }
    }
    const auto bold = cw::registerFont(data, "Registry Weights");
    ASSERT_TRUE(bold.ok());
    EXPECT_EQ(bold.faces[0].weight, 700);

    cw::TextStyle style;
    style.font_family = "Registry Weights";
    style.font_weight = cw::FontWeight::bold;
    const auto match = cw::detail::matchRegisteredFace(style);
    ASSERT_TRUE(match.has_value());
    EXPECT_EQ(match->face->weight, 700);
    EXPECT_FALSE(match->synthetic_bold);
    style.font_weight = cw::FontWeight::normal;
    EXPECT_EQ(cw::detail::matchRegisteredFace(style)->face->weight, 400);
}
