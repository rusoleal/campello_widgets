// Circles, ovals, rounded rects and arcs follow the canvas transform when it
// turns, skews, mirrors or scales unevenly: their GPU pipelines only take a
// move and a scale, so the renderer draws them as their paths there.
#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/custom_painter.hpp>
#include <campello_widgets/widgets/raw_custom_paint.hpp>

#include <cmath>
#include <cstdlib>
#include <functional>
#include <optional>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

namespace transformed_shapes_test
{
    class Painter final : public cw::CustomPainter
    {
    public:
        explicit Painter(std::function<void(cw::Canvas&)> f) : f_(std::move(f)) {}
        void paint(cw::Canvas& canvas, cw::Size) override { f_(canvas); }
        bool shouldRepaint(const cw::CustomPainter&) const override { return true; }

    private:
        std::function<void(cw::Canvas&)> f_;
    };

    constexpr float kSize = 200.0f;
    constexpr float kQuarter = 1.5707963f;  // 90 degrees

    std::optional<cwt::TestImage> render(std::function<void(cw::Canvas&)> paint)
    {
        cwt::WidgetTester tester({kSize, kSize});
        tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>(std::move(paint))));
        return tester.renderToImage(cw::Color::black());
    }

    /// Whether the pixel at (x, y) is (nearly) white or (nearly) black.
    bool lit(const cwt::TestImage& image, int x, int y)
    {
        const auto p = image.at(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
        return p[0] > 200 && p[1] > 200 && p[2] > 200;
    }
    bool dark(const cwt::TestImage& image, int x, int y)
    {
        const auto p = image.at(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
        return p[0] < 40 && p[1] < 40 && p[2] < 40;
    }

    const cw::Paint kWhite = cw::Paint::filled(cw::Color::white());
}
namespace ts = transformed_shapes_test;

TEST(TransformedShapes, AnUnturnedOvalIsUnchanged)
{
    auto image = ts::render([](cw::Canvas& c) { c.drawOval(cw::Rect::fromLTWH(20, 80, 160, 40), ts::kWhite); });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(ts::lit(*image, 30, 100));
    EXPECT_TRUE(ts::lit(*image, 170, 100));
    EXPECT_TRUE(ts::dark(*image, 100, 60));
}

TEST(TransformedShapes, AnOvalTurnsAQuarter)
{
    // 160 wide and 40 high, turned upright about its centre.
    auto image = ts::render([](cw::Canvas& c) {
        c.translate(100, 100);
        c.rotate(ts::kQuarter);
        c.drawOval(cw::Rect::fromLTWH(-80, -20, 160, 40), ts::kWhite);
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(ts::lit(*image, 100, 30));
    EXPECT_TRUE(ts::lit(*image, 100, 170));
    EXPECT_TRUE(ts::dark(*image, 30, 100));
    EXPECT_TRUE(ts::dark(*image, 170, 100));
}

TEST(TransformedShapes, AnOvalTurnsAnEighth)
{
    // Its long axis runs down to the right, at 45 degrees.
    auto image = ts::render([](cw::Canvas& c) {
        c.translate(100, 100);
        c.rotate(ts::kQuarter / 2.0f);
        c.drawOval(cw::Rect::fromLTWH(-80, -20, 160, 40), ts::kWhite);
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(ts::lit(*image, 142, 142));
    EXPECT_TRUE(ts::lit(*image, 58, 58));
    EXPECT_TRUE(ts::dark(*image, 142, 58));
    EXPECT_TRUE(ts::dark(*image, 58, 142));
}

TEST(TransformedShapes, ACircleScaledUnevenlyIsAnEllipse)
{
    auto image = ts::render([](cw::Canvas& c) {
        c.translate(100, 100);
        c.scale(2.0f, 1.0f);
        c.drawCircle({0, 0}, 40.0f, ts::kWhite);
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(ts::lit(*image, 170, 100));
    EXPECT_TRUE(ts::lit(*image, 30, 100));
    EXPECT_TRUE(ts::dark(*image, 100, 150));
    EXPECT_TRUE(ts::dark(*image, 100, 50));
}

TEST(TransformedShapes, ARoundedRectTurnsAQuarter)
{
    auto image = ts::render([](cw::Canvas& c) {
        c.translate(100, 100);
        c.rotate(ts::kQuarter);
        c.drawRRect(cw::RRect::fromRectAndRadius(cw::Rect::fromLTWH(-80, -20, 160, 40), 8.0f), ts::kWhite);
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(ts::lit(*image, 100, 30));
    EXPECT_TRUE(ts::lit(*image, 100, 170));
    EXPECT_TRUE(ts::dark(*image, 160, 100));
}

TEST(TransformedShapes, APieTurnsWithTheCanvas)
{
    // 0 to 90 degrees is the lower-right quarter; turned a quarter, the
    // lower-left one.
    auto image = ts::render([](cw::Canvas& c) {
        c.translate(100, 100);
        c.rotate(ts::kQuarter);
        c.drawArc(cw::Rect::fromLTWH(-60, -60, 120, 120), 0.0f, ts::kQuarter, true, ts::kWhite);
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(ts::lit(*image, 70, 130));
    EXPECT_TRUE(ts::dark(*image, 130, 130));
    EXPECT_TRUE(ts::dark(*image, 70, 70));
}

TEST(TransformedShapes, AMirroredOvalIsDrawn)
{
    // Flipped left to right about x = 100: from 20 to 100.
    auto image = ts::render([](cw::Canvas& c) {
        c.translate(100, 100);
        c.scale(-1.0f, 1.0f);
        c.drawOval(cw::Rect::fromLTWH(0, -20, 80, 40), ts::kWhite);
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(ts::lit(*image, 60, 100));
    EXPECT_TRUE(ts::dark(*image, 140, 100));
}

TEST(TransformedShapes, ATurnedStrokedOvalIsHollow)
{
    auto image = ts::render([](cw::Canvas& c) {
        c.translate(100, 100);
        c.rotate(ts::kQuarter);
        cw::Paint ring = cw::Paint::stroked(cw::Color::white(), 6.0f);
        c.drawOval(cw::Rect::fromLTWH(-80, -40, 160, 80), ring);
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(ts::lit(*image, 100, 20));   // the top of the upright ring
    EXPECT_TRUE(ts::lit(*image, 60, 100));   // its left side
    EXPECT_TRUE(ts::dark(*image, 100, 100)); // hollow
    EXPECT_TRUE(ts::dark(*image, 20, 100));  // narrow now: nothing out here
}
