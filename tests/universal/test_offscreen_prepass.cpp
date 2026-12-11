// Offscreen work before the pass (OFFSCREEN_PREPASS_PROPOSAL.md): blurred
// shapes, text glows, box shadows, layers, gradient fills (shader masks) and
// rounded clips are made before the render pass they're drawn into begins,
// so drawing them doesn't end and restart it.
#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/custom_painter.hpp>
#include <campello_widgets/ui/renderer.hpp>
#include <campello_widgets/widgets/raw_custom_paint.hpp>

#include <functional>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

namespace
{
    class Painter final : public cw::CustomPainter
    {
    public:
        explicit Painter(std::function<void(cw::Canvas&, cw::Size)> f) : f_(std::move(f)) {}
        void paint(cw::Canvas& canvas, cw::Size size) override { f_(canvas, size); }
        bool shouldRepaint(const cw::CustomPainter&) const override { return true; }

    private:
        std::function<void(cw::Canvas&, cw::Size)> f_;
    };

    int red(const cwt::TestImage& image, int x, int y)
    {
        return image.at(static_cast<uint32_t>(x), static_cast<uint32_t>(y))[0];
    }

    // Four glowing rounded rects in a row (20..50, 70..100, ...) and a box
    // shadow under a 60x30 box at (20, 70).
    void glowsAndShadow(cw::Canvas& canvas, cw::Size)
    {
        cw::Paint glow = cw::Paint::filled(cw::Color::white());
        glow.mask_blur_sigma = 6.0f;
        for (int i = 0; i < 4; ++i)
            canvas.drawRRect(cw::RRect::fromRectAndRadius(
                cw::Rect::fromLTWH(20.0f + 50.0f * static_cast<float>(i), 20.0f, 30.0f, 30.0f), 4.0f), glow);
        cw::Path shadow;
        shadow.addRRect(cw::RRect::fromRectAndRadius(cw::Rect::fromLTWH(20, 70, 60, 30), 6.0f));
        canvas.drawShadow(shadow, cw::Color::white(), 8.0f, false);
        cw::TextStyle s;
        s.font_size = 24.0f;
        s.color = cw::Color::white();
        s.withShadow({cw::Color{1, 0, 0, 1}, {}, 8.0f});
        canvas.drawText(cw::TextSpan{"I", s}, {140, 75});
    }
}

TEST(OffscreenPrepass, BlurredShapesAndShadowsDontRestartThePass)
{
    cwt::WidgetTester tester({240.0f, 120.0f});
    tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>(glowsAndShadow)));
    auto image = tester.renderToImage(cw::Color::black());
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    ASSERT_NE(tester.renderer(), nullptr);
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0);

    // Still drawn, and still blurred: bright inside, lit just outside the shape.
    EXPECT_GT(red(*image, 35, 35), 150);
    EXPECT_GT(red(*image, 17, 35), 20);
    EXPECT_LT(red(*image, 17, 35), red(*image, 35, 35));
    EXPECT_GT(red(*image, 185, 35), 150);  // the fourth one too
    EXPECT_GT(red(*image, 50, 104), 10);   // the shadow spreads below its box

    // The next frame draws the same, again without restarts.
    auto again = tester.renderToImage(cw::Color::black());
    ASSERT_TRUE(again);
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0);
    EXPECT_EQ(red(*again, 17, 35), red(*image, 17, 35));
}

TEST(OffscreenPrepass, ALayerAndWhatItHoldsDontRestartThePass)
{
    // The layer is made before the pass it's drawn into (step 3), and the
    // glows inside it before the layer's own pass.
    cwt::WidgetTester tester({240.0f, 120.0f});
    tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>([](cw::Canvas& canvas, cw::Size size) {
        cw::Paint half;
        half.color = cw::Color{1, 1, 1, 0.5f};
        canvas.saveLayer(cw::Rect::fromLTWH(0, 0, 240, 120), half);
        glowsAndShadow(canvas, size);
        canvas.restore();
    })));
    auto image = tester.renderToImage(cw::Color::black());
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    ASSERT_NE(tester.renderer(), nullptr);
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0);
    EXPECT_GT(red(*image, 35, 35), 60);   // drawn, at half opacity
    EXPECT_GT(red(*image, 17, 35), 8);    // and blurred
    EXPECT_LT(red(*image, 17, 35), red(*image, 35, 35));
}

TEST(OffscreenPrepass, GradientsAndRoundedClipsDontRestartThePass)
{
    cwt::WidgetTester tester({240.0f, 120.0f});
    tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>([](cw::Canvas& canvas, cw::Size) {
        // A gradient fill is a shader mask.
        cw::Paint gradient = cw::Paint::filled(cw::Color::white());
        gradient.shader = cw::Shader{cw::LinearGradient{
            .begin = {20.0f, 0.0f}, .end = {80.0f, 0.0f},
            .colors = {cw::Color{1, 0, 0, 1}, cw::Color{0, 0, 1, 1}}}};
        canvas.drawRect(cw::Rect::fromLTWH(20, 20, 60, 60), gradient);

        // A rounded clip holding a glow.
        canvas.save();
        canvas.clipRRect(cw::RRect::fromRectAndRadius(cw::Rect::fromLTWH(120, 20, 80, 80), 30.0f));
        cw::Paint fill = cw::Paint::filled(cw::Color{1, 0, 0, 1});
        canvas.drawRect(cw::Rect::fromLTWH(100, 0, 120, 120), fill);
        cw::Paint glow = cw::Paint::filled(cw::Color{0, 1, 0, 1});
        glow.mask_blur_sigma = 4.0f;
        canvas.drawRect(cw::Rect::fromLTWH(150, 50, 20, 20), glow);
        canvas.restore();
    })));
    auto image = tester.renderToImage(cw::Color::black());
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0);

    EXPECT_GT(red(*image, 24, 50), 180);                 // the gradient: red on the left,
    EXPECT_GT(image->at(76, 50)[2], 120);                // turning blue to the right
    EXPECT_GT(image->at(76, 50)[2], image->at(24, 50)[2] + 80);
    EXPECT_LT(red(*image, 76, 50), red(*image, 24, 50) - 80);
    EXPECT_GT(red(*image, 160, 25), 200);                // the clip: its inside drawn
    EXPECT_LT(red(*image, 123, 23), 40);                 // its rounded corner cut
    EXPECT_LT(red(*image, 110, 60), 5);                  // nothing outside it
    EXPECT_GT(image->at(160, 60)[1], 150);               // the glow inside it
    EXPECT_GT(image->at(146, 60)[1], 10);                // blurred

    auto again = tester.renderToImage(cw::Color::black());
    ASSERT_TRUE(again);
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0);
    EXPECT_EQ(red(*again, 123, 23), red(*image, 123, 23));
}

// A frame's glows share one atlas (step 6): each must still blur alone,
// nothing of a wide one reaching its neighbours.
TEST(OffscreenPrepass, GlowsSharingAnAtlasDontBleedIntoEachOther)
{
    cwt::WidgetTester tester({300.0f, 120.0f});
    tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>([](cw::Canvas& canvas, cw::Size) {
        cw::Paint wide = cw::Paint::filled(cw::Color{1, 0, 0, 1});
        wide.mask_blur_sigma = 16.0f;  // reaches ~48 px
        canvas.drawRect(cw::Rect::fromLTWH(20, 40, 40, 40), wide);
        for (int i = 0; i < 3; ++i)
        {
            cw::Paint narrow = cw::Paint::filled(cw::Color{0, 1, 0, 1});
            narrow.mask_blur_sigma = 2.0f + 2.0f * static_cast<float>(i);
            canvas.drawRect(cw::Rect::fromLTWH(160.0f + 45.0f * static_cast<float>(i), 50, 20, 20), narrow);
        }
    })));
    auto image = tester.renderToImage(cw::Color::black());
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 0);
    EXPECT_GT(red(*image, 40, 60), 100);                 // the wide glow
    EXPECT_GT(red(*image, 85, 60), 5);                   // spreading
    for (int i = 0; i < 3; ++i)
    {
        const int cx = 170 + 45 * i;
        EXPECT_GT(image->at(static_cast<uint32_t>(cx), 60)[1], 100) << "glow " << i;
        EXPECT_LT(red(*image, cx, 60), 2) << "glow " << i;  // nothing of the red one here
        EXPECT_LT(image->at(static_cast<uint32_t>(cx), 15)[1], 2) << "glow " << i;  // nor of each other
    }
}

// A glow its transform shrinks is drawn and blurred at its size on screen,
// not at the full pixel ratio: it comes out as the same glow drawn at that
// size (a blur sigma is in pixels at the pixel ratio, so half of it).
TEST(OffscreenPrepass, AShrunkGlowLooksLikeOneDrawnAtItsSize)
{
    auto glows = [](float scale) {
        return [scale](cw::Canvas& canvas, cw::Size) {
            cw::Paint glow = cw::Paint::filled(cw::Color{1, 0, 0, 1});
            glow.mask_blur_sigma = 6.0f * scale;
            for (int i = 0; i < 4; ++i)
                canvas.drawRRect(cw::RRect::fromRectAndRadius(
                    cw::Rect::fromLTWH(scale * (40.0f + 100.0f * static_cast<float>(i)), 40.0f * scale,
                                       60.0f * scale, 60.0f * scale), 8.0f * scale), glow);
        };
    };
    cwt::WidgetTester shrunk_tester({240.0f, 120.0f});
    shrunk_tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>([&](cw::Canvas& canvas, cw::Size size) {
        canvas.save();
        canvas.scale(0.5f, 0.5f);
        glows(1.0f)(canvas, size);
        canvas.restore();
    })));
    auto shrunk = shrunk_tester.renderToImage(cw::Color::black());
    if (!shrunk) GTEST_SKIP() << "no GPU device or draw backend";
    cwt::WidgetTester sized_tester({240.0f, 120.0f});
    sized_tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>(glows(0.5f))));
    auto sized = sized_tester.renderToImage(cw::Color::black());
    ASSERT_TRUE(sized);

    EXPECT_GT(red(*shrunk, 35, 35), 150);  // the first glow, at half size
    EXPECT_GT(red(*shrunk, 18, 35), 5);    // blurred
    EXPECT_LT(red(*shrunk, 18, 35), red(*shrunk, 35, 35));
    int worst = 0;
    for (uint32_t y = 0; y < shrunk->height; ++y)
        for (uint32_t x = 0; x < shrunk->width; ++x)
            worst = std::max(worst, std::abs(red(*shrunk, int(x), int(y)) - red(*sized, int(x), int(y))));
    EXPECT_LE(worst, 2);
}

// Glows in a layer drawn at another scale than the pixel ratio's (the
// layer is shrunk) share the layer walk's atlas: drawn, in their cells.
TEST(OffscreenPrepass, GlowsInAShrunkLayerAreDrawn)
{
    cwt::WidgetTester tester({240.0f, 120.0f});
    tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>([](cw::Canvas& canvas, cw::Size) {
        canvas.scale(0.5f, 0.5f);
        canvas.saveLayer(cw::Rect::fromLTWH(0, 0, 480, 240), cw::Paint::filled(cw::Color::white()));
        cw::Paint glow = cw::Paint::filled(cw::Color{1, 0, 0, 1});
        glow.mask_blur_sigma = 6.0f;
        for (int i = 0; i < 4; ++i)
            canvas.drawRRect(cw::RRect::fromRectAndRadius(
                cw::Rect::fromLTWH(40.0f + 100.0f * static_cast<float>(i), 40.0f, 60.0f, 60.0f), 8.0f), glow);
        canvas.restore();
    })));
    auto image = tester.renderToImage(cw::Color::black());
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    for (int i = 0; i < 4; ++i)
    {
        const int cx = 35 + 50 * i;
        EXPECT_GT(red(*image, cx, 35), 150) << "glow " << i;
        EXPECT_GT(red(*image, cx - 17, 35), 5) << "glow " << i;  // blurred
        EXPECT_LT(red(*image, cx, 90), 5) << "glow " << i;       // and nowhere else
    }
}
