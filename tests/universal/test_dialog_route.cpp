// Flutter's dialog routes: showDialog(), DialogRoute, RawDialogRoute, the
// Dialog's inset, and Escape on popup routes.

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/render_colored_box.hpp>
#include <campello_widgets/ui/render_opacity.hpp>

#include <chrono>
#include <optional>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

namespace
{
    /// A Navigator whose home page is an expanded box; `ctx` is on it.
    struct DialogTest : ::testing::Test
    {
        cwt::WidgetTester tester{{400.0f, 300.0f}};
        cw::BuildContext* ctx = nullptr;

        void mount()
        {
            auto home = std::make_shared<cw::PageRouteBuilder<>>(
                [this](cw::BuildContext&, auto, auto) -> cw::WidgetRef {
                    return cw::Builder::create([this](cw::BuildContext& c) -> cw::WidgetRef {
                        ctx = &c;
                        return cw::SizedBox::expand();
                    });
                });
            auto navigator           = std::make_shared<cw::Navigator>();
            navigator->initial_route = home;
            tester.pumpWidget(navigator);
        }

        /// A 100x50 box, keyed, that pops with `yes` on a tap.
        cw::WidgetRef box(cw::BuildContext& dialog_ctx, bool yes = true)
        {
            auto b = cw::SizedBox::create(100.0f, 50.0f, std::make_shared<cw::Text>("Box"));
            b->key = key;
            return std::make_shared<cw::GestureDetector>(b, [c = &dialog_ctx, yes] { cw::Navigator::pop(*c, yes); });
        }

        std::shared_ptr<cw::ValueKey<int>> key = std::make_shared<cw::ValueKey<int>>(42);

        template<typename R>
        R* above(const char* text)
        {
            cw::Element* e = tester.findText(text);
            if (!e) return nullptr;
            auto* roe = e->findDescendantRenderObjectElement();
            for (cw::RenderObject* r = roe ? roe->renderObject() : nullptr; r; r = r->parent())
                if (auto* found = dynamic_cast<R*>(r)) return found;
            return nullptr;
        }
    };
}

TEST_F(DialogTest, PoppingTheDialogGivesItsResult)
{
    mount();
    std::optional<bool> result;
    bool done = false;
    cw::showDialog<bool>(*ctx, [this](cw::BuildContext& c) { return box(c, true); })
        .then([&](std::optional<bool> v) { result = v; done = true; });
    tester.pumpAndSettle();
    ASSERT_NE(tester.findText("Box"), nullptr);
    ASSERT_TRUE(tester.tap(tester.findText("Box")));
    tester.pumpAndSettle();
    EXPECT_TRUE(done);
    EXPECT_EQ(result, true);
    EXPECT_EQ(tester.findText("Box"), nullptr);
}

TEST_F(DialogTest, ABarrierTapDismissesItWithNoResult)
{
    mount();
    std::optional<bool> result = false;
    bool done = false;
    cw::showDialog<bool>(*ctx, [this](cw::BuildContext& c) { return box(c); })
        .then([&](std::optional<bool> v) { result = v; done = true; });
    tester.pumpAndSettle();
    tester.tap(cw::Offset{5.0f, 5.0f});
    tester.pumpAndSettle();
    EXPECT_TRUE(done);
    EXPECT_FALSE(result.has_value());
}

TEST_F(DialogTest, ANonDismissibleDialogIgnoresTheBarrierAndEscape)
{
    mount();
    bool done = false;
    cw::ShowDialogOptions options;
    options.barrier_dismissible = false;
    cw::showDialog<bool>(*ctx, [this](cw::BuildContext& c) { return box(c); }, options)
        .then([&](std::optional<bool>) { done = true; });
    tester.pumpAndSettle();
    tester.tap(cw::Offset{5.0f, 5.0f});
    tester.sendKey(cw::KeyCode::escape);
    tester.pumpAndSettle();
    EXPECT_FALSE(done);
    EXPECT_NE(tester.findText("Box"), nullptr);
}

TEST_F(DialogTest, EscapeDismissesIt)
{
    mount();
    std::optional<bool> result = false;
    bool done = false;
    cw::showDialog<bool>(*ctx, [this](cw::BuildContext& c) { return box(c); })
        .then([&](std::optional<bool> v) { result = v; done = true; });
    tester.pumpAndSettle();
    tester.sendKey(cw::KeyCode::escape);
    tester.pumpAndSettle();
    EXPECT_TRUE(done);
    EXPECT_FALSE(result.has_value());
}

TEST_F(DialogTest, AVoidDialogGivesAFutureOfVoid)
{
    mount();
    bool done = false;
    cw::Future<void> f = cw::showDialog(*ctx, [](cw::BuildContext& c) -> cw::WidgetRef {
        return std::make_shared<cw::GestureDetector>(
            cw::SizedBox::create(100.0f, 50.0f, std::make_shared<cw::Text>("Ok")),
            [p = &c] { cw::Navigator::pop(*p); });
    });
    f.then([&] { done = true; });
    tester.pumpAndSettle();
    ASSERT_TRUE(tester.tap(tester.findText("Ok")));
    tester.pumpAndSettle();
    EXPECT_TRUE(done);
}

TEST_F(DialogTest, ItFadesInAlongEaseOutInOneHundredFiftyMilliseconds)
{
    mount();
    cw::showDialog<bool>(*ctx, [this](cw::BuildContext& c) { return box(c); });
    tester.pump();
    tester.pump(std::chrono::milliseconds(75));
    auto* fade = above<cw::RenderOpacity>("Box");
    ASSERT_NE(fade, nullptr);
    EXPECT_NEAR(fade->opacity(), cw::Curves::easeOut(0.5), 0.05);
    tester.pump(std::chrono::milliseconds(80));
    EXPECT_FLOAT_EQ(above<cw::RenderOpacity>("Box")->opacity(), 1.0f);
}

TEST_F(DialogTest, TheBarrierIsBlackAtFiftyFourPercent)
{
    mount();
    cw::showDialog<bool>(*ctx, [this](cw::BuildContext& c) { return box(c); });
    tester.pumpAndSettle();
    // The barrier's colour, once in: the box of colour that fills the screen.
    cw::RenderColoredBox* barrier = nullptr;
    std::function<void(cw::Element*)> visit = [&](cw::Element* e) {
        if (barrier) return;
        if (auto* roe = dynamic_cast<cw::RenderObjectElement*>(e))
            if (auto* b = dynamic_cast<cw::RenderColoredBox*>(roe->renderObject())) { barrier = b; return; }
        e->visitChildren(visit);
    };
    visit(tester.rootElement());
    ASSERT_NE(barrier, nullptr);
    EXPECT_FLOAT_EQ(barrier->color.r, 0.0f);
    EXPECT_NEAR(barrier->color.a, 0.54f, 0.001f);
}

TEST_F(DialogTest, ADialogIsCentredInItsInsetPadding)
{
    mount();
    cw::showDialog<bool>(*ctx, [](cw::BuildContext&) -> cw::WidgetRef {
        auto d       = std::make_shared<cw::Dialog>(cw::SizedBox::create(100.0f, 60.0f, std::make_shared<cw::Text>("In")));
        d->min_width = 100.0f;
        d->max_width = 200.0f;
        return d;
    });
    tester.pumpAndSettle();
    const auto label = tester.rectOf(tester.findText("In"));
    ASSERT_TRUE(label);
    // 200 px wide (its max_width) in the middle of 400: from 100 to 300;
    // inside the 24 px above and below.
    EXPECT_GE(label->x, 100.0f);
    EXPECT_LE(label->x + label->width, 300.0f);
    EXPECT_GT(label->y, 24.0f);
    EXPECT_LT(label->y + label->height, 300.0f - 24.0f);
}

TEST(DialogRoute, ItIsShownOnTheRootNavigatorByDefault)
{
    cw::BuildContext* inner_ctx = nullptr;
    auto probe = cw::Builder::create([&](cw::BuildContext& c) -> cw::WidgetRef { inner_ctx = &c; return cw::SizedBox::expand(); });
    auto inner           = std::make_shared<cw::Navigator>();
    inner->initial_route = std::make_shared<cw::PageRouteBuilder<>>(
        [probe](cw::BuildContext&, auto, auto) -> cw::WidgetRef { return probe; });
    auto outer           = std::make_shared<cw::Navigator>();
    outer->initial_route = std::make_shared<cw::PageRouteBuilder<>>(
        [inner](cw::BuildContext&, auto, auto) -> cw::WidgetRef { return inner; });
    cwt::WidgetTester tester({400.0f, 300.0f});
    tester.pumpWidget(outer);
    ASSERT_NE(inner_ctx, nullptr);
    cw::NavigatorState* nested = cw::Navigator::of(*inner_ctx);
    cw::NavigatorState* root   = cw::Navigator::of(*inner_ctx, true);

    cw::showDialog<bool>(*inner_ctx, [](cw::BuildContext&) -> cw::WidgetRef { return std::make_shared<cw::Text>("D"); });
    tester.pumpAndSettle();
    EXPECT_TRUE(root->canPop());
    EXPECT_FALSE(nested->canPop());

    cw::ShowDialogOptions here;
    here.use_root_navigator = false;
    cw::showDialog<bool>(*inner_ctx, [](cw::BuildContext&) -> cw::WidgetRef { return std::make_shared<cw::Text>("E"); }, here);
    tester.pumpAndSettle();
    EXPECT_TRUE(nested->canPop());
}

TEST(RawDialogRoute, ItsTransitionBuilderAndBarrierAreItsOwn)
{
    cw::BuildContext* ctx = nullptr;
    auto home = std::make_shared<cw::PageRouteBuilder<>>([&](cw::BuildContext&, auto, auto) -> cw::WidgetRef {
        return cw::Builder::create([&](cw::BuildContext& c) -> cw::WidgetRef { ctx = &c; return cw::SizedBox::expand(); });
    });
    auto navigator           = std::make_shared<cw::Navigator>();
    navigator->initial_route = home;
    cwt::WidgetTester tester({400.0f, 300.0f});
    tester.pumpWidget(navigator);

    int transitions = 0;
    auto route = std::make_shared<cw::RawDialogRoute<int>>(
        [](cw::BuildContext&, auto, auto) -> cw::WidgetRef { return std::make_shared<cw::Text>("Raw"); });
    route->barrier_color      = std::nullopt;
    route->transition_builder = [&](cw::BuildContext&, auto, auto, cw::WidgetRef child) { ++transitions; return child; };
    std::optional<int> result = 1;
    cw::Navigator::of(*ctx)->push(route).then([&](std::optional<int> v) { result = v; });
    tester.pumpAndSettle();
    EXPECT_GT(transitions, 0);
    EXPECT_EQ(route->transitionDuration(), std::chrono::milliseconds(200));
    tester.tap(cw::Offset{5.0f, 5.0f});   // dismissible by default
    tester.pumpAndSettle();
    EXPECT_FALSE(result.has_value());
}

// ---------------------------------------------------------------------------
// Escape on popup routes: menus too
// ---------------------------------------------------------------------------

TEST_F(DialogTest, EscapeClosesAMenu)
{
    mount();
    std::optional<int> result = 9;
    bool done = false;
    cw::showMenu<int>(*ctx, cw::RelativeRect::fromLTRB(10.0f, 10.0f, 390.0f, 290.0f),
                      {std::make_shared<cw::PopupMenuItem<int>>(1, std::make_shared<cw::Text>("One"))})
        .then([&](std::optional<int> v) { result = v; done = true; });
    tester.pumpAndSettle();
    ASSERT_NE(tester.findText("One"), nullptr);
    tester.sendKey(cw::KeyCode::escape);
    tester.pumpAndSettle();
    EXPECT_TRUE(done);
    EXPECT_FALSE(result.has_value());
    EXPECT_EQ(tester.findText("One"), nullptr);
}
