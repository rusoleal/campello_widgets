// A registered font (font_registry.hpp) measures and draws the same on every
// backend: its advances and line metrics, synthetic bold, letter spacing.
// Needs a real GPU (BUILD_INTEGRATION_TESTS); the test font is JetBrains Mono
// Regular (tests/fonts/, SIL OFL): 1000 units per em, every glyph 600 wide,
// hhea ascender 1020 and descender -300, no bold face.

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/ui/font_registry.hpp>
#include <campello_widgets/ui/offscreen_window.hpp>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/paint_context.hpp>
#include <campello_widgets/ui/text_system.hpp>
#include <campello_widgets/widgets/window.hpp>

#include <campello_gpu/device.hpp>
#include <campello_gpu/texture.hpp>

#include "test_font_data.hpp"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <vector>

namespace cw  = systems::leal::campello_widgets;
namespace gpu = systems::leal::campello_gpu;

// Named, not anonymous: CI's unity build compiles the platform tests together.
namespace registered_font_test
{
    constexpr const char* kFamily = "Registered Font Test Mono";

    void registerOnce()
    {
        static const bool ok = cw::registerFont({std::begin(kTestFontData), std::end(kTestFontData)}, kFamily).ok();
        ASSERT_TRUE(ok);
    }

    cw::TextStyle style(float size, bool bold = false, float letter_spacing = 0.0f)
    {
        cw::TextStyle s;
        s.font_family = kFamily;
        s.font_size = size;
        s.color = cw::Color::white();
        s.font_weight = bold ? cw::FontWeight::bold : cw::FontWeight::normal;
        s.letter_spacing = letter_spacing;
        return s;
    }

    // Measures during layout (the text system asks the active backend then,
    // off Apple) and paints during paint.
    class Probe : public cw::RenderBox
    {
    public:
        std::function<void()>            on_layout;
        std::function<void(cw::Canvas&)> on_paint;
        void performLayout() override
        {
            size_ = cw::Size{constraints_.max_width, constraints_.max_height};
            if (on_layout) on_layout();
        }
        void performPaint(cw::PaintContext& context, const cw::Offset&) override
        {
            if (on_paint) on_paint(context.canvas());
        }
    };

    struct Frame { uint32_t width = 0, height = 0; std::vector<uint8_t> alpha; };

    // Lays out and paints `probe` into a 400x100 transparent frame; the
    // frame's alpha channel, or nothing without a GPU.
    std::optional<Frame> render(std::shared_ptr<Probe> probe)
    {
        auto device = gpu::Device::createDefaultDevice(nullptr);
        if (!device) return std::nullopt;
        cw::OffscreenWindowOptions options;
        options.size   = {400.0f, 100.0f};
        options.frames = cw::OffscreenWindowOptions::Frames::manual;
        auto controller = cw::OffscreenWindow::create(options, device);
        auto* window = cw::OffscreenWindow::of(*controller);
        if (!window) return std::nullopt;
        window->setRootRenderBox(probe);
        if (!window->renderFrame()) return std::nullopt;
        const cw::OffscreenFrame* f = window->lastFrame();
        if (!f) return std::nullopt;
        std::vector<uint8_t> bytes(static_cast<size_t>(f->width) * f->height * 4);
        if (!f->texture->download(0, 0, bytes.data(), bytes.size())) return std::nullopt;
        Frame frame{f->width, f->height, std::vector<uint8_t>(static_cast<size_t>(f->width) * f->height)};
        for (size_t i = 0; i < frame.alpha.size(); ++i) frame.alpha[i] = bytes[i * 4 + 3];
        return frame;
    }

    struct Ink { int left = -1, right = -1, top = -1, bottom = -1; long total = 0; };

    Ink ink(const Frame& f)
    {
        Ink k;
        for (uint32_t y = 0; y < f.height; ++y)
            for (uint32_t x = 0; x < f.width; ++x)
            {
                const uint8_t a = f.alpha[static_cast<size_t>(y) * f.width + x];
                k.total += a;
                if (a < 128) continue;
                if (k.left < 0 || static_cast<int>(x) < k.left) k.left = static_cast<int>(x);
                if (static_cast<int>(x) > k.right) k.right = static_cast<int>(x);
                if (k.top < 0 || static_cast<int>(y) < k.top) k.top = static_cast<int>(y);
                if (static_cast<int>(y) > k.bottom) k.bottom = static_cast<int>(y);
            }
        return k;
    }

    std::optional<Ink> drawn(const std::string& text, const cw::TextStyle& s)
    {
        auto probe = std::make_shared<Probe>();
        probe->on_paint = [&](cw::Canvas& canvas) { canvas.drawText(cw::TextSpan{text, s}, cw::Offset{10, 10}); };
        auto frame = render(probe);
        if (!frame) return std::nullopt;
        return ink(*frame);
    }
}

namespace rft = registered_font_test;

TEST(RegisteredFont, MeasuresWithItsOwnAdvancesAndLineMetrics)
{
    rft::registerOnce();
    cw::TextMetrics plain, spaced;
    auto probe = std::make_shared<rft::Probe>();
    probe->on_layout = [&] {
        plain  = cw::TextSystem::instance().measure(cw::TextSpan{"MMMM", rft::style(20)});
        spaced = cw::TextSystem::instance().measure(cw::TextSpan{"MMMM", rft::style(20, false, 2)});
    };
    // A frame with nothing drawn isn't rendered at all.
    probe->on_paint = [](cw::Canvas& canvas) {
        canvas.drawRect(cw::Rect::fromLTWH(0, 0, 4, 4), cw::Paint::filled(cw::Color::white()));
    };
    if (!rft::render(probe)) GTEST_SKIP() << "no GPU device";
    // 600 units at 20 px: 12 px a glyph.
    EXPECT_NEAR(plain.width, 48.0f, 0.5f);
    EXPECT_NEAR(plain.ascent, 20.4f, 0.01f);
    EXPECT_NEAR(plain.descent, 6.0f, 0.01f);
    EXPECT_NEAR(plain.leading, 0.0f, 0.01f);
    EXPECT_NEAR(spaced.width, 48.0f + 4 * 2.0f, 0.5f) << "2 px after each of the 4 letters";
}

TEST(RegisteredFont, DrawsItsOwnGlyphsNotAFallback)
{
    rft::registerOnce();
    // Ten M's, 24 px apart at 40 px: the ink spans 9 advances plus one M.
    const auto k = rft::drawn("MMMMMMMMMM", rft::style(40));
    if (!k) GTEST_SKIP() << "no GPU device";
    ASSERT_GE(k->left, 0) << "nothing drawn";
    const int width = k->right - k->left + 1;
    EXPECT_GT(width, 9 * 24 + 14);
    EXPECT_LT(width, 9 * 24 + 26) << "a proportional fallback's M is far wider";
    // The baseline at ascent (40.8 px) below the top: capitals' ink ends there.
    EXPECT_NEAR(k->bottom + 1, 10 + 40.8f, 2.0f);
}

TEST(RegisteredFont, BoldWithoutABoldFaceIsSynthesized)
{
    rft::registerOnce();
    const auto regular = rft::drawn("MMMMMMMMMM", rft::style(40));
    const auto bold = rft::drawn("MMMMMMMMMM", rft::style(40, true));
    if (!regular || !bold) GTEST_SKIP() << "no GPU device";
    EXPECT_GT(bold->total, regular->total * 1.15) << "thicker strokes: more ink";
    // Advances unchanged: the same span, give or take the thicker outline.
    EXPECT_NEAR(bold->left, regular->left, 2);
    EXPECT_NEAR(bold->right, regular->right, 3);
}

TEST(RegisteredFont, LetterSpacingSpreadsTheGlyphs)
{
    rft::registerOnce();
    const auto plain = rft::drawn("MMMMMMMMMM", rft::style(40));
    const auto spaced = rft::drawn("MMMMMMMMMM", rft::style(40, false, 10));
    if (!plain || !spaced) GTEST_SKIP() << "no GPU device";
    const int grew = (spaced->right - spaced->left) - (plain->right - plain->left);
    EXPECT_NEAR(grew, 9 * 10, 3) << "10 px between each of the 10 glyphs";
    EXPECT_NEAR(spaced->left, plain->left, 2) << "spacing goes after each glyph, not before the first";
}

TEST(RegisteredFont, PlainTextSkipsTheMacsSmoothingForSystemFontsToo)
{
    // A system font (the platform's default): with platform_smoothing off it
    // draws like a registered font, without macOS's smoothing, which
    // thickens stems; elsewhere the flag changes nothing.
    cw::TextStyle smoothed;
    smoothed.font_size = 32;
    smoothed.color = cw::Color::white();
#if defined(__APPLE__)
    smoothed.font_family = "Menlo";
#endif
    cw::TextStyle plain = smoothed;
    plain.platform_smoothing = false;
    EXPECT_NE(cw::TextSpanHash{}(cw::TextSpan{"a", smoothed}), cw::TextSpanHash{}(cw::TextSpan{"a", plain}))
        << "cached apart";
    const auto a = rft::drawn("Hamburgefonts", smoothed);
    const auto b = rft::drawn("Hamburgefonts", plain);
    if (!a || !b) GTEST_SKIP() << "no GPU device";
    ASSERT_GT(a->total, 0) << "nothing drawn";
#if defined(__APPLE__) && TARGET_OS_OSX
    EXPECT_LT(b->total, a->total * 0.97) << "thinner without smoothing";
#else
    EXPECT_EQ(b->total, a->total);
#endif
    EXPECT_NEAR(b->left, a->left, 1);
    EXPECT_NEAR(b->right, a->right, 1) << "the same advances";
}
