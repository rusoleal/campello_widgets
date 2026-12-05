// App fragment programs (FragmentProgram / FragmentShader), compiled from
// tests/platform/shaders/*.slang by campello_widgets_add_fragment_program(),
// drawn on the GPU and read back; and ImageFilter::bloom, built on them.
// Needs BUILD_INTEGRATION_TESTS; runs where the backend has fragment
// programs (Metal, Vulkan, WebGPU).

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/custom_painter.hpp>
#include <campello_widgets/widgets/raw_custom_paint.hpp>

#include "test_halve_program.h"
#include "test_halves_program.h"
#include "test_invert_program.h"
#include "test_uniforms_program.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <optional>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

namespace fragment_program_tests
{
#if defined(_WIN32)
    constexpr bool kBackendRunsPrograms = false;  // D3D12: later
#else
    constexpr bool kBackendRunsPrograms = true;   // Metal, Vulkan, WebGPU
#endif

    class Painter final : public cw::CustomPainter
    {
    public:
        explicit Painter(std::function<void(cw::Canvas&, cw::Size)> f) : f_(std::move(f)) {}
        void paint(cw::Canvas& canvas, cw::Size size) override { f_(canvas, size); }
        bool shouldRepaint(const cw::CustomPainter&) const override { return true; }

    private:
        std::function<void(cw::Canvas&, cw::Size)> f_;
    };

    std::optional<cwt::TestImage> render(cw::Size size, cw::WidgetRef widget)
    {
        cwt::WidgetTester tester(size);
        tester.pumpWidget(std::move(widget));
        auto image = tester.renderToImage(cw::Color::black());
        if (!image) return std::nullopt;
        return *image;
    }

    std::optional<cwt::TestImage> paint(cw::Size size, std::function<void(cw::Canvas&, cw::Size)> f)
    {
        return render(size, cw::RawCustomPaint::create(std::make_shared<Painter>(std::move(f))));
    }

    std::shared_ptr<cw::FragmentProgram> program(const cw::FragmentProgramDesc& desc)
    {
        auto p = cw::FragmentProgram::fromDesc(desc);
        EXPECT_NE(p, nullptr) << desc.name;
        return p;
    }

    /// A red rectangle in a layer filtered by `filter`.
    std::optional<cwt::TestImage> filteredRed(const cw::ImageFilter& filter)
    {
        return paint({100.0f, 100.0f}, [filter](cw::Canvas& canvas, cw::Size) {
            cw::Paint layer;
            layer.image_filter = filter;
            canvas.saveLayer(cw::Rect::fromLTWH(0, 0, 100, 100), layer);
            canvas.drawRect(cw::Rect::fromLTWH(20, 20, 60, 60), cw::Paint::filled(cw::Color{1, 0, 0, 1}));
            canvas.restore();
        });
    }

    /// A 20x20 `color` square at (40,40) in a 100x100 layer filtered by
    /// `filter`, everything drawn `scale` times bigger.
    std::optional<cwt::TestImage> bloomed(float scale, cw::Color color, const cw::ImageFilter& filter)
    {
        return paint({100.0f * scale, 100.0f * scale}, [=](cw::Canvas& canvas, cw::Size) {
            canvas.scale(scale, scale);
            cw::Paint layer;
            layer.image_filter = filter;
            canvas.saveLayer(cw::Rect::fromLTWH(0, 0, 100, 100), layer);
            canvas.drawRect(cw::Rect::fromLTWH(40, 40, 20, 20), cw::Paint::filled(color));
            canvas.restore();
        });
    }

    float floatAt(const std::vector<std::uint8_t>& bytes, std::uint32_t offset)
    {
        float v;
        std::memcpy(&v, bytes.data() + offset, sizeof v);
        return v;
    }
#define REQUIRE_PROGRAMS()                                                      \
    if (!kBackendRunsPrograms) GTEST_SKIP() << "no fragment programs on this backend yet"

TEST(FragmentProgram, ReflectionGivesUniformsTheirNamesAndCount)
{
    auto p = program(test_uniforms_program::desc());
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->uniformFloatCount(), 9u);  // a, b.xy, c[0..1], tint.xyzw
    EXPECT_EQ(p->samplerCount(), 0u);
    EXPECT_EQ(p->floatIndex("a"), 0u);
    EXPECT_EQ(p->floatIndex("b", 1), 2u);
    EXPECT_EQ(p->floatIndex("c", 1), 4u);
    EXPECT_EQ(p->floatIndex("tint", 3), 8u);
    EXPECT_FALSE(p->floatIndex("tint", 4).has_value());
    EXPECT_FALSE(p->floatIndex("nope").has_value());
    EXPECT_EQ(program(test_halves_program::desc())->samplerCount(), 2u);
}

TEST(FragmentProgram, EveryBackendPacksTheSameValuesAtItsOwnOffsets)
{
    auto p = program(test_uniforms_program::desc());
    ASSERT_NE(p, nullptr);
    auto s = p->fragmentShader();
    for (std::size_t i = 0; i < p->uniformFloatCount(); ++i)
        s->setFloat(i, 10.0f + static_cast<float>(i));

    int backends = 0;
    for (const cw::FragmentProgramBinary& b : p->desc().binaries)
    {
        ++backends;
        const auto bytes = s->packUniforms(b);
        ASSERT_EQ(bytes.size(), b.uniform_bytes);
        for (std::size_t i = 0; i < p->uniformFloatCount(); ++i)
            EXPECT_EQ(floatAt(bytes, b.float_offsets[i]), 10.0f + static_cast<float>(i))
                << "target " << static_cast<int>(b.target) << " float " << i;
    }
    EXPECT_GE(backends, 2);  // at least SPIR-V and WGSL wherever slangc runs

    // std140 (SPIR-V) pads array elements to 16 bytes; Metal doesn't.
    const auto* spirv = p->binary(cw::FragmentTarget::spirv);
    const auto* metal = p->binary(cw::FragmentTarget::metalMacOS);
    if (spirv && metal)
        EXPECT_NE(spirv->float_offsets[4], metal->float_offsets[4]);
}

TEST(FragmentProgram, ShaderFilterInvertsALayer)
{
    REQUIRE_PROGRAMS();
    auto p = program(test_invert_program::desc());
    ASSERT_NE(p, nullptr);
    auto image = filteredRed(cw::ImageFilter::shader(p->fragmentShader()));
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    const auto inside = image->at(50, 50);
    EXPECT_LT(inside[0], 4);     // red inverted: cyan
    EXPECT_GT(inside[1], 251);
    EXPECT_GT(inside[2], 251);
    const auto outside = image->at(5, 5);  // transparent stays transparent: the black background
    EXPECT_LT(outside[0] + outside[1] + outside[2], 4);
}

TEST(FragmentProgram, UniformsByIndexAndByNameReachTheShader)
{
    REQUIRE_PROGRAMS();
    auto p = program(test_uniforms_program::desc());
    ASSERT_NE(p, nullptr);
    auto s = p->fragmentShader();
    s->setFloat(0, 0.2f);                       // a
    EXPECT_TRUE(s->setFloat("b", 0.4f, 1));     // b.y
    s->setFloat(4, 0.4f);                       // c[1]
    EXPECT_TRUE(s->setFloat("tint", 0.2f, 0));
    EXPECT_TRUE(s->setFloat("tint", 0.2f, 1));
    EXPECT_TRUE(s->setFloat("tint", 0.4f, 2));
    EXPECT_FALSE(s->setFloat("missing", 1.0f));
    auto image = filteredRed(cw::ImageFilter::shader(s));
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    const auto px = image->at(5, 5);  // the whole layer: the shader ignores its input
    EXPECT_NEAR(px[0], 0.4 * 255, 2);
    EXPECT_NEAR(px[1], 0.6 * 255, 2);
    EXPECT_NEAR(px[2], 0.8 * 255, 2);
}

TEST(FragmentProgram, ComposeRunsInnerFirst)
{
    REQUIRE_PROGRAMS();
    auto invert = program(test_invert_program::desc());
    auto halve = program(test_halve_program::desc());
    ASSERT_TRUE(invert && halve);
    // halve, then invert: (1,0,0) -> (0.5,0,0) -> (0.5,1,1).
    auto image = filteredRed(cw::ImageFilter::compose(cw::ImageFilter::shader(invert->fragmentShader()),
                                                      cw::ImageFilter::shader(halve->fragmentShader())));
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    const auto px = image->at(50, 50);
    EXPECT_NEAR(px[0], 128, 3);
    EXPECT_GT(px[1], 251);
    EXPECT_GT(px[2], 251);
}

TEST(FragmentProgram, PaintShaderFillsTheShapeOnly)
{
    REQUIRE_PROGRAMS();
    auto p = program(test_halves_program::desc());
    ASSERT_NE(p, nullptr);
    auto s = p->fragmentShader();
    for (int i = 0; i < 4; ++i)
    {
        s->setFloat("left", i == 0 || i == 3 ? 1.0f : 0.0f, static_cast<std::size_t>(i));   // red
        s->setFloat("right", i == 2 || i == 3 ? 1.0f : 0.0f, static_cast<std::size_t>(i));  // blue
    }
    auto image = paint({120.0f, 120.0f}, [s](cw::Canvas& canvas, cw::Size) {
        cw::Paint paint;
        paint.shader = s;
        canvas.drawCircle({60, 60}, 40, paint);
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    const auto left = image->at(40, 60);
    const auto right = image->at(80, 60);
    const auto corner = image->at(25, 25);  // in the circle's box, outside the circle
    EXPECT_GT(left[0], 251);
    EXPECT_LT(left[2], 4);
    EXPECT_LT(right[0], 4);
    EXPECT_GT(right[2], 251);
    EXPECT_LT(corner[0] + corner[2], 4);
}

TEST(FragmentProgram, ImageFilteredFiltersItsChild)
{
    REQUIRE_PROGRAMS();
    auto p = program(test_invert_program::desc());
    ASSERT_NE(p, nullptr);
    auto red = cw::RawCustomPaint::create(std::make_shared<Painter>([](cw::Canvas& canvas, cw::Size size) {
        canvas.drawRect(cw::Rect::fromLTWH(0, 0, size.width, size.height),
                        cw::Paint::filled(cw::Color{1, 0, 0, 1}));
    }));
    auto filtered = std::make_shared<cw::ImageFiltered>();
    filtered->filter = cw::ImageFilter::shader(p->fragmentShader());
    filtered->child = red;
    auto image = render({64.0f, 64.0f}, filtered);
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    const auto px = image->at(32, 32);
    EXPECT_LT(px[0], 4);
    EXPECT_GT(px[1], 251);
}

TEST(FragmentProgram, LayerBoundsAreLocalUnderAScale)
{
    REQUIRE_PROGRAMS();
    auto p = program(test_invert_program::desc());
    ASSERT_NE(p, nullptr);
    // A 400x200 layer drawn at half size fills the 200x100 view: its
    // bounds are local, the clip is in view pixels.
    auto image = paint({200.0f, 100.0f}, [s = p->fragmentShader()](cw::Canvas& canvas, cw::Size) {
        canvas.scale(0.5f, 0.5f);
        cw::Paint layer;
        layer.image_filter = cw::ImageFilter::shader(s);
        canvas.saveLayer(cw::Rect::fromLTWH(0, 0, 400, 200), layer);
        canvas.drawRect(cw::Rect::fromLTWH(0, 0, 400, 200), cw::Paint::filled(cw::Color{1, 0, 0, 1}));
        canvas.restore();
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    for (const uint32_t x : {20u, 100u, 180u})
    {
        const auto px = image->at(x, 80);
        EXPECT_LT(px[0], 4) << "x " << x;
        EXPECT_GT(px[1], 251) << "x " << x;
    }
}

TEST(FragmentProgram, ScaledUpLayersStaySharp)
{
    // No filter: just a layer, drawn at 4x. Its texture follows the scale,
    // so the edge at local x = 25 (view x = 100) is not smeared.
    auto image = paint({200.0f, 100.0f}, [](cw::Canvas& canvas, cw::Size) {
        canvas.scale(4.0f, 4.0f);
        canvas.saveLayer(cw::Rect::fromLTWH(0, 0, 50, 25), cw::Paint{});
        canvas.drawRect(cw::Rect::fromLTWH(0, 0, 25, 25), cw::Paint::filled(cw::Color{1, 0, 0, 1}));
        canvas.restore();
    });
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_GT(image->at(98, 50)[0], 251);
    EXPECT_LT(image->at(101, 50)[0], 4);
}

TEST(FragmentProgram, BloomGlowsAroundBrightShapes)
{
    REQUIRE_PROGRAMS();
    auto image = bloomed(1.0f, cw::Color{1, 1, 1, 1}, cw::ImageFilter::bloom(0.5f, 6.0f, 1.0f));
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_GT(image->at(50, 50)[0], 251);  // the square itself
    const int near = image->at(63, 50)[0];  // 3 px outside: the glow
    const int far = image->at(95, 50)[0];
    EXPECT_GT(near, 12);
    EXPECT_LT(far, 4);
    EXPECT_GT(image->at(61, 50)[0], near);  // fading outwards
    EXPECT_GT(near, image->at(66, 50)[0]);
}

TEST(FragmentProgram, BloomLeavesWhatIsDarkerThanItsThreshold)
{
    REQUIRE_PROGRAMS();
    auto image = bloomed(1.0f, cw::Color{0.3f, 0.3f, 0.3f, 1}, cw::ImageFilter::bloom(0.6f, 6.0f, 1.0f));
    if (!image) GTEST_SKIP() << "no GPU device or draw backend";
    EXPECT_NEAR(image->at(50, 50)[0], 0.3 * 255, 3);
    EXPECT_LT(image->at(63, 50)[0], 3);
}

TEST(FragmentProgram, BloomSigmaIsInLogicalPixels)
{
    REQUIRE_PROGRAMS();
    const auto filter = cw::ImageFilter::bloom(0.5f, 6.0f, 1.0f);
    auto small = bloomed(1.0f, cw::Color{1, 1, 1, 1}, filter);
    auto big = bloomed(2.0f, cw::Color{1, 1, 1, 1}, filter);
    if (!small || !big) GTEST_SKIP() << "no GPU device or draw backend";
    // The same logical point, 6 px outside the square: the same glow.
    for (const uint32_t d : {3u, 6u, 9u})
    {
        const int a = small->at(60 + d, 50)[0];
        const int b = big->at(2 * (60 + d), 100)[0];
        EXPECT_NEAR(a, b, std::max(8, a / 4)) << d << " px outside";
    }
}

} // namespace fragment_program_tests
