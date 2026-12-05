// WidgetTester::renderToImage(): the tester's tree drawn with the platform's
// GPU backend and read back. Needs a real GPU (BUILD_INTEGRATION_TESTS).

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/key.hpp>
#include <campello_widgets/widgets/gesture_detector.hpp>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

namespace
{
    std::shared_ptr<cw::Container> filled(cw::Color color, float w, float h)
    {
        auto c = std::make_shared<cw::Container>();
        c->color = color;
        c->width = w;
        c->height = h;
        return c;
    }

    bool near(const std::array<uint8_t, 4>& p, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255)
    {
        auto close = [](uint8_t v, uint8_t e) { return v + 12 >= e && v <= e + 12; };
        return close(p[0], r) && close(p[1], g) && close(p[2], b) && close(p[3], a);
    }

    // Tapping toggles the box between red and blue.
    class Toggle;
    class ToggleState : public cw::State<Toggle>
    {
    public:
        cw::WidgetRef build(cw::BuildContext&) override
        {
            auto tap = std::make_shared<cw::GestureDetector>();
            tap->on_tap = [this] { setState([this] { blue_ = !blue_; }); };
            tap->child  = filled(blue_ ? cw::Color::blue() : cw::Color::red(), 40.0f, 40.0f);
            return cw::Align::create(cw::Alignment::topLeft(), tap);
        }
    private:
        bool blue_ = false;
    };
    class Toggle : public cw::StatefulWidget
    {
    public:
        std::unique_ptr<cw::StateBase> createState() const override { return std::make_unique<ToggleState>(); }
    };
} // namespace

TEST(WidgetTesterGpu, RenderToImageDrawsTheTree)
{
    cwt::WidgetTester tester({64.0f, 32.0f});
    tester.pumpWidget(cw::Align::create(cw::Alignment::topLeft(), filled(cw::Color::red(), 32.0f, 16.0f)));
    auto image = tester.renderToImage();
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_EQ(image->width, 64u);
    EXPECT_EQ(image->height, 32u);
    EXPECT_TRUE(near(image->at(4, 4), 255, 0, 0));
    EXPECT_TRUE(near(image->at(40, 4), 0, 0, 0, 0));   // transparent background
    EXPECT_TRUE(near(image->at(4, 24), 0, 0, 0, 0));

    auto on_white = tester.renderToImage(cw::Color::white());
    ASSERT_TRUE(on_white.has_value());
    EXPECT_TRUE(near(on_white->at(40, 4), 255, 255, 255));
}

TEST(WidgetTesterGpu, RenderToImageAtTwiceThePixelRatio)
{
    cwt::WidgetTester tester({64.0f, 32.0f}, 2.0f);
    tester.pumpWidget(cw::Align::create(cw::Alignment::topLeft(), filled(cw::Color::red(), 32.0f, 16.0f)));
    auto image = tester.renderToImage();
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_EQ(image->width, 128u);
    EXPECT_EQ(image->height, 64u);
    EXPECT_TRUE(near(image->at(60, 28), 255, 0, 0));     // inside 64x32 physical
    EXPECT_TRUE(near(image->at(68, 28), 0, 0, 0, 0));
}

TEST(WidgetTesterGpu, ImagesFollowInput)
{
    cwt::WidgetTester tester({64.0f, 64.0f});
    tester.pumpWidget(std::make_shared<Toggle>());
    auto before = tester.renderToImage();
    if (!before) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(near(before->at(20, 20), 255, 0, 0));

    tester.tap({20.0f, 20.0f});
    tester.pump();
    auto after = tester.renderToImage();
    ASSERT_TRUE(after.has_value());
    EXPECT_TRUE(near(after->at(20, 20), 0, 0, 255));
}

// A tester that drew on the GPU leaves no dangling backend behind: the next
// one lays out text without it (it used to call into the deleted backend).
TEST(WidgetTesterGpu, TheNextTesterLaysOutTextAfterOneRendered)
{
    {
        cwt::WidgetTester tester({64.0f, 32.0f});
        tester.pumpWidget(cw::Align::create(cw::Alignment::topLeft(), std::make_shared<cw::Text>("drawn")));
        if (!tester.renderToImage()) GTEST_SKIP() << "no GPU device or draw backend";
    }
    cwt::WidgetTester next({64.0f, 32.0f});
    next.pumpWidget(cw::Align::create(cw::Alignment::topLeft(), std::make_shared<cw::Text>("measured")));
    EXPECT_NE(next.findText("measured"), nullptr);
    EXPECT_EQ(cw::RenderObject::activeBackend(), nullptr);
}

namespace
{
    // Paints `image` over its whole size.
    class PaintImage : public cw::CustomPainter
    {
    public:
        explicit PaintImage(std::shared_ptr<const cw::PixelImage> image) : image_(std::move(image)) {}
        void paint(cw::Canvas& canvas, cw::Size size) override
        {
            canvas.drawPixelImage(image_, cw::Rect::fromLTWH(0, 0, 1, 1), cw::Rect::fromLTWH(0, 0, size.width, size.height),
                             cw::FilterQuality::none);
        }
        bool shouldRepaint(const cw::CustomPainter&) const override { return true; }
    private:
        std::shared_ptr<const cw::PixelImage> image_;
    };

    // Left half red, right half blue.
    std::shared_ptr<const cw::PixelImage> redBlue()
    {
        return cw::PixelImage::fromRgba(2, 1, {255, 0, 0, 255, 0, 0, 255, 255});
    }

    cw::WidgetRef imageBox(std::shared_ptr<const cw::PixelImage> image)
    {
        return cw::Align::create(cw::Alignment::topLeft(),
            cw::SizedBox::create(32.0f, 16.0f, cw::RawCustomPaint::create(std::make_shared<PaintImage>(std::move(image)))));
    }
} // namespace

TEST(WidgetTesterGpu, APixelImageDrawsWithoutATexture)
{
    cwt::WidgetTester tester({64.0f, 32.0f});
    tester.pumpWidget(imageBox(redBlue()));
    auto image = tester.renderToImage();
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_TRUE(near(image->at(4, 8), 255, 0, 0));
    EXPECT_TRUE(near(image->at(28, 8), 0, 0, 255));
}

TEST(WidgetTesterGpu, OnePixelImageDrawsOnTwoDevices)
{
    // Each tester has its own GPU device: the same image is uploaded to each,
    // and drawn again on one device from its cached texture.
    auto shared = redBlue();
    {
        cwt::WidgetTester first({64.0f, 32.0f});
        first.pumpWidget(imageBox(shared));
        auto a = first.renderToImage();
        if (!a) GTEST_SKIP() << "no GPU device or draw backend";
        EXPECT_TRUE(near(a->at(28, 8), 0, 0, 255));
        a = first.renderToImage();
        ASSERT_TRUE(a);
        EXPECT_TRUE(near(a->at(4, 8), 255, 0, 0));
    }
    cwt::WidgetTester second({64.0f, 32.0f});
    second.pumpWidget(imageBox(shared));
    auto b = second.renderToImage();
    ASSERT_TRUE(b);
    EXPECT_TRUE(near(b->at(4, 8), 255, 0, 0));
    EXPECT_TRUE(near(b->at(28, 8), 0, 0, 255));
}
