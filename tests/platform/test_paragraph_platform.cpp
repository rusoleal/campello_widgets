// Paragraph with the platform's real fonts (CoreText on macOS), and drawn on
// the GPU and read back. Needs BUILD_INTEGRATION_TESTS.

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/custom_painter.hpp>
#include <campello_widgets/ui/paragraph.hpp>
#include <campello_widgets/ui/text_system.hpp>
#include <campello_widgets/widgets/raw_custom_paint.hpp>

#include <functional>
#include <optional>
#include <limits>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

namespace
{
    constexpr float kInf = std::numeric_limits<float>::infinity();

#if defined(__APPLE__)
    constexpr bool kRealFonts = true;
#else
    constexpr bool kRealFonts = false;  // until the platform has its own text system
#endif

    float widthOf(const std::string& text, cw::TextStyle style)
    {
        return cw::TextSystem::instance().measure(cw::TextSpan{text, style}).width;
    }

    class Painter final : public cw::CustomPainter
    {
    public:
        explicit Painter(std::function<void(cw::Canvas&, cw::Size)> f) : f_(std::move(f)) {}
        void paint(cw::Canvas& canvas, cw::Size size) override { f_(canvas, size); }
        bool shouldRepaint(const cw::CustomPainter&) const override { return true; }

    private:
        std::function<void(cw::Canvas&, cw::Size)> f_;
    };

    /// Columns and rows with ink (bright pixels) in the image.
    struct Ink
    {
        int left = -1, right = -1, top = -1, bottom = -1;
        bool any() const { return left >= 0; }
    };

    Ink inkOf(const cwt::TestImage& image)
    {
        Ink ink;
        for (uint32_t y = 0; y < image.height; ++y)
            for (uint32_t x = 0; x < image.width; ++x)
                if (image.at(x, y)[0] > 128)
                {
                    if (!ink.any() || static_cast<int>(x) < ink.left) ink.left = static_cast<int>(x);
                    ink.right = std::max(ink.right, static_cast<int>(x));
                    if (ink.top < 0) ink.top = static_cast<int>(y);
                    ink.bottom = static_cast<int>(y);
                }
        return ink;
    }
}

TEST(ParagraphPlatform, MeasuresWithRealFonts)
{
    if (!kRealFonts) GTEST_SKIP() << "no text system on this platform yet";
    cw::TextStyle style;
    style.font_size = 20.0f;
    const cw::TextMetrics m = cw::TextSystem::instance().measure(cw::TextSpan{"Hello", style});
    EXPECT_GT(m.width, 30.0f);
    EXPECT_LT(m.width, 80.0f);
    EXPECT_GT(m.ascent, 12.0f);
    EXPECT_GT(m.descent, 2.0f);
    // Proportional: "iiii" is narrower than "MMMM".
    EXPECT_LT(widthOf("iiii", style), widthOf("MMMM", style));
}

TEST(ParagraphPlatform, LetterAndWordSpacingWiden)
{
    if (!kRealFonts) GTEST_SKIP() << "no text system on this platform yet";
    cw::TextStyle style;
    style.font_size = 20.0f;
    const float plain = widthOf("abcd", style);
    style.letter_spacing = 3.0f;
    EXPECT_NEAR(widthOf("abcd", style) - plain, 12.0f, 0.5f);

    cw::TextStyle words;
    words.font_size = 20.0f;
    const float spaced_plain = widthOf("a b c", words);
    words.word_spacing = 5.0f;
    EXPECT_NEAR(widthOf("a b c", words) - spaced_plain, 10.0f, 0.5f);
}

TEST(ParagraphPlatform, TabularFiguresHaveOneWidth)
{
    if (!kRealFonts) GTEST_SKIP() << "no text system on this platform yet";
    cw::TextStyle style;
    style.font_size = 30.0f;
    style.font_features.push_back(cw::FontFeature::tabularFigures());
    EXPECT_NEAR(widthOf("1111", style), widthOf("0000", style), 0.01f);
    EXPECT_NEAR(widthOf("1111", style), widthOf("8888", style), 0.01f);
}

TEST(ParagraphPlatform, WrapsRealTextAndRelayoutIsStable)
{
    cw::ParagraphStyle ps;
    ps.default_style.font_size = 16.0f;
    cw::ParagraphBuilder b(ps);
    b.addText("REACTOR CORE TEMPERATURE NOMINAL ALL SYSTEMS GO");
    cw::Paragraph p = b.build();
    p.layout(120.0f);
    EXPECT_GT(p.computeLineMetrics().size(), 2u);
    for (const auto& line : p.computeLineMetrics()) EXPECT_LE(line.width, 120.0f + 1e-3f);

    p.layout(kInf);
    ASSERT_EQ(p.computeLineMetrics().size(), 1u);
    p.layout(p.maxIntrinsicWidth());
    EXPECT_EQ(p.computeLineMetrics().size(), 1u);
}

TEST(ParagraphPlatform, DrawsCentredTextWhereItsMetricsSay)
{
    // Elsewhere the metrics are estimates and the rasterizer draws the real
    // font, so they disagree (TODO: text system on Windows, Linux, ...).
    if (!kRealFonts) GTEST_SKIP() << "no text system on this platform yet";
    cw::ParagraphStyle ps;
    ps.text_align = cw::TextAlign::center;
    ps.default_style.font_size = 24.0f;
    ps.default_style.color = cw::Color::white();
    cw::ParagraphBuilder b(ps);
    b.addText("MMMM");
    auto paragraph = std::make_shared<cw::Paragraph>(b.build());
    paragraph->layout(200.0f);
    const auto line = paragraph->computeLineMetrics().at(0);

    cwt::WidgetTester tester({200.0f, 60.0f});
    tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>(
        [paragraph](cw::Canvas& canvas, cw::Size) { canvas.drawParagraph(*paragraph, {0.0f, 10.0f}); })));
    auto image = tester.renderToImage(cw::Color::black());
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";

    const Ink ink = inkOf(*image);
    ASSERT_TRUE(ink.any());
    // Centred: as much room on each side (within a couple of pixels).
    EXPECT_NEAR(ink.left, 200 - 1 - ink.right, 3);
    // Inside the line's box, and "M" stands on the baseline.
    EXPECT_GE(ink.left, static_cast<int>(line.left) - 2);
    EXPECT_LE(ink.right, static_cast<int>(line.left + line.width) + 2);
    EXPECT_GE(ink.top, 10);
    EXPECT_NEAR(ink.bottom, 10.0f + line.baseline, 2.0f);
}

TEST(CanvasPlatform, RotateTurnsClockwise)
{
    cwt::WidgetTester tester({200.0f, 200.0f});
    tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>([](cw::Canvas& canvas, cw::Size) {
        canvas.translate(100.0f, 100.0f);
        canvas.rotate(1.5707963f);  // a bar pointing right now points down
        canvas.drawRect(cw::Rect::fromLTWH(0.0f, -2.0f, 40.0f, 4.0f), cw::Paint::filled(cw::Color::white()));
    })));
    auto image = tester.renderToImage(cw::Color::black());
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    const Ink ink = inkOf(*image);
    ASSERT_TRUE(ink.any());
    EXPECT_GE(ink.top, 98);
    EXPECT_NEAR(ink.bottom, 139, 2);
    EXPECT_NEAR(ink.left, 98, 2);
    EXPECT_NEAR(ink.right, 101, 2);
}

TEST(ClipPathPlatform, ClipFollowsTheWidgetOffset)
{
    // A ClipPath with an offset: its path moves with it.
    auto box = std::make_shared<cw::ColoredBox>();
    box->color = cw::Color::white();
    auto clipped = std::make_shared<cw::ClipPath>(
        [](cw::Size size) {
            cw::Path p;
            p.addRect(cw::Rect::fromLTWH(0, 0, size.width, size.height));
            return p;
        },
        box);
    auto padded = cw::Padding::create(cw::EdgeInsets::only(60.0f, 30.0f),
                                      cw::Align::create(cw::Alignment::topLeft(),
                                                        cw::SizedBox::create(40.0f, 40.0f, clipped)));

    cwt::WidgetTester tester({200.0f, 200.0f});
    tester.pumpWidget(padded);
    auto image = tester.renderToImage(cw::Color::black());
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    const Ink ink = inkOf(*image);
    ASSERT_TRUE(ink.any());
    EXPECT_EQ(ink.left, 60);
    EXPECT_EQ(ink.top, 30);
    EXPECT_EQ(ink.right, 99);
    EXPECT_EQ(ink.bottom, 69);
}

TEST(PathPlatform, RoundedRectPathDrawsRoundCorners)
{
    cwt::WidgetTester tester({120.0f, 120.0f});
    tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>([](cw::Canvas& canvas, cw::Size) {
        cw::Path p;
        p.addRRect(cw::RRect::fromRectAndRadius(cw::Rect::fromLTWH(10, 10, 100, 100), 30.0f));
        canvas.drawPath(p, cw::Paint::filled(cw::Color::white()));
    })));
    auto image = tester.renderToImage(cw::Color::black());
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_LT(image->at(12, 12)[0], 64);    // the corner is cut away
    EXPECT_GT(image->at(60, 12)[0], 192);   // the top edge is filled
    EXPECT_GT(image->at(25, 25)[0], 192);   // inside the corner's arc
    EXPECT_LT(image->at(107, 107)[0], 64);
}

namespace
{
    /// Brightness (red channel) along a row.
    int red(const cwt::TestImage& image, int x, int y) { return image.at(static_cast<uint32_t>(x), static_cast<uint32_t>(y))[0]; }

    std::optional<cwt::TestImage> paintOnBlack(cw::Size size, std::function<void(cw::Canvas&, cw::Size)> f)
    {
        cwt::WidgetTester tester(size);
        tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>(std::move(f))));
        auto image = tester.renderToImage(cw::Color::black());
        if (!image) return std::nullopt;
        return *image;
    }
}

TEST(BlurPlatform, BlurredLineAndPathSpread)
{
    for (int kind = 0; kind < 3; ++kind)
    {
        auto image = paintOnBlack({200.0f, 100.0f}, [kind](cw::Canvas& canvas, cw::Size) {
            cw::Paint p = cw::Paint::stroked(cw::Color::white(), 4.0f);
            p.mask_blur_sigma = 6.0f;
            if (kind == 0) canvas.drawLine({20, 50}, {180, 50}, p);
            if (kind == 1)
            {
                cw::Path path;
                path.moveTo(20, 50);
                path.lineTo(180, 50);
                canvas.drawPath(path, p);
            }
            if (kind == 2) canvas.drawArc(cw::Rect::fromLTWH(50, 20, 100, 60), 0.0f, 3.14159f, false, p);
        });
        if (!image) GTEST_SKIP() << "no GPU device or draw backend";
        // Where the stroke crosses x = 100 (the arc's lowest point): the brightest row.
        int y = 0;
        for (int row = 0; row < 100; ++row)
            if (red(*image, 100, row) > red(*image, 100, y)) y = row;
        // Soft: light well outside the 4 px stroke, fading out, nothing past ~3 sigma.
        EXPECT_GT(red(*image, 100, y + 8), 20) << "kind " << kind;
        EXPECT_LT(red(*image, 100, y + 8), red(*image, 100, y)) << "kind " << kind;
        EXPECT_LT(red(*image, 100, y), 250) << "kind " << kind;  // the core is spread too
        EXPECT_LT(red(*image, 100, std::max(0, y - 24)), 8) << "kind " << kind;
    }
}

TEST(BlurPlatform, DRRectHasAHoleBlurredOrNot)
{
    for (const bool blurred : {false, true})
    {
        auto image = paintOnBlack({120.0f, 120.0f}, [blurred](cw::Canvas& canvas, cw::Size) {
            cw::Paint p = cw::Paint::filled(cw::Color::white());
            if (blurred) p.mask_blur_sigma = 3.0f;
            canvas.drawDRRect(cw::RRect::fromRectAndRadius(cw::Rect::fromLTWH(10, 10, 100, 100), 12.0f),
                              cw::RRect::fromRectAndRadius(cw::Rect::fromLTWH(35, 35, 50, 50), 6.0f), p);
        });
        if (!image) GTEST_SKIP() << "no GPU device or draw backend";
        EXPECT_LT(red(*image, 60, 60), 16) << (blurred ? "blurred" : "sharp");  // the hole shows the black
        EXPECT_GT(red(*image, 22, 60), 200) << (blurred ? "blurred" : "sharp");  // the ring
    }
}

TEST(BlurPlatform, TextGlowLightsAroundTheGlyphs)
{
    auto glyphsOnly = paintOnBlack({200.0f, 80.0f}, [](cw::Canvas& canvas, cw::Size) {
        cw::TextStyle s;
        s.font_size = 40.0f;
        s.color = cw::Color::white();
        canvas.drawText(cw::TextSpan{"I", s}, {90, 10});
    });
    auto glowing = paintOnBlack({200.0f, 80.0f}, [](cw::Canvas& canvas, cw::Size) {
        cw::TextStyle s;
        s.font_size = 40.0f;
        s.color = cw::Color::white();
        s.withShadow({cw::Color{1, 0, 0, 1}, {}, 12.0f});
        canvas.drawText(cw::TextSpan{"I", s}, {90, 10});
    });
    if (!glyphsOnly || !glowing) GTEST_SKIP() << "no GPU device or draw backend";
    // Find the glyph's column, then look a few pixels to its left.
    int col = -1;
    for (int x = 0; x < 200 && col < 0; ++x)
        if (red(*glyphsOnly, x, 35) > 128) col = x;
    ASSERT_GE(col, 0);
    EXPECT_LT(red(*glyphsOnly, col - 5, 35), 8);
    EXPECT_GT(red(*glowing, col - 5, 35), 20);                    // red glow around it (29-30 on Vulkan and WebGPU)
    EXPECT_LT(glowing->at(static_cast<uint32_t>(col - 5), 35)[1], 8);  // and only red
    EXPECT_GT(glowing->at(static_cast<uint32_t>(col + 1), 35)[1], 200);  // the white text on top
}
