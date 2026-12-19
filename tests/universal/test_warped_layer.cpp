// Canvas::saveLayerWarped() and quadWarp(): a picture drawn flat, then put on
// four corners in perspective (a corner pin for a projector at an angle).
#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/custom_painter.hpp>
#include <campello_widgets/ui/quad_warp.hpp>
#include <campello_widgets/widgets/raw_custom_paint.hpp>

#include <cmath>
#include <functional>
#include <optional>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

namespace warped_layer_test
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

    std::optional<cwt::TestImage> render(std::function<void(cw::Canvas&)> paint)
    {
        cwt::WidgetTester tester({kSize, kSize});
        tester.pumpWidget(cw::RawCustomPaint::create(std::make_shared<Painter>(std::move(paint))));
        return tester.renderToImage(cw::Color::black());
    }

    bool red(const cwt::TestImage& image, float x, float y)
    {
        const auto p = image.at(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
        return p[0] > 200 && p[1] < 60 && p[2] < 60;
    }
    bool white(const cwt::TestImage& image, float x, float y)
    {
        const auto p = image.at(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
        return p[0] > 200 && p[1] > 200 && p[2] > 200;
    }
    bool dark(const cwt::TestImage& image, float x, float y)
    {
        const auto p = image.at(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
        return p[0] < 40 && p[1] < 40 && p[2] < 40;
    }

    // A keystone: the top edge narrower than the bottom, as a projector
    // tilted up throws it.
    const std::array<cw::Offset, 4> kKeystone{cw::Offset{60, 20}, cw::Offset{140, 20},
                                              cw::Offset{190, 180}, cw::Offset{10, 180}};
    const cw::Rect kPicture = cw::Rect::fromLTWH(0, 0, 100, 100);
}
namespace wl = warped_layer_test;

TEST(QuadWarp, CornersLandOnCorners)
{
    const cw::Rect from = cw::Rect::fromLTWH(10, 20, 300, 150);
    const std::array<cw::Offset, 4> to{cw::Offset{5, 7}, cw::Offset{290, 30}, cw::Offset{310, 200}, cw::Offset{-20, 160}};
    const cw::Offset corners[4]{{10, 20}, {310, 20}, {310, 170}, {10, 170}};
    for (int i = 0; i < 4; ++i)
    {
        const auto p = cw::warpPoint(from, to, corners[i]);
        ASSERT_TRUE(p.has_value());
        EXPECT_NEAR(p->x, to[static_cast<std::size_t>(i)].x, 1e-3f) << i;
        EXPECT_NEAR(p->y, to[static_cast<std::size_t>(i)].y, 1e-3f) << i;
        const auto back = cw::unwarpPoint(from, to, *p);
        ASSERT_TRUE(back.has_value());
        EXPECT_NEAR(back->x, corners[i].x, 1e-2f);
        EXPECT_NEAR(back->y, corners[i].y, 1e-2f);
    }
    // The matrix gives the same point, after the divide by w.
    const auto m = cw::quadWarp(from, to);
    ASSERT_TRUE(m.has_value());
    const auto v = *m * systems::leal::vector_math::Vector4<float>(160.0f, 95.0f, 0.0f, 1.0f);
    const auto p = cw::warpPoint(from, to, {160.0f, 95.0f});
    EXPECT_NEAR(v.x() / v.w(), p->x, 1e-3f);
    EXPECT_NEAR(v.y() / v.w(), p->y, 1e-3f);
}

TEST(QuadWarp, TheCentreLandsWhereTheDiagonalsCross)
{
    // A perspective map, not two affine triangles: the picture's centre
    // goes to the quad's diagonals' crossing, not the midpoint of one.
    const auto c = cw::warpPoint(wl::kPicture, wl::kKeystone, {50.0f, 50.0f});
    ASSERT_TRUE(c.has_value());
    // Diagonals (60,20)-(190,180) and (140,20)-(10,180) cross at x = 100,
    // y = 20 + 160 * 40/130 (similar triangles: the top is 80 wide, the
    // bottom 180).
    EXPECT_NEAR(c->x, 100.0f, 1e-3f);
    EXPECT_NEAR(c->y, 20.0f + 160.0f * (80.0f / 260.0f), 1e-2f);
}

TEST(QuadWarp, AnInsideOutQuadIsRefused)
{
    const std::array<cw::Offset, 4> crossed{cw::Offset{0, 0}, cw::Offset{100, 100}, cw::Offset{100, 0}, cw::Offset{0, 100}};
    EXPECT_FALSE(cw::quadWarp(wl::kPicture, crossed).has_value());
    const std::array<cw::Offset, 4> flat{cw::Offset{0, 0}, cw::Offset{50, 0}, cw::Offset{100, 0}, cw::Offset{0, 100}};
    EXPECT_FALSE(cw::quadWarp(wl::kPicture, flat).has_value());
    EXPECT_FALSE(cw::quadWarp(cw::Rect::fromLTWH(0, 0, 0, 10), wl::kKeystone).has_value());
    // Mirrored is fine: the corners still go round one way.
    const std::array<cw::Offset, 4> mirrored{cw::Offset{100, 0}, cw::Offset{0, 0}, cw::Offset{0, 100}, cw::Offset{100, 100}};
    EXPECT_TRUE(cw::quadWarp(wl::kPicture, mirrored).has_value());
}

TEST(WarpedLayer, APictureLandsOnItsCorners)
{
    // A red picture with a white dot in its centre, put on a keystone.
    auto image = wl::render([](cw::Canvas& c) {
        c.saveLayerWarped(wl::kPicture, wl::kKeystone);
        c.drawRect(wl::kPicture, cw::Paint::filled(cw::Color::fromRGBA(1, 0, 0, 1)));
        c.drawRect(cw::Rect::fromLTWH(46, 46, 8, 8), cw::Paint::filled(cw::Color::white()));
        c.restore();
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(wl::red(*image, 100, 25)) << "near the top edge";
    EXPECT_TRUE(wl::red(*image, 20, 175)) << "the bottom-left corner, stretched";
    EXPECT_TRUE(wl::red(*image, 180, 175));
    EXPECT_TRUE(wl::dark(*image, 30, 25)) << "outside the narrow top";
    EXPECT_TRUE(wl::dark(*image, 170, 25));
    EXPECT_TRUE(wl::dark(*image, 100, 190)) << "below the bottom";
    // The dot: where the diagonals cross (y about 69), not halfway down (100).
    EXPECT_TRUE(wl::white(*image, 100, 69));
    EXPECT_TRUE(wl::red(*image, 100, 100));
}

TEST(WarpedLayer, ThePictureReachesEveryCorner)
{
    // Clipped content (a clip the size of the picture) fills the layer to
    // its far edges, however much a corner stretches it.
    const std::array<cw::Offset, 4> stretched{cw::Offset{50, 0}, cw::Offset{150, 0},
                                              cw::Offset{200, 200}, cw::Offset{0, 200}};
    auto image = wl::render([&](cw::Canvas& c) {
        c.saveLayerWarped(cw::Rect::fromLTWH(0, 0, 200, 200), stretched);
        c.save();
        c.clipRect(cw::Rect::fromLTWH(0, 0, 200, 200));
        c.drawRect(cw::Rect::fromLTWH(0, 0, 200, 200), cw::Paint::filled(cw::Color::fromRGBA(1, 0, 0, 1)));
        c.restore();
        c.restore();
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(wl::red(*image, 3, 197)) << "the bottom-left corner";
    EXPECT_TRUE(wl::red(*image, 197, 197)) << "the bottom-right corner";
    EXPECT_TRUE(wl::red(*image, 100, 198)) << "the bottom edge";
    EXPECT_TRUE(wl::red(*image, 148, 3)) << "the top-right corner";
    EXPECT_TRUE(wl::dark(*image, 20, 3));
}

TEST(WarpedLayer, EffectsAreDrawnBeforeTheWarp)
{
    // A layer inside the warped one (an opacity group) is part of the flat
    // picture: it warps with it.
    auto image = wl::render([](cw::Canvas& c) {
        c.saveLayerWarped(wl::kPicture, wl::kKeystone);
        c.saveLayer(wl::kPicture, cw::Paint::filled(cw::Color::fromRGBA(1, 1, 1, 0.5f)));
        c.drawRect(wl::kPicture, cw::Paint::filled(cw::Color::white()));
        c.restore();
        c.restore();
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    const auto p = image->at(100, 100);
    EXPECT_NEAR(p[0], 128, 12) << "half white, inside the quad";
    EXPECT_TRUE(wl::dark(*image, 30, 25));
}

TEST(WarpedLayer, AnInsideOutQuadDrawsFlat)
{
    auto image = wl::render([](cw::Canvas& c) {
        const std::array<cw::Offset, 4> crossed{cw::Offset{0, 0}, cw::Offset{200, 200}, cw::Offset{200, 0}, cw::Offset{0, 200}};
        c.saveLayerWarped(wl::kPicture, crossed);
        c.drawRect(wl::kPicture, cw::Paint::filled(cw::Color::fromRGBA(1, 0, 0, 1)));
        c.restore();
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(wl::red(*image, 50, 50));
    EXPECT_TRUE(wl::dark(*image, 150, 150));
}
