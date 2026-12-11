// Offscreen work before the main pass (OFFSCREEN_PREPASS_PROPOSAL.md):
// blurred shapes, text glows and box shadows are made before the frame's
// render pass begins, so drawing them doesn't end and restart it.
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

TEST(OffscreenPrepass, ALayerRestartsThePassOnceWhateverItHolds)
{
    // The layer itself still ends and restarts the pass it's drawn into
    // (once); the glows inside it are prepared before the layer's own pass.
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
    EXPECT_EQ(tester.renderer()->renderPassRestarts(), 1);
    EXPECT_GT(red(*image, 35, 35), 60);   // drawn, at half opacity
    EXPECT_GT(red(*image, 17, 35), 8);    // and blurred
    EXPECT_LT(red(*image, 17, 35), red(*image, 35, 35));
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
