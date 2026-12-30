// Layers composite with their blend mode (LAYER_BLENDING_PROPOSAL.md item 1),
// BlendMode::screen (item 2), and masks made of a layer inside a layer, all
// made before the pass they're drawn into (item 4).
#include <gtest/gtest.h>
#include <cstdio>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/custom_painter.hpp>
#include <campello_widgets/ui/renderer.hpp>
#include <campello_widgets/widgets/raw_custom_paint.hpp>

#include <cstdlib>
#include <functional>
#include <optional>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

namespace blending_test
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

    constexpr float kW = 200.0f, kH = 100.0f;
    const cw::Rect kAll = cw::Rect::fromLTWH(0, 0, kW, kH);

    std::array<uint8_t, 4> px(const cwt::TestImage& image, int x, int y)
    {
        return image.at(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
    }

    bool near(std::array<uint8_t, 4> got, std::array<int, 3> want, int tolerance = 3)
    {
        for (int c = 0; c < 3; ++c)
            if (std::abs(static_cast<int>(got[static_cast<size_t>(c)]) - want[static_cast<size_t>(c)]) > tolerance)
                return false;
        return true;
    }

    std::optional<cwt::TestImage> render(cwt::WidgetTester& tester, std::function<void(cw::Canvas&)> paint)
    {
        tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>(std::move(paint))));
        return tester.renderToImage(cw::Color::black());
    }

    cw::Paint withMode(cw::BlendMode mode)
    {
        cw::Paint p;
        p.blend_mode = mode;
        return p;
    }

    // Red on the left half, a layer with green over the middle.
    void halfRedThenLayer(cw::Canvas& canvas, cw::BlendMode mode)
    {
        canvas.drawRect(cw::Rect::fromLTWH(0, 0, 100, kH), cw::Paint::filled(cw::Color{1, 0, 0, 1}));
        canvas.saveLayer(kAll, withMode(mode));
        canvas.drawRect(cw::Rect::fromLTWH(50, 0, 100, kH), cw::Paint::filled(cw::Color{0, 1, 0, 1}));
        canvas.restore();
    }

    // A white box masked by a layer holding a circle: `mode` dstIn shows the
    // box only inside the circle, dstOut only outside it.
    void maskedBox(cw::Canvas& canvas, cw::BlendMode mode)
    {
        canvas.saveLayer(kAll, cw::Paint{});
        canvas.drawRect(cw::Rect::fromLTWH(20, 20, 160, 60), cw::Paint::filled(cw::Color::white()));
        canvas.saveLayer(kAll, withMode(mode));
        canvas.drawCircle({100, 50}, 25.0f, cw::Paint::filled(cw::Color::white()));
        canvas.restore();
        canvas.restore();
    }
}
namespace bt = blending_test;

TEST(LayerBlending, SourceOverIsUnchanged)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto image = bt::render(tester, [](cw::Canvas& c) { bt::halfRedThenLayer(c, cw::BlendMode::srcOver); });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(bt::near(bt::px(*image, 25, 50), {255, 0, 0}));
    EXPECT_TRUE(bt::near(bt::px(*image, 75, 50), {0, 255, 0}));
    EXPECT_TRUE(bt::near(bt::px(*image, 125, 50), {0, 255, 0}));
    EXPECT_TRUE(bt::near(bt::px(*image, 175, 50), {0, 0, 0}));
}

TEST(LayerBlending, PlusAndScreenLighten)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto plus = bt::render(tester, [](cw::Canvas& c) { bt::halfRedThenLayer(c, cw::BlendMode::plus); });
    if (!plus) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(bt::near(bt::px(*plus, 75, 50), {255, 255, 0}));
    EXPECT_TRUE(bt::near(bt::px(*plus, 125, 50), {0, 255, 0}));

    // Screen: half grey over half grey is 1 - 0.5 * 0.5 = 0.75.
    auto screen = bt::render(tester, [](cw::Canvas& c) {
        c.drawRect(bt::kAll, cw::Paint::filled(cw::Color{0.5f, 0.5f, 0.5f, 1}));
        c.saveLayer(bt::kAll, bt::withMode(cw::BlendMode::screen));
        c.drawRect(cw::Rect::fromLTWH(100, 0, 100, bt::kH), cw::Paint::filled(cw::Color{0.5f, 0.5f, 0.5f, 1}));
        c.restore();
    });
    ASSERT_TRUE(screen);
    const int grey = bt::px(*screen, 50, 50)[0];
    EXPECT_NEAR(bt::px(*screen, 150, 50)[0], 255 - (255 - grey) * (255 - grey) / 255, 6);
    EXPECT_GT(bt::px(*screen, 150, 50)[0], grey + 40);
}

TEST(LayerBlending, DestinationInAndOutMask)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto in = bt::render(tester, [](cw::Canvas& c) { bt::maskedBox(c, cw::BlendMode::dstIn); });
    if (!in) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(bt::near(bt::px(*in, 100, 50), {255, 255, 255}));  // inside the circle
    EXPECT_TRUE(bt::near(bt::px(*in, 40, 50), {0, 0, 0}));         // box, outside it
    EXPECT_TRUE(bt::near(bt::px(*in, 100, 10), {0, 0, 0}));        // neither

    auto out = bt::render(tester, [](cw::Canvas& c) { bt::maskedBox(c, cw::BlendMode::dstOut); });
    ASSERT_TRUE(out);
    EXPECT_TRUE(bt::near(bt::px(*out, 100, 50), {0, 0, 0}));        // the hole
    EXPECT_TRUE(bt::near(bt::px(*out, 40, 50), {255, 255, 255}));  // the rest of the box
    EXPECT_TRUE(bt::near(bt::px(*out, 100, 10), {0, 0, 0}));
}

TEST(LayerBlending, AMaskedLayerDoesntRestartThePass)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto image = bt::render(tester, [](cw::Canvas& c) {
        bt::maskedBox(c, cw::BlendMode::dstIn);
        // A mask in a mask.
        c.saveLayer(bt::kAll, cw::Paint{});
        bt::maskedBox(c, cw::BlendMode::dstOut);
        c.saveLayer(bt::kAll, bt::withMode(cw::BlendMode::dstIn));
        c.drawRect(cw::Rect::fromLTWH(0, 0, 100, bt::kH), cw::Paint::filled(cw::Color::white()));
        c.restore();
        c.restore();
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    ASSERT_NE(tester.renderer(), nullptr);
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0);
    EXPECT_TRUE(bt::near(bt::px(*image, 40, 50), {255, 255, 255}));   // the outer mask keeps the left
    EXPECT_TRUE(bt::near(bt::px(*image, 160, 50), {0, 0, 0}));        // and drops the right
    EXPECT_TRUE(bt::near(bt::px(*image, 100, 50), {255, 255, 255}));  // the first box's circle
}

// A layer inside a layer: the outer one used to end at the inner one's end,
// and what followed was lost.
TEST(LayerBlending, ALayerInsideALayerIsDrawn)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto img = bt::render(tester, [](cw::Canvas& c) {
        c.saveLayer(bt::kAll, cw::Paint{});
        c.drawRect(cw::Rect::fromLTWH(20, 20, 160, 60), cw::Paint::filled(cw::Color::white()));
        c.saveLayer(bt::kAll, cw::Paint{});
        c.drawCircle({100, 50}, 25.0f, cw::Paint::filled(cw::Color{1, 0, 0, 1}));
        c.restore();
        c.restore();
    });
    if (!img) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(bt::near(bt::px(*img, 100, 50), {255, 0, 0}));    // the inner layer's circle
    EXPECT_TRUE(bt::near(bt::px(*img, 40, 50), {255, 255, 255}));  // the outer one's box
}

namespace blending_test
{
    cw::Paint withFilter(cw::ColorFilter filter, cw::BlendMode mode = cw::BlendMode::srcOver)
    {
        cw::Paint p;
        p.blend_mode   = mode;
        p.color_filter = filter;
        return p;
    }

    // Red, green and blue bars, in a layer with `paint`.
    void bars(cw::Canvas& canvas, const cw::Paint& paint)
    {
        canvas.saveLayer(kAll, paint);
        canvas.drawRect(cw::Rect::fromLTWH(0, 0, 60, kH), cw::Paint::filled(cw::Color{1, 0, 0, 1}));
        canvas.drawRect(cw::Rect::fromLTWH(60, 0, 60, kH), cw::Paint::filled(cw::Color{0, 1, 0, 1}));
        canvas.drawRect(cw::Rect::fromLTWH(120, 0, 60, kH), cw::Paint::filled(cw::Color{0, 0, 1, 1}));
        canvas.restore();
    }
}

TEST(ColorMatrix, IdentityChangesNothing)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto plain = bt::render(tester, [](cw::Canvas& c) { bt::bars(c, cw::Paint{}); });
    if (!plain) GTEST_SKIP() << "no GPU device or draw backend";
    auto identity = bt::render(tester, [](cw::Canvas& c) {
        bt::bars(c, bt::withFilter(cw::ColorFilter::matrix({1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0})));
    });
    ASSERT_TRUE(identity);
    for (int x : {30, 90, 150, 190})
        EXPECT_TRUE(bt::near(bt::px(*identity, x, 50),
                             {bt::px(*plain, x, 50)[0], bt::px(*plain, x, 50)[1], bt::px(*plain, x, 50)[2]}, 1))
            << "at x " << x;
}

TEST(ColorMatrix, GreyscaleAndInvertMapEveryPixel)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto grey = bt::render(tester, [](cw::Canvas& c) { bt::bars(c, bt::withFilter(cw::ColorFilter::greyscale())); });
    if (!grey) GTEST_SKIP() << "no GPU device or draw backend";
    // Rec. 709 weights, on the stored values.
    EXPECT_TRUE(bt::near(bt::px(*grey, 30, 50), {54, 54, 54}, 4));
    EXPECT_TRUE(bt::near(bt::px(*grey, 90, 50), {182, 182, 182}, 4));
    EXPECT_TRUE(bt::near(bt::px(*grey, 150, 50), {18, 18, 18}, 4));

    auto inverted = bt::render(tester, [](cw::Canvas& c) {
        bt::bars(c, bt::withFilter(cw::ColorFilter::matrix(
                        {-1, 0, 0, 0, 1, 0, -1, 0, 0, 1, 0, 0, -1, 0, 1, 0, 0, 0, 1, 0})));
    });
    ASSERT_TRUE(inverted);
    EXPECT_TRUE(bt::near(bt::px(*inverted, 30, 50), {0, 255, 255}));
    EXPECT_TRUE(bt::near(bt::px(*inverted, 190, 50), {0, 0, 0}));  // nothing drawn: still transparent
}

TEST(ColorMatrix, LuminanceToAlphaMakesALumaMask)
{
    // A white box, through a mask that is white on the left and dark grey
    // on the right: full on the left, faint on the right.
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto image = bt::render(tester, [](cw::Canvas& c) {
        c.saveLayer(bt::kAll, cw::Paint{});
        c.drawRect(bt::kAll, cw::Paint::filled(cw::Color::white()));
        c.saveLayer(bt::kAll, bt::withFilter(cw::ColorFilter::luminanceToAlpha(), cw::BlendMode::dstIn));
        c.drawRect(cw::Rect::fromLTWH(0, 0, 100, bt::kH), cw::Paint::filled(cw::Color::white()));
        c.drawRect(cw::Rect::fromLTWH(100, 0, 100, bt::kH), cw::Paint::filled(cw::Color{0.2f, 0.2f, 0.2f, 1}));
        c.restore();
        c.restore();
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(bt::near(bt::px(*image, 50, 50), {255, 255, 255}));
    EXPECT_TRUE(bt::near(bt::px(*image, 150, 50), {51, 51, 51}, 4));
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0);
}

TEST(ColorMatrix, OnAShapeItMapsItsColour)
{
    const cw::Color c = cw::ColorFilter::greyscale().applyMatrix(cw::Color{1, 0, 0, 0.5f});
    EXPECT_NEAR(c.r, 0.2126f, 1e-5f);
    EXPECT_NEAR(c.b, 0.2126f, 1e-5f);
    EXPECT_NEAR(c.a, 0.5f, 1e-5f);
    const cw::Color luma = cw::ColorFilter::luminanceToAlpha().applyMatrix(cw::Color{0, 1, 0, 1});
    EXPECT_NEAR(luma.a, 0.7152f, 1e-5f);
    EXPECT_EQ(luma.r, 0.0f);
    // A mode filter is untouched by applyMatrix.
    const cw::Color same = cw::ColorFilter::mode(cw::Color::white(), cw::BlendMode::srcIn).applyMatrix(c);
    EXPECT_EQ(same, c);
}

namespace blending_test
{
    cw::WidgetRef painted(std::function<void(cw::Canvas&)> f)
    {
        return cw::RawCustomPaint::create(std::make_shared<Painter>(std::move(f)));
    }

    cw::WidgetRef box()
    {
        return painted([](cw::Canvas& c) {
            c.drawRect(cw::Rect::fromLTWH(20, 20, 160, 60), cw::Paint::filled(cw::Color::white()));
        });
    }

    cw::WidgetRef circle(cw::Color colour = cw::Color::white())
    {
        return painted([colour](cw::Canvas& c) { c.drawCircle({100, 50}, 25.0f, cw::Paint::filled(colour)); });
    }
}

TEST(MaskWidget, AlphaInvertedAndLuma)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    tester.pumpWidget(cw::mw<cw::Mask>(bt::circle(), bt::box()));
    auto alpha = tester.renderToImage(cw::Color::black());
    if (!alpha) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(bt::near(bt::px(*alpha, 100, 50), {255, 255, 255}));
    EXPECT_TRUE(bt::near(bt::px(*alpha, 40, 50), {0, 0, 0}));
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0);

    tester.pumpWidget(cw::mw<cw::Mask>(bt::circle(), bt::box(), cw::MaskMode::alpha, true));
    auto inverted = tester.renderToImage(cw::Color::black());
    ASSERT_TRUE(inverted);
    EXPECT_TRUE(bt::near(bt::px(*inverted, 100, 50), {0, 0, 0}));
    EXPECT_TRUE(bt::near(bt::px(*inverted, 40, 50), {255, 255, 255}));

    // A dark grey but opaque mask: alpha lets it all through, luma little.
    tester.pumpWidget(cw::mw<cw::Mask>(bt::circle(cw::Color{0.2f, 0.2f, 0.2f, 1}), bt::box(), cw::MaskMode::luma));
    auto luma = tester.renderToImage(cw::Color::black());
    ASSERT_TRUE(luma);
    EXPECT_TRUE(bt::near(bt::px(*luma, 100, 50), {51, 51, 51}, 4));
    EXPECT_TRUE(bt::near(bt::px(*luma, 40, 50), {0, 0, 0}));
}

TEST(ColorFilteredWidget, GreysItsChild)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto filtered = std::make_shared<cw::ColorFiltered>();
    filtered->filter = cw::ColorFilter::greyscale();
    filtered->child = bt::painted([](cw::Canvas& c) { c.drawRect(bt::kAll, cw::Paint::filled(cw::Color{0, 1, 0, 1})); });
    tester.pumpWidget(filtered);
    auto image = tester.renderToImage(cw::Color::black());
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(bt::near(bt::px(*image, 100, 50), {182, 182, 182}, 4));
}

// Modes that blend with what's under the layer (ADVANCED_BLEND_MODES_PROPOSAL.md
// item 2): the pass is split, what's under the layer copied, and the
// composite reads it. Checked against blendColors(), the CPU reference.
#include "ui/blend_colors.hpp"

namespace blending_test
{
    const cw::Color kUnder{0.6f, 0.4f, 0.5f, 1};
    const cw::Color kOver{0.2f, 0.8f, 0.5f, 1};

    // kUnder on the left half; a layer with `mode` (and `opacity`) and kOver
    // from x 50 to 150, so over kUnder, then over the black clear colour.
    void underThenBlended(cw::Canvas& canvas, cw::BlendMode mode, float opacity = 1.0f)
    {
        canvas.drawRect(cw::Rect::fromLTWH(0, 0, 100, kH), cw::Paint::filled(kUnder));
        cw::Paint layer = withMode(mode);
        layer.color.a = opacity;
        canvas.saveLayer(kAll, layer);
        canvas.drawRect(cw::Rect::fromLTWH(50, 0, 100, kH), cw::Paint::filled(kOver));
        canvas.restore();
    }

    cw::Color colourAt(const cwt::TestImage& image, int x, int y)
    {
        const auto p = px(image, x, y);
        return cw::Color{p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f};
    }

    std::array<int, 3> bytes(const cw::Color& c)
    {
        return {static_cast<int>(std::lround(c.r * 255.0f)), static_cast<int>(std::lround(c.g * 255.0f)),
                static_cast<int>(std::lround(c.b * 255.0f))};
    }

    const char* name(cw::BlendMode mode)
    {
        static const char* names[] = {"overlay", "darken", "lighten", "colorDodge", "colorBurn", "hardLight",
                                      "softLight", "difference", "exclusion", "multiply", "hue", "saturation",
                                      "color", "luminosity"};
        return names[static_cast<int>(mode) - static_cast<int>(cw::BlendMode::overlay)];
    }
}

TEST(LayerBlending, EveryModeThatReadsTheDestinationMatchesTheFormula)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    for (int m = static_cast<int>(cw::BlendMode::overlay); m <= static_cast<int>(cw::BlendMode::luminosity); ++m)
    {
        const auto mode = static_cast<cw::BlendMode>(m);
        SCOPED_TRACE(bt::name(mode));
        auto image = bt::render(tester, [mode](cw::Canvas& c) { bt::underThenBlended(c, mode); });
        if (!image) GTEST_SKIP() << "no GPU device or draw backend";
        // What was drawn, as stored, is what the layer blends with.
        const cw::Color under = bt::colourAt(*image, 25, 50);
        const cw::Color black = bt::colourAt(*image, 175, 50);
        EXPECT_TRUE(bt::near(bt::px(*image, 25, 50), bt::bytes(bt::kUnder)));
        const auto over = bt::bytes(cw::blendColors(bt::kOver, under, mode));
        EXPECT_TRUE(bt::near(bt::px(*image, 75, 50), over, 4))
            << "got " << int(bt::px(*image, 75, 50)[0]) << "," << int(bt::px(*image, 75, 50)[1]) << ","
            << int(bt::px(*image, 75, 50)[2]) << " want " << over[0] << "," << over[1] << "," << over[2];
        const auto onBlack = bt::bytes(cw::blendColors(bt::kOver, black, mode));
        EXPECT_TRUE(bt::near(bt::px(*image, 125, 50), onBlack, 4)) << "over the clear colour";
        // Where the layer is clear, what's under it shows as it was.
        EXPECT_TRUE(bt::near(bt::px(*image, 175, 50), {0, 0, 0}));
    }
}

TEST(LayerBlending, AHalfOpaqueMultiplyIsHalfWay)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto image = bt::render(tester, [](cw::Canvas& c) { bt::underThenBlended(c, cw::BlendMode::multiply, 0.5f); });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    const cw::Color under = bt::colourAt(*image, 25, 50);
    cw::Color half = bt::kOver;
    half.a = 0.5f;
    EXPECT_TRUE(bt::near(bt::px(*image, 75, 50), bt::bytes(cw::blendColors(half, under, cw::BlendMode::multiply)), 4));
}

TEST(LayerBlending, AModeThatReadsTheDestinationWorksInsideALayer)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto flat = bt::render(tester, [](cw::Canvas& c) { bt::underThenBlended(c, cw::BlendMode::difference); });
    if (!flat) GTEST_SKIP() << "no GPU device or draw backend";
    auto nested = bt::render(tester, [](cw::Canvas& c) {
        c.saveLayer(bt::kAll, cw::Paint{});
        bt::underThenBlended(c, cw::BlendMode::difference);
        c.restore();
    });
    ASSERT_TRUE(nested);
    for (int x : {25, 75, 125, 175})
    {
        const auto a = bt::px(*flat, x, 50);
        EXPECT_TRUE(bt::near(bt::px(*nested, x, 50), {a[0], a[1], a[2]}, 2)) << "x " << x;
    }
}

TEST(LayerBlending, OnlyAFrameWithSuchAModeRestartsThePass)
{
    cwt::WidgetTester tester({bt::kW, bt::kH});
    auto plain = bt::render(tester, [](cw::Canvas& c) { bt::underThenBlended(c, cw::BlendMode::screen); });
    if (!plain) GTEST_SKIP() << "no GPU device or draw backend";
    ASSERT_NE(tester.renderer(), nullptr);
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0);
    auto blended = bt::render(tester, [](cw::Canvas& c) { bt::underThenBlended(c, cw::BlendMode::multiply); });
    ASSERT_TRUE(blended);
    ASSERT_NE(tester.renderer()->drawBackend(), nullptr);
    const bool in_place = tester.renderer()->drawBackend()->compositesInPlace(cw::BlendMode::multiply);
    RecordProperty("path", in_place ? "in place" : "copy");
    std::printf("blended layers here: %s\n", in_place ? "in place (framebuffer fetch or blending hardware)" : "copy the target");
    if (in_place)
        EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0) << "in place: no split";
    else
        EXPECT_EQ(tester.renderer()->renderPassRestarts(), 1) << "one split, for the one layer";
}
