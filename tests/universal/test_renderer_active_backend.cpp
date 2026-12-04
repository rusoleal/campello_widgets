// RenderObject::activeBackend() is a raw pointer a Renderer sets during
// layout. A Renderer clears it when it destroys or replaces its backend, so
// text layout never calls into a deleted backend (a crash seen when one
// WidgetTester drew on the GPU and the next one laid out text).

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/ui/draw_backend.hpp>
#include <campello_widgets/ui/render_object.hpp>
#include <campello_widgets/ui/renderer.hpp>

#include <memory>

namespace cw = systems::leal::campello_widgets;

namespace
{
    class FakeBackend : public cw::IDrawBackend
    {
    public:
        void drawRect(const cw::DrawRectCmd&, const cw::Matrix4&, const cw::Rect&,
                      systems::leal::campello_gpu::RenderPassEncoder&) override {}
        void drawImage(const cw::DrawImageCmd&, const cw::Matrix4&, const cw::Rect&,
                       systems::leal::campello_gpu::RenderPassEncoder&) override {}
    };

    std::unique_ptr<cw::Renderer> rendererWith(cw::IDrawBackend*& raw)
    {
        auto backend = std::make_unique<FakeBackend>();
        raw = backend.get();
        auto renderer = std::make_unique<cw::Renderer>(nullptr, std::make_shared<cw::RenderBox>());
        renderer->setDrawBackend(std::move(backend));
        return renderer;
    }

    struct ClearActiveBackend
    {
        ~ClearActiveBackend() { cw::RenderObject::setActiveBackend(nullptr); }
    };
} // namespace

TEST(RendererActiveBackend, DestroyingTheRendererClearsIt)
{
    ClearActiveBackend guard;
    cw::IDrawBackend* raw = nullptr;
    auto renderer = rendererWith(raw);
    cw::RenderObject::setActiveBackend(raw);  // as its layout pass does
    renderer.reset();
    EXPECT_EQ(cw::RenderObject::activeBackend(), nullptr);
}

TEST(RendererActiveBackend, ReplacingTheBackendClearsIt)
{
    ClearActiveBackend guard;
    cw::IDrawBackend* raw = nullptr;
    auto renderer = rendererWith(raw);
    cw::RenderObject::setActiveBackend(raw);
    renderer->setDrawBackend(std::make_unique<FakeBackend>());
    EXPECT_EQ(cw::RenderObject::activeBackend(), nullptr);
}

TEST(RendererActiveBackend, AnotherRenderersBackendStays)
{
    ClearActiveBackend guard;
    cw::IDrawBackend* first = nullptr;
    cw::IDrawBackend* second = nullptr;
    auto a = rendererWith(first);
    auto b = rendererWith(second);
    cw::RenderObject::setActiveBackend(second);  // b laid out last
    a.reset();
    EXPECT_EQ(cw::RenderObject::activeBackend(), second);
    b.reset();
    EXPECT_EQ(cw::RenderObject::activeBackend(), nullptr);
}
