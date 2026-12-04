// Text shadows (TextStyle::shadows) and drawDRRect as recorded by Canvas.

#include <gtest/gtest.h>
#include <campello_widgets/ui/canvas.hpp>
#include <campello_widgets/ui/paragraph.hpp>
#include <campello_widgets/ui/shadow.hpp>
#include <campello_widgets/ui/text_system.hpp>

#include <memory>
#include <vector>

namespace cw = systems::leal::campello_widgets;

namespace
{
    std::vector<cw::DrawTextCmd> texts(const cw::Canvas& canvas)
    {
        std::vector<cw::DrawTextCmd> out;
        for (const auto& c : canvas.commands())
            if (const auto* t = std::get_if<cw::DrawTextCmd>(&c)) out.push_back(*t);
        return out;
    }
}

TEST(Shadow, BlurSigmaAsFlutter)
{
    EXPECT_FLOAT_EQ(cw::Shadow{}.blurSigma(), 0.0f);
    cw::Shadow s;
    s.blur_radius = 10.0f;
    EXPECT_NEAR(s.blurSigma(), 10.0f * 0.57735f + 0.5f, 1e-5f);
}

TEST(Shadow, DrawTextPutsShadowsUnderTheText)
{
    cw::TextStyle style;
    style.color = cw::Color{0.2f, 1.0f, 0.5f, 1.0f};
    style.withShadow({cw::Color{1.0f, 0.0f, 0.0f, 0.5f}, {3.0f, 4.0f}, 6.0f})
         .withShadow({style.color, {0.0f, 0.0f}, 0.0f});

    cw::Canvas canvas(200, 100);
    canvas.drawText(cw::TextSpan{"GLOW", style}, {10.0f, 20.0f});
    const auto cmds = texts(canvas);
    ASSERT_EQ(cmds.size(), 3u);

    // In order, under the text.
    EXPECT_EQ(cmds[0].span.style.color, (cw::Color{1.0f, 0.0f, 0.0f, 0.5f}));
    EXPECT_FLOAT_EQ(cmds[0].origin.x, 13.0f);
    EXPECT_FLOAT_EQ(cmds[0].origin.y, 24.0f);
    EXPECT_NEAR(cmds[0].blur_sigma, 6.0f * 0.57735f + 0.5f, 1e-5f);
    EXPECT_FLOAT_EQ(cmds[1].blur_sigma, 0.0f);  // a sharp copy
    EXPECT_FLOAT_EQ(cmds[2].blur_sigma, 0.0f);
    EXPECT_EQ(cmds[2].span.style.color, style.color);
    EXPECT_FLOAT_EQ(cmds[2].origin.x, 10.0f);
    // No shadows left on what's recorded: one cached texture per look.
    for (const auto& c : cmds) EXPECT_TRUE(c.span.style.shadows.empty());
}

TEST(Shadow, ShadowsFollowOpacityAndMerge)
{
    cw::TextStyle style;
    style.withShadow({cw::Color{1.0f, 1.0f, 1.0f, 1.0f}, {}, 4.0f});
    cw::Canvas canvas(200, 100);
    canvas.save();
    canvas.setOpacity(0.5f);
    canvas.drawText(cw::TextSpan{"A", style}, {});
    canvas.restore();
    const auto cmds = texts(canvas);
    ASSERT_EQ(cmds.size(), 2u);
    EXPECT_FLOAT_EQ(cmds[0].span.style.color.a, 0.5f);

    cw::TextStyle child;
    child.font_size = 30.0f;
    EXPECT_EQ(style.merge(child).shadows, style.shadows);  // inherited
    child.withShadow({});
    EXPECT_EQ(style.merge(child).shadows.size(), 1u);
    EXPECT_FLOAT_EQ(style.merge(child).shadows[0].blur_radius, 0.0f);  // replaced
}

TEST(Shadow, ParagraphRunsCarryShadows)
{
    cw::TextSystem::setForTesting(std::make_shared<cw::FixedTextSystem>());
    cw::ParagraphStyle ps;
    ps.default_style.font_size = 10.0f;
    ps.default_style.withShadow({cw::Color{0, 1, 0, 1}, {}, 8.0f});
    cw::ParagraphBuilder b(ps);
    b.addText("ONE TWO");
    cw::Paragraph p = b.build();
    p.layout(1000.0f);
    cw::Canvas canvas(200, 100);
    canvas.drawParagraph(p, {});
    const auto cmds = texts(canvas);
    cw::TextSystem::setForTesting(nullptr);
    ASSERT_GE(cmds.size(), 2u);
    EXPECT_GT(cmds[0].blur_sigma, 0.0f);
    EXPECT_FLOAT_EQ(cmds.back().blur_sigma, 0.0f);
}

TEST(Canvas, DrawDRRectIsOneEvenOddPath)
{
    cw::Canvas canvas(200, 200);
    canvas.drawDRRect(cw::RRect::fromRectAndRadius(cw::Rect::fromLTWH(0, 0, 100, 100), 10.0f),
                      cw::RRect::fromRectAndRadius(cw::Rect::fromLTWH(20, 20, 60, 60), 5.0f),
                      cw::Paint::filled(cw::Color{1, 0, 0, 1}));
    int paths = 0, rrects = 0;
    for (const auto& c : canvas.commands())
    {
        if (const auto* p = std::get_if<cw::DrawPathCmd>(&c))
        {
            ++paths;
            EXPECT_EQ(p->path.fillType(), cw::Path::FillType::evenOdd);
            EXPECT_EQ(p->paint.color, (cw::Color{1, 0, 0, 1}));
        }
        if (std::holds_alternative<cw::DrawRRectCmd>(c)) ++rrects;
    }
    EXPECT_EQ(paths, 1);
    EXPECT_EQ(rrects, 0);  // no white "hole" painted over the middle
}
