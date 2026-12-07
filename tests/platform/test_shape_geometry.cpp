// Every backend draws the same shapes: an oval is an ellipse (not a
// rounded rectangle), and a stroke is centred on the outline, half inside and
// half outside (as Flutter and Skia draw it). Needs a real GPU
// (BUILD_INTEGRATION_TESTS); runs on whichever backend this platform uses.

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/ui/offscreen_window.hpp>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/paint_context.hpp>
#include <campello_widgets/ui/paint.hpp>
#include <campello_widgets/ui/rrect.hpp>
#include <campello_widgets/widgets/window.hpp>

#include <campello_gpu/device.hpp>
#include <campello_gpu/texture.hpp>

#include <functional>
#include <vector>

namespace cw  = systems::leal::campello_widgets;
namespace gpu = systems::leal::campello_gpu;

// Named, not anonymous: CI's unity build compiles the platform tests
// together, and other files have their own helpers in anonymous namespaces.
namespace shape_geometry_test
{
    class Painter : public cw::RenderBox
    {
    public:
        explicit Painter(std::function<void(cw::Canvas&)> paint) : paint_(std::move(paint)) {}
        void performLayout() override { size_ = cw::Size{constraints_.max_width, constraints_.max_height}; }
        void performPaint(cw::PaintContext& context, const cw::Offset&) override { paint_(context.canvas()); }

    private:
        std::function<void(cw::Canvas&)> paint_;
    };

    // Renders `paint` into a 200x100 transparent frame and returns its alpha
    // channel (bgra8unorm read back), row by row.
    std::vector<uint8_t> renderAlpha(std::function<void(cw::Canvas&)> paint)
    {
        auto device = gpu::Device::createDefaultDevice(nullptr);
        if (!device) return {};
        cw::OffscreenWindowOptions options;
        options.size   = {200.0f, 100.0f};
        options.frames = cw::OffscreenWindowOptions::Frames::manual;
        auto controller = cw::OffscreenWindow::create(options, device);
        auto* window = cw::OffscreenWindow::of(*controller);
        if (!window) return {};
        window->setRootRenderBox(std::make_shared<Painter>(std::move(paint)));
        if (!window->renderFrame()) return {};
        const cw::OffscreenFrame* frame = window->lastFrame();
        if (!frame || frame->width != 200 || frame->height != 100) return {};
        std::vector<uint8_t> bytes(static_cast<size_t>(frame->width) * frame->height * 4);
        if (!frame->texture->download(0, 0, bytes.data(), bytes.size())) return {};
        std::vector<uint8_t> alpha(static_cast<size_t>(frame->width) * frame->height);
        for (size_t i = 0; i < alpha.size(); ++i) alpha[i] = bytes[i * 4 + 3];
        return alpha;
    }

    uint8_t at(const std::vector<uint8_t>& alpha, int x, int y) { return alpha[static_cast<size_t>(y) * 200 + x]; }

    constexpr uint8_t kPainted = 230;
    constexpr uint8_t kEmpty   = 25;
} // namespace shape_geometry_test

namespace sg = shape_geometry_test;

TEST(ShapeGeometry, AWideOvalIsAnEllipseNotAPill)
{
    // 160x60 at (20, 20): an ellipse with semi-axes 80 and 30 around (100, 50).
    const auto alpha = sg::renderAlpha([](cw::Canvas& canvas) {
        canvas.drawOval(cw::Rect::fromLTWH(20, 20, 160, 60), cw::Paint::filled(cw::Color::white()));
    });
    if (alpha.empty()) GTEST_SKIP() << "no GPU device";
    EXPECT_GT(sg::at(alpha, 100, 50), sg::kPainted) << "the centre";
    EXPECT_GT(sg::at(alpha, 100, 22), sg::kPainted) << "just inside the top";
    EXPECT_GT(sg::at(alpha, 24, 50), sg::kPainted) << "just inside the left end";
    // Outside the ellipse (by about 1.5 and 2.4 px), but well inside a pill
    // (a rounded rectangle with radius 30) of the same box.
    EXPECT_LT(sg::at(alpha, 50, 24), sg::kEmpty) << "outside the ellipse, inside a pill";
    EXPECT_LT(sg::at(alpha, 35, 28), sg::kEmpty) << "outside the ellipse, inside a pill";
}

TEST(ShapeGeometry, ACircleStrokeIsCentredOnTheOutline)
{
    // Radius 30, 8 wide: painted from 26 to 34 px from the centre (100, 50).
    const auto alpha = sg::renderAlpha([](cw::Canvas& canvas) {
        canvas.drawCircle(cw::Offset{100, 50}, 30, cw::Paint::stroked(cw::Color::white(), 8));
    });
    if (alpha.empty()) GTEST_SKIP() << "no GPU device";
    EXPECT_GT(sg::at(alpha, 132, 50), sg::kPainted) << "2 px outside the outline";
    EXPECT_GT(sg::at(alpha, 127, 50), sg::kPainted) << "3 px inside the outline";
    EXPECT_LT(sg::at(alpha, 123, 50), sg::kEmpty) << "inside the stroke's inner edge";
    EXPECT_LT(sg::at(alpha, 137, 50), sg::kEmpty) << "outside the stroke's outer edge";
    EXPECT_LT(sg::at(alpha, 100, 50), sg::kEmpty) << "the middle";
}

TEST(ShapeGeometry, AnOvalStrokeIsCentredOnTheOutline)
{
    const auto alpha = sg::renderAlpha([](cw::Canvas& canvas) {
        canvas.drawOval(cw::Rect::fromLTWH(20, 20, 160, 60), cw::Paint::stroked(cw::Color::white(), 8));
    });
    if (alpha.empty()) GTEST_SKIP() << "no GPU device";
    // The top of the ellipse is y = 20: the stroke covers 16 to 24.
    EXPECT_GT(sg::at(alpha, 100, 17), sg::kPainted) << "outside the top";
    EXPECT_GT(sg::at(alpha, 100, 22), sg::kPainted) << "inside the top";
    EXPECT_LT(sg::at(alpha, 100, 13), sg::kEmpty) << "above the stroke";
    EXPECT_LT(sg::at(alpha, 100, 27), sg::kEmpty) << "below the stroke";
}

TEST(ShapeGeometry, ARoundedRectangleStrokeIsCentredOnTheOutline)
{
    const auto alpha = sg::renderAlpha([](cw::Canvas& canvas) {
        canvas.drawRRect(cw::RRect::fromRectAndRadius(cw::Rect::fromLTWH(20, 20, 160, 60), 12),
                         cw::Paint::stroked(cw::Color::white(), 8));
    });
    if (alpha.empty()) GTEST_SKIP() << "no GPU device";
    // The top edge is y = 20, the left x = 20: the stroke covers 16 to 24.
    EXPECT_GT(sg::at(alpha, 100, 17), sg::kPainted) << "outside the top edge";
    EXPECT_GT(sg::at(alpha, 100, 22), sg::kPainted) << "inside the top edge";
    EXPECT_GT(sg::at(alpha, 17, 50), sg::kPainted) << "outside the left edge";
    EXPECT_LT(sg::at(alpha, 100, 13), sg::kEmpty) << "above the stroke";
    EXPECT_LT(sg::at(alpha, 100, 27), sg::kEmpty) << "below the stroke";
}
