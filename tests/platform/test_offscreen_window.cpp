// Integration tests for OffscreenWindow: a window whose surface is a texture.
// Needs a real GPU (BUILD_INTEGRATION_TESTS).

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/ui/offscreen_window.hpp>
#include <campello_widgets/ui/frame_timings.hpp>
#include <campello_widgets/ui/view.hpp>
#include <campello_widgets/ui/post_frame_callbacks.hpp>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/paint_context.hpp>
#include <campello_widgets/ui/paint.hpp>
#include <campello_widgets/widgets/window.hpp>

#include <campello_gpu/device.hpp>
#include <campello_gpu/texture.hpp>
#include <campello_gpu/buffer.hpp>
#include <campello_widgets/ui/renderer.hpp>

#include <algorithm>
#include <cstring>
#include <cmath>
#include <vector>

namespace cw  = systems::leal::campello_widgets;
namespace gpu = systems::leal::campello_gpu;

namespace
{
    // Fills its size red in the top-left quarter and white in the top-right
    // quarter; the bottom half is left undrawn (the clear colour shows).
    class TopHalfBox : public cw::RenderBox
    {
    public:
        void performLayout() override { size_ = cw::Size{constraints_.max_width, constraints_.max_height}; }

        void performPaint(cw::PaintContext& context, const cw::Offset& offset) override
        {
            const float w = size_.width, h = size_.height;
            context.canvas().drawRect(cw::Rect::fromLTWH(offset.x, offset.y, w / 2, h / 2),
                                      cw::Paint::filled(cw::Color::red()));
            context.canvas().drawRect(cw::Rect::fromLTWH(offset.x + w / 2, offset.y, w / 2, h / 2),
                                      cw::Paint::filled(cw::Color::white()));
        }
    };

    struct Pixel { uint8_t r, g, b, a; };

    // Reads a bgra8unorm texture back.
    std::vector<Pixel> readBack(const cw::OffscreenFrame& frame)
    {
        std::vector<uint8_t> bytes(static_cast<size_t>(frame.width) * frame.height * 4);
        if (!frame.texture->download(0, 0, bytes.data(), bytes.size())) return {};
        std::vector<Pixel> pixels(static_cast<size_t>(frame.width) * frame.height);
        for (size_t i = 0; i < pixels.size(); ++i)
            pixels[i] = {bytes[i * 4 + 2], bytes[i * 4 + 1], bytes[i * 4 + 0], bytes[i * 4 + 3]};
        return pixels;
    }

    Pixel at(const std::vector<Pixel>& pixels, const cw::OffscreenFrame& frame, uint32_t x, uint32_t y)
    {
        return pixels[static_cast<size_t>(y) * frame.width + x];
    }

    std::shared_ptr<cw::WindowController> makeWindow(std::shared_ptr<gpu::Device> device, float dpr = 1.0f)
    {
        cw::OffscreenWindowOptions options;
        options.size               = {64.0f, 32.0f};
        options.device_pixel_ratio = dpr;
        options.frames             = cw::OffscreenWindowOptions::Frames::manual;
        return cw::OffscreenWindow::create(options, std::move(device));
    }
} // namespace

TEST(OffscreenWindow, DrawsItsRenderTreeIntoATexture)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    auto controller = makeWindow(device);
    ASSERT_NE(controller, nullptr);
    auto* window = cw::OffscreenWindow::of(*controller);
    ASSERT_NE(window, nullptr);
    EXPECT_FLOAT_EQ(controller->metrics().logical_size.width, 64.0f);

    int frames = 0;
    window->on_frame = [&](const cw::OffscreenFrame&) { ++frames; };
    window->setRootRenderBox(std::make_shared<TopHalfBox>());
    ASSERT_TRUE(window->renderFrame());
    EXPECT_EQ(frames, 1);

    const cw::OffscreenFrame* frame = window->lastFrame();
    ASSERT_NE(frame, nullptr);
    EXPECT_EQ(frame->width, 64u);
    EXPECT_EQ(frame->height, 32u);
    EXPECT_EQ(frame->index, 0u);

    const auto pixels = readBack(*frame);
    ASSERT_FALSE(pixels.empty());
    const Pixel red = at(pixels, *frame, 8, 8);
    EXPECT_GT(red.r, 240); EXPECT_LT(red.g, 15); EXPECT_LT(red.b, 15); EXPECT_GT(red.a, 240);
    const Pixel white = at(pixels, *frame, 56, 8);
    EXPECT_GT(white.r, 240); EXPECT_GT(white.g, 240); EXPECT_GT(white.b, 240);
    // Undrawn: the default clear colour, transparent.
    EXPECT_LT(at(pixels, *frame, 32, 28).a, 15);
}

TEST(OffscreenWindow, TextureIsSizeTimesPixelRatio)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    auto controller = makeWindow(device, 2.0f);
    auto* window = cw::OffscreenWindow::of(*controller);
    ASSERT_NE(window, nullptr);
    window->setRootRenderBox(std::make_shared<TopHalfBox>());
    ASSERT_TRUE(window->renderFrame());
    const cw::OffscreenFrame* frame = window->lastFrame();
    ASSERT_NE(frame, nullptr);
    EXPECT_EQ(frame->width, 128u);
    EXPECT_EQ(frame->height, 64u);
    // Layout is still in logical pixels: the red quarter covers 64x32 physical pixels.
    const auto pixels = readBack(*frame);
    ASSERT_FALSE(pixels.empty());
    EXPECT_GT(at(pixels, *frame, 60, 28).r, 240);
    EXPECT_LT(at(pixels, *frame, 60, 28).g, 15);
    EXPECT_GT(at(pixels, *frame, 68, 28).g, 240);  // white quarter
}

TEST(OffscreenWindow, CyclesThroughTheRing)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    auto controller = makeWindow(device);
    auto* window = cw::OffscreenWindow::of(*controller);
    ASSERT_NE(window, nullptr);
    window->setRootRenderBox(std::make_shared<TopHalfBox>());

    std::vector<std::shared_ptr<gpu::Texture>> textures;
    window->on_frame = [&](const cw::OffscreenFrame& f) { textures.push_back(f.texture); };
    for (int i = 0; i < 4; ++i) ASSERT_TRUE(window->renderFrame());
    ASSERT_EQ(textures.size(), 4u);
    EXPECT_NE(textures[0], textures[1]);
    EXPECT_NE(textures[1], textures[2]);
    EXPECT_EQ(textures[3], textures[0]);  // ring_size 3: the fourth reuses the first
    EXPECT_EQ(window->frameCount(), 4u);
    EXPECT_EQ(window->lastFrame()->index, 3u);
}

TEST(OffscreenWindow, ResizeChangesTheTexture)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    auto controller = makeWindow(device);
    auto* window = cw::OffscreenWindow::of(*controller);
    ASSERT_NE(window, nullptr);
    window->setRootRenderBox(std::make_shared<TopHalfBox>());
    bool metrics_changed = false;
    controller->addListener([&](cw::WindowController::Event e) {
        if (e == cw::WindowController::Event::metrics_changed) metrics_changed = true;
    });
    controller->setSize({100.0f, 50.0f});
    EXPECT_TRUE(metrics_changed);
    ASSERT_TRUE(window->renderFrame());
    EXPECT_EQ(window->lastFrame()->width, 100u);
    EXPECT_EQ(window->lastFrame()->height, 50u);
}

TEST(OffscreenWindow, OfReturnsNullForOtherWindows)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    auto controller = makeWindow(device);
    ASSERT_NE(cw::OffscreenWindow::of(*controller), nullptr);
    controller->destroy();  // no PlatformWindowing here: immediate
    EXPECT_FALSE(controller->isOpen());
    EXPECT_EQ(cw::OffscreenWindow::of(*controller), nullptr);
}

// ---------------------------------------------------------------------------
// Through the Window widget, as apps use it
// ---------------------------------------------------------------------------

namespace
{
    // A run loop for postTask(), drained by hand.
    class QueueWindowing : public cw::PlatformWindowing
    {
    public:
        std::unique_ptr<cw::PlatformWindow> createWindow(const cw::WindowOptions&) override { return nullptr; }
        void postTask(std::function<void()> task) override { tasks.push_back(std::move(task)); }
        void runTasks()
        {
            for (int round = 0; round < 4 && !tasks.empty(); ++round)
            {
                auto pending = std::move(tasks);
                tasks.clear();
                for (auto& t : pending) t();
            }
        }
        std::vector<std::function<void()>> tasks;
    };

    // The main window's tree: a Window widget hosting `content` in `controller`.
    std::shared_ptr<cw::Element> mountHost(cw::View& view, std::shared_ptr<cw::WindowController> controller,
                                           cw::WidgetRef content)
    {
        cw::View::Scope scope(&view);
        auto host = std::make_shared<cw::Window>(std::move(controller), std::move(content));
        auto root = std::make_shared<cw::MediaQuery>(cw::MediaQueryData{}, host)->createElement();
        root->mount(nullptr);
        cw::Element::buildScope();
        return root;
    }

    std::shared_ptr<cw::Container> filled(cw::Color color)
    {
        auto box = std::make_shared<cw::Container>();
        box->color = color;
        return box;
    }

    bool isColor(const Pixel& p, uint8_t r, uint8_t g, uint8_t b)
    {
        auto near = [](uint8_t a, uint8_t e) { return a + 12 >= e && a <= e + 12; };
        return near(p.r, r) && near(p.g, g) && near(p.b, b) && p.a > 240;
    }
} // namespace

TEST(OffscreenWindow, HostsAWindowWidgetSubtree)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    cw::View main_view;
    main_view.makePrimary();

    auto controller = makeWindow(device);
    auto* window = cw::OffscreenWindow::of(*controller);
    ASSERT_NE(window, nullptr);
    auto root = mountHost(main_view, controller, filled(cw::Color::fromRGB(0.0f, 0.0f, 1.0f)));

    ASSERT_TRUE(window->renderFrame());
    const auto pixels = readBack(*window->lastFrame());
    ASSERT_FALSE(pixels.empty());
    EXPECT_TRUE(isColor(at(pixels, *window->lastFrame(), 5, 5), 0, 0, 255));
    EXPECT_TRUE(isColor(at(pixels, *window->lastFrame(), 60, 30), 0, 0, 255));

    {
        cw::View::Scope scope(&main_view);
        root->unmount();
    }
}

TEST(OffscreenWindow, OnDemandFramesFollowRebuilds)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    QueueWindowing windowing;
    cw::PlatformWindowing::setInstance(&windowing);
    cw::View main_view;
    main_view.makePrimary();

    cw::OffscreenWindowOptions options;
    options.size   = {32.0f, 32.0f};
    options.frames = cw::OffscreenWindowOptions::Frames::on_demand;
    auto controller = cw::OffscreenWindow::create(options, device);
    auto* window = cw::OffscreenWindow::of(*controller);
    ASSERT_NE(window, nullptr);
    std::vector<Pixel> seen;
    window->on_frame = [&](const cw::OffscreenFrame& f) {
        const auto pixels = readBack(f);
        if (!pixels.empty()) seen.push_back(at(pixels, f, 16, 16));
    };

    // The app's frame: what the main window's Renderer::buildFrame() ends with.
    auto appFrame = [&] { cw::PostFrameCallbacks::runPending(); windowing.runTasks(); };

    // Mounting hands the subtree to the window, which asks for a frame; it
    // is drawn at the end of the app's next frame, not during the build.
    auto root = mountHost(main_view, controller, filled(cw::Color::red()));
    EXPECT_TRUE(seen.empty());
    appFrame();
    ASSERT_EQ(seen.size(), 1u);
    EXPECT_TRUE(isColor(seen[0], 255, 0, 0));

    // Nothing changed: no new frame.
    appFrame();
    EXPECT_EQ(seen.size(), 1u);

    // A rebuild with new content: one new frame, in the new colour.
    {
        cw::View::Scope scope(&main_view);
        root->update(std::make_shared<cw::MediaQuery>(
            cw::MediaQueryData{}, std::make_shared<cw::Window>(controller, filled(cw::Color::fromRGB(0.0f, 1.0f, 0.0f)))));
        cw::Element::buildScope();
    }
    appFrame();
    ASSERT_EQ(seen.size(), 2u);
    EXPECT_TRUE(isColor(seen[1], 0, 255, 0));

    {
        cw::View::Scope scope(&main_view);
        root->unmount();
    }
    controller->destroy();
    windowing.runTasks();
    cw::PlatformWindowing::setInstance(nullptr);
}

// ---------------------------------------------------------------------------
// Pixel stream (on_pixels)
// ---------------------------------------------------------------------------

namespace
{
    struct Received
    {
        uint64_t index;
        uint32_t width, height, bytes_per_row;
        Pixel    top_left, top_right, bottom;
    };

    // Reads a bgra8unorm pixel out of a padded readback.
    Pixel pixelAt(const cw::OffscreenPixels& p, uint32_t x, uint32_t y)
    {
        const uint8_t* q = p.data + static_cast<size_t>(y) * p.bytes_per_row + x * 4;
        return {q[2], q[1], q[0], q[3]};
    }
} // namespace

TEST(OffscreenWindow, PixelsArriveInFrameOrder)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    auto controller = makeWindow(device);
    auto* window = cw::OffscreenWindow::of(*controller);
    ASSERT_NE(window, nullptr);
    window->setRootRenderBox(std::make_shared<TopHalfBox>());

    std::vector<Received> received;
    window->on_pixels = [&](const cw::OffscreenPixels& p) {
        ASSERT_NE(p.data, nullptr);
        received.push_back({p.index, p.width, p.height, p.bytes_per_row,
                            pixelAt(p, 8, 8), pixelAt(p, 56, 8), pixelAt(p, 32, 28)});
    };
    for (int i = 0; i < 3; ++i) ASSERT_TRUE(window->renderFrame());
    window->pollPixels(/*wait=*/true);

    ASSERT_EQ(received.size() + window->droppedFrames(), 3u);
    ASSERT_FALSE(received.empty());
    for (size_t i = 0; i < received.size(); ++i)
    {
        const Received& r = received[i];
        if (i > 0) EXPECT_GT(r.index, received[i - 1].index);
        EXPECT_EQ(r.width, 64u);
        EXPECT_EQ(r.height, 32u);
        EXPECT_GE(r.bytes_per_row, 64u * 4u);
        EXPECT_EQ(r.bytes_per_row % 256u, 0u);
        EXPECT_GT(r.top_left.r, 240);  EXPECT_LT(r.top_left.g, 15);  EXPECT_LT(r.top_left.b, 15);
        EXPECT_GT(r.top_right.r, 240); EXPECT_GT(r.top_right.g, 240); EXPECT_GT(r.top_right.b, 240);
        EXPECT_LT(r.bottom.a, 15);     // transparent clear
    }
    EXPECT_EQ(received.back().index, 2u);  // the last frame is never dropped
}

TEST(OffscreenWindow, EveryFrameIsDeliveredOrCountedAsDropped)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    cw::OffscreenWindowOptions options;
    options.size      = {64.0f, 32.0f};
    options.frames    = cw::OffscreenWindowOptions::Frames::manual;
    options.ring_size = 2;
    auto controller = cw::OffscreenWindow::create(options, device);
    auto* window = cw::OffscreenWindow::of(*controller);
    ASSERT_NE(window, nullptr);
    window->setRootRenderBox(std::make_shared<TopHalfBox>());

    // A consumer that never polls: only the frames' own start-of-frame polls
    // free the slots, so some frames may be dropped, never waited for.
    size_t delivered = 0;
    window->on_pixels = [&](const cw::OffscreenPixels&) { ++delivered; };
    for (int i = 0; i < 20; ++i) ASSERT_TRUE(window->renderFrame());
    window->pollPixels(/*wait=*/true);
    EXPECT_EQ(delivered + window->droppedFrames(), 20u);
    EXPECT_GE(delivered, 2u);
}

TEST(OffscreenWindow, PixelsFollowAResize)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    auto controller = makeWindow(device, 2.0f);
    auto* window = cw::OffscreenWindow::of(*controller);
    ASSERT_NE(window, nullptr);
    window->setRootRenderBox(std::make_shared<TopHalfBox>());
    std::vector<Received> received;
    window->on_pixels = [&](const cw::OffscreenPixels& p) {
        received.push_back({p.index, p.width, p.height, p.bytes_per_row,
                            pixelAt(p, 4, 4), pixelAt(p, p.width - 4, 4), pixelAt(p, 4, p.height - 4)});
    };
    ASSERT_TRUE(window->renderFrame());
    controller->setSize({100.0f, 50.0f});
    ASSERT_TRUE(window->renderFrame());
    window->pollPixels(/*wait=*/true);
    ASSERT_EQ(received.size(), 2u);
    EXPECT_EQ(received[0].width, 128u);
    EXPECT_EQ(received[0].height, 64u);
    EXPECT_EQ(received[1].width, 200u);
    EXPECT_EQ(received[1].height, 100u);
    EXPECT_GT(received[1].top_left.r, 240);
    EXPECT_GT(received[1].top_right.b, 240);  // white quarter reaches the new right edge
    EXPECT_LT(received[1].bottom.a, 15);
}

// ---------------------------------------------------------------------------
// Float targets: what is drawn above white stays above white
// ---------------------------------------------------------------------------

namespace
{
    float halfToFloat(uint16_t h)
    {
        const uint32_t sign = h >> 15, exponent = (h >> 10) & 31, mantissa = h & 1023;
        float v = exponent == 0  ? std::ldexp(static_cast<float>(mantissa), -24)
                : exponent == 31 ? 65504.0f
                                 : std::ldexp(static_cast<float>(mantissa | 1024), static_cast<int>(exponent) - 25);
        return sign ? -v : v;
    }

    struct FloatPixel { float r, g, b, a; };

    // Reads an rgba16float texture back.
    std::vector<FloatPixel> readBackFloat(const cw::OffscreenFrame& frame)
    {
        std::vector<uint16_t> halves(static_cast<size_t>(frame.width) * frame.height * 4);
        if (!frame.texture->download(0, 0, halves.data(), halves.size() * 2)) return {};
        std::vector<FloatPixel> pixels(static_cast<size_t>(frame.width) * frame.height);
        for (size_t i = 0; i < pixels.size(); ++i)
            pixels[i] = {halfToFloat(halves[i * 4]), halfToFloat(halves[i * 4 + 1]),
                         halfToFloat(halves[i * 4 + 2]), halfToFloat(halves[i * 4 + 3])};
        return pixels;
    }

    float peakOf(const std::vector<FloatPixel>& pixels, uint32_t width, uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1)
    {
        float peak = 0.0f;
        for (uint32_t y = y0; y < y1; ++y)
            for (uint32_t x = x0; x < x1; ++x)
            {
                const FloatPixel& p = pixels[static_cast<size_t>(y) * width + x];
                peak = std::max(peak, std::max(p.r, std::max(p.g, p.b)));
            }
        return peak;
    }

    // Left: a box four times white. Right: text three times white (and,
    // with `bloom`, all of it under a bloom).
    class BrightBox : public cw::RenderBox
    {
    public:
        cw::Color text_color{3.0f, 3.0f, 3.0f, 1.0f};
        bool      bloom = false;

        void performLayout() override { size_ = cw::Size{constraints_.max_width, constraints_.max_height}; }

        void performPaint(cw::PaintContext& context, const cw::Offset& offset) override
        {
            cw::Canvas& canvas = context.canvas();
            if (bloom)
            {
                cw::Paint layer;
                layer.image_filter = cw::ImageFilter::bloom(0.5f, 4.0f, 1.0f);
                canvas.saveLayer(cw::Rect::fromLTWH(offset.x, offset.y, size_.width, size_.height), layer);
            }
            canvas.drawRect(cw::Rect::fromLTWH(offset.x + 4, offset.y + 4, 24, 24),
                            cw::Paint::filled(cw::Color{4.0f, 2.0f, 0.5f, 1.0f}));
            cw::TextSpan span;
            span.text = "HI";
            span.style.font_size = 22.0f;
            span.style.color = text_color;
            canvas.drawText(span, {offset.x + 36, offset.y + 2});
            if (bloom) canvas.restore();
        }
    };

    std::shared_ptr<cw::WindowController> makeFloatWindow(std::shared_ptr<gpu::Device> device,
                                                          gpu::PixelFormat format = gpu::PixelFormat::rgba16float)
    {
        cw::OffscreenWindowOptions options;
        options.size   = {64.0f, 32.0f};
        options.format = format;
        options.frames = cw::OffscreenWindowOptions::Frames::manual;
        return cw::OffscreenWindow::create(options, std::move(device));
    }
} // namespace

TEST(OffscreenWindow, AFloatTargetKeepsShapesAndTextAboveWhite)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    auto controller = makeFloatWindow(device);
    ASSERT_NE(controller, nullptr);
    auto* window = cw::OffscreenWindow::of(*controller);
    window->setRootRenderBox(std::make_shared<BrightBox>());
    ASSERT_TRUE(window->renderFrame());
    const auto pixels = readBackFloat(*window->lastFrame());
    ASSERT_FALSE(pixels.empty());

    const FloatPixel box = pixels[16 * 64 + 16];
    EXPECT_NEAR(box.r, 4.0f, 0.01f);
    EXPECT_NEAR(box.g, 2.0f, 0.01f);
    EXPECT_NEAR(box.b, 0.5f, 0.01f);
    EXPECT_NEAR(box.a, 1.0f, 0.01f);
    // Glyph textures are 8-bit; the text is drawn at a third and brought back up.
    EXPECT_NEAR(peakOf(pixels, 64, 36, 64, 0, 32), 3.0f, 0.05f);
}

TEST(OffscreenWindow, BloomKeepsLightAboveWhiteOnlyInAFloatTarget)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    auto controller = makeFloatWindow(device);
    auto* window = cw::OffscreenWindow::of(*controller);
    auto box = std::make_shared<BrightBox>();
    box->bloom = true;
    window->setRootRenderBox(box);
    ASSERT_TRUE(window->renderFrame());
    const auto pixels = readBackFloat(*window->lastFrame());
    ASSERT_FALSE(pixels.empty());
    // The box (4x white) plus its own glow.
    EXPECT_GT(pixels[16 * 64 + 16].r, 4.0f);
    EXPECT_LE(pixels[16 * 64 + 16].a, 1.0f);
    // The glow spills past the box, over nothing.
    EXPECT_GT(pixels[16 * 64 + 30].r, 0.05f);

    // An 8-bit target: at most white, valid premultiplied.
    auto narrow = makeFloatWindow(device, gpu::PixelFormat::bgra8unorm);
    auto* window8 = cw::OffscreenWindow::of(*narrow);
    window8->setRootRenderBox(box);
    ASSERT_TRUE(window8->renderFrame());
    const auto pixels8 = readBack(*window8->lastFrame());
    ASSERT_FALSE(pixels8.empty());
    for (const Pixel& p : pixels8)
    {
        ASSERT_LE(p.r, p.a);
        ASSERT_LE(p.g, p.a);
        ASSERT_LE(p.b, p.a);
    }
}

TEST(OffscreenWindow, TextAboveWhiteDrawsAsWhiteInAnEightBitTarget)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    std::vector<Pixel> drawn[2];
    for (int i = 0; i < 2; ++i)
    {
        auto controller = makeWindow(device);
        auto* window = cw::OffscreenWindow::of(*controller);
        auto box = std::make_shared<BrightBox>();
        box->text_color = i == 0 ? cw::Color::white() : cw::Color{3.0f, 3.0f, 3.0f, 1.0f};
        window->setRootRenderBox(box);
        ASSERT_TRUE(window->renderFrame());
        drawn[i] = readBack(*window->lastFrame());
        ASSERT_FALSE(drawn[i].empty());
    }
    // Same coverage, same white: only the colour's range differs.
    for (size_t i = 0; i < drawn[0].size(); ++i)
    {
        const Pixel a = drawn[0][i], b = drawn[1][i];
        ASSERT_NEAR(a.r, b.r, 1) << i;
        ASSERT_NEAR(a.a, b.a, 1) << i;
    }
}

// ---- wide colour (DisplayOptions::wide_color) -----------------------------

namespace
{
    // Display P3's reddest red and greenest green, as extended-range sRGB
    // (P3 to linear, to linear sRGB, back to the sRGB curve with its sign):
    // what a wide-colour app draws to show them.
    constexpr cw::Color kP3Red{1.0931f, -0.2266f, -0.1500f, 1.0f};
    constexpr cw::Color kP3Green{-0.5113f, 1.0182f, -0.3107f, 1.0f};

    uint16_t floatToHalf(float f)   // normal values only (all these are)
    {
        uint32_t u;
        std::memcpy(&u, &f, 4);
        const uint32_t sign = (u >> 16) & 0x8000u;
        const int32_t  exp  = int32_t((u >> 23) & 0xffu) - 127 + 15;
        const uint32_t mant = u & 0x7fffffu;
        if (exp <= 0) return uint16_t(sign);
        uint32_t h = sign | (uint32_t(exp) << 10) | (mant >> 13);
        if (mant & 0x1000u) ++h;   // round to nearest
        return uint16_t(h);
    }

    // Left: P3 red as a colour. Right: P3 green from a 16-bit float image,
    // the way a wide-colour app draws its own picture.
    class OutsideSrgbBox : public cw::RenderBox
    {
    public:
        std::shared_ptr<gpu::Texture> image;
        void performLayout() override { size_ = cw::Size{constraints_.max_width, constraints_.max_height}; }
        void performPaint(cw::PaintContext& context, const cw::Offset& offset) override
        {
            context.canvas().drawRect(cw::Rect::fromLTWH(offset.x, offset.y, 32, 32), cw::Paint::filled(kP3Red));
            context.canvas().drawImage(image, cw::Rect::fromLTWH(0, 0, 1, 1), cw::Rect::fromLTWH(offset.x + 32, offset.y, 32, 32),
                                       cw::FilterQuality::none);
        }
    };
} // namespace

TEST(OffscreenWindow, AFloatTargetKeepsColoursOutsideSrgb)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    auto image = device->createTexture(gpu::TextureType::tt2d, gpu::PixelFormat::rgba16float, 4, 4, 1, 1, 1,
                                       static_cast<gpu::TextureUsage>(static_cast<int>(gpu::TextureUsage::textureBinding) |
                                                                     static_cast<int>(gpu::TextureUsage::copyDst)));
    ASSERT_NE(image, nullptr);
    std::vector<uint16_t> halves;
    for (int i = 0; i < 16; ++i)
        for (float v : {kP3Green.r, kP3Green.g, kP3Green.b, kP3Green.a}) halves.push_back(floatToHalf(v));
    ASSERT_TRUE(image->upload(0, halves.size() * 2, halves.data()));

    auto controller = makeFloatWindow(device);
    ASSERT_NE(controller, nullptr);
    auto* window = cw::OffscreenWindow::of(*controller);
    auto box = std::make_shared<OutsideSrgbBox>();
    box->image = image;
    window->setRootRenderBox(box);
    ASSERT_TRUE(window->renderFrame());
    const auto pixels = readBackFloat(*window->lastFrame());
    ASSERT_FALSE(pixels.empty());

    // Below 0 and above 1 kept, within a half float's step.
    const FloatPixel red = pixels[16 * 64 + 16];
    EXPECT_NEAR(red.r, kP3Red.r, 0.002f);
    EXPECT_NEAR(red.g, kP3Red.g, 0.002f);
    EXPECT_NEAR(red.b, kP3Red.b, 0.002f);
    const FloatPixel green = pixels[16 * 64 + 48];
    EXPECT_NEAR(green.r, kP3Green.r, 0.002f);
    EXPECT_NEAR(green.g, kP3Green.g, 0.002f);
    EXPECT_NEAR(green.b, kP3Green.b, 0.002f);
}

TEST(WideColor, OffByDefault)
{
    EXPECT_FALSE(cw::DisplayOptions::wide_color);
    EXPECT_FALSE(cw::DisplayOptions::wide_color_active);
}

// The app's own asynchronous results on the device arrive with a window's
// frame, and not with one of a renderer told not to deliver them.
TEST(GpuResults, ArriveWithTheFrame)
{
    auto device = gpu::Device::createDefaultDevice(nullptr);
    if (!device) GTEST_SKIP() << "no GPU device";
    uint8_t in[16] = {1, 2, 3}, out[16] = {};
    auto buffer = device->createBuffer(sizeof(in), static_cast<gpu::BufferUsage>(
        static_cast<int>(gpu::BufferUsage::copyDst) | static_cast<int>(gpu::BufferUsage::mapRead)), in);
    ASSERT_NE(buffer, nullptr);
    int results = 0;
    buffer->downloadAsync(0, sizeof(out), out, [&](bool ok) { results += ok; });
    device->waitForIdle();

    cw::Renderer renderer(device, std::make_shared<TopHalfBox>(), cw::Color::black());
    renderer.setDeliversGpuResults(false);
    renderer.buildFrame(64, 64);
    EXPECT_EQ(results, 0);
    renderer.setDeliversGpuResults(true);
    renderer.buildFrame(64, 64);
    EXPECT_EQ(results, 1);
    EXPECT_EQ(out[2], 3);
}
