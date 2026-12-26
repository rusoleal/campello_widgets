// A child that moves to another slot stays attached to its parent.
//
// Found in Pure Draw: with a route below that doesn't maintain its state,
// the Navigator's stack goes from [below, top] to [top] once the top route
// is in. RenderStack::insertChild(top, 0) let `below` go, then
// truncateChildren(1) let go of slot 1 too, which still held `top`: the top
// route's render tree lost its parent, so whatever it made afterwards was
// never laid out (0x0) and took no taps.

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/render_flow.hpp>
#include <campello_widgets/ui/render_sized_box.hpp>
#include <campello_widgets/ui/render_sliver_to_box_adapter.hpp>
#include <campello_widgets/ui/render_stack.hpp>
#include <campello_widgets/ui/render_viewport.hpp>
#include <campello_widgets/widgets/navigator.hpp>
#include <campello_widgets/widgets/pages.hpp>

#include <cstdio>
#include <memory>
#include <optional>

namespace cw = systems::leal::campello_widgets;
using cw::testing::WidgetTester;

namespace
{
    void movedPut(cw::RenderStack& s, std::shared_ptr<cw::RenderBox> b, int i)
    {
        s.insertChild(std::move(b), i, std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt);
    }

    std::shared_ptr<cw::RenderSliver> movedSliver()
    {
        auto s = std::make_shared<cw::RenderSliverToBoxAdapter>();
        s->setChild(std::make_shared<cw::RenderSizedBox>());
        return s;
    }

    cw::WidgetRef movedBox(int key, float w, float h)
    {
        auto b = std::make_shared<cw::SizedBox>(w, h);
        b->key = std::make_shared<cw::ValueKey<int>>(key);
        return b;
    }
} // namespace

TEST(MovedChildren, ARenderStackChildMovedUpWhenTheFirstGoesKeepsItsParent)
{
    cw::RenderStack s;
    auto a = std::make_shared<cw::RenderSizedBox>();
    auto b = std::make_shared<cw::RenderSizedBox>();
    movedPut(s, a, 0);
    movedPut(s, b, 1);

    movedPut(s, b, 0);   // [a, b] -> [b]
    s.truncateChildren(1);
    EXPECT_EQ(b->parent(), &s);
    EXPECT_EQ(a->parent(), nullptr);
}

TEST(MovedChildren, SwappedRenderStackChildrenKeepTheirParent)
{
    cw::RenderStack s;
    auto a = std::make_shared<cw::RenderSizedBox>();
    auto b = std::make_shared<cw::RenderSizedBox>();
    movedPut(s, a, 0);
    movedPut(s, b, 1);

    movedPut(s, b, 0);   // [a, b] -> [b, a]
    movedPut(s, a, 1);
    EXPECT_EQ(a->parent(), &s);
    EXPECT_EQ(b->parent(), &s);
}

TEST(MovedChildren, RenderFlowChildrenMovedKeepTheirParent)
{
    cw::RenderFlow f;
    auto a = std::make_shared<cw::RenderSizedBox>();
    auto b = std::make_shared<cw::RenderSizedBox>();
    f.insertChild(a, 0);
    f.insertChild(b, 1);

    f.insertChild(b, 0);   // [a, b] -> [b]
    f.truncateChildren(1);
    EXPECT_EQ(b->parent(), &f);
    EXPECT_EQ(a->parent(), nullptr);

    f.insertChild(a, 1);   // [b, a] -> [a, b]
    f.insertChild(a, 0);
    f.insertChild(b, 1);
    EXPECT_EQ(a->parent(), &f);
    EXPECT_EQ(b->parent(), &f);
}

TEST(MovedChildren, RenderViewportSliversMovedKeepTheirParent)
{
    cw::RenderViewport v;
    auto a = movedSliver();
    auto b = movedSliver();
    v.insertChild(a, 0);
    v.insertChild(b, 1);

    v.insertChild(b, 0);   // [a, b] -> [b]
    v.truncateChildren(1);
    EXPECT_EQ(b->parent(), &v);
    EXPECT_EQ(a->parent(), nullptr);

    v.insertChild(a, 1);   // [b, a] -> [a, b]
    v.insertChild(a, 0);
    v.insertChild(b, 1);
    EXPECT_EQ(a->parent(), &v);
    EXPECT_EQ(b->parent(), &v);
}

namespace
{
    struct MovedPanel;
    struct MovedPanelState : public cw::State<MovedPanel>
    {
        bool open = false;
        int  taps = 0;
        static inline MovedPanelState* last = nullptr;
        void initState() override { last = this; }
        void dispose() override { if (last == this) last = nullptr; }
        cw::WidgetRef build(cw::BuildContext&) override
        {
            std::vector<cw::WidgetRef> kids{movedBox(3, 400.0f, 300.0f)};
            if (open)
            {
                auto g = std::make_shared<cw::GestureDetector>();
                g->on_tap = [this] { ++taps; };
                g->child = movedBox(4, 100.0f, 100.0f);
                kids.push_back(std::make_shared<cw::Positioned>(0.0f, 0.0f, std::nullopt, std::nullopt, 100.0f, 100.0f, g));
            }
            return cw::Stack::create(cw::StackFit::loose, std::move(kids));
        }
    };
    struct MovedPanel : public cw::StatefulWidget
    {
        std::unique_ptr<cw::StateBase> createState() const override { return std::make_unique<MovedPanelState>(); }
    };
} // namespace

// What a page makes once the route below it was dropped is laid out and takes taps.
TEST(MovedChildren, APageOverADroppedRouteLaysOutWhatItMakesLater)
{
    WidgetTester tester({400.0f, 300.0f});
    cw::NavigatorState* state = nullptr;
    auto home = std::make_shared<cw::PageRouteBuilder<>>([&](cw::BuildContext& ctx, auto, auto) {
        state = cw::Navigator::of(ctx);
        return movedBox(1, 400.0f, 300.0f);
    });
    home->maintain_state = false;
    auto nav = std::make_shared<cw::Navigator>();
    nav->initial_route = home;
    tester.pumpWidget(nav);
    ASSERT_NE(state, nullptr);
    state->push(std::make_shared<cw::MaterialPageRoute<>>([](cw::BuildContext&) { return std::make_shared<MovedPanel>(); }));
    tester.pumpAndSettle();
    ASSERT_EQ(tester.findByKey(cw::ValueKey<int>(1)), nullptr) << "the route below is dropped";
    auto* s = MovedPanelState::last;
    ASSERT_NE(s, nullptr);

    s->setState([&] { s->open = true; });
    tester.pump();
    tester.tap({50.0f, 50.0f});
    tester.pump();
    EXPECT_EQ(s->taps, 1) << "the panel made after the drop takes the tap";
}

namespace
{
    // A page route that notes whether its scope still asks it anything once
    // it is destroyed (its memory then is still there in practice, so the
    // call lands here and is seen).
    struct WatchedRoute : public cw::MaterialPageRoute<>
    {
        static inline bool destroyed = false;
        static inline bool used_after = false;
        using cw::MaterialPageRoute<>::MaterialPageRoute;
        ~WatchedRoute() override { destroyed = true; }
        std::optional<cw::Color> barrierColor() const override
        {
            if (destroyed) used_after = true;
            return std::nullopt;
        }
    };
} // namespace

// A popped route lives until the navigator has built without it: its scope,
// marked for a rebuild by the route's own exit animation, may rebuild first.
// Found in Pure Draw: back from the canvas to the gallery, the closing page's
// scope read its freed route and crashed.
TEST(MovedChildren, APoppedRouteOutlivesItsScope)
{
    WidgetTester tester({400.0f, 300.0f});
    cw::NavigatorState* state = nullptr;
    auto home = std::make_shared<cw::PageRouteBuilder<>>([&](cw::BuildContext& ctx, auto, auto) {
        state = cw::Navigator::of(ctx);
        return movedBox(1, 400.0f, 300.0f);
    });
    home->maintain_state = false;
    auto nav = std::make_shared<cw::Navigator>();
    nav->initial_route = home;
    tester.pumpWidget(nav);
    ASSERT_NE(state, nullptr);

    WatchedRoute::destroyed = WatchedRoute::used_after = false;
    {
        auto top = std::make_shared<WatchedRoute>([](cw::BuildContext&) { return movedBox(2, 400.0f, 300.0f); });
        state->push(top);
    }
    tester.pumpAndSettle();
   
    state->pop();
    tester.pumpAndSettle();
   
    tester.pump();
    EXPECT_TRUE(WatchedRoute::destroyed) << "gone in the end";
    EXPECT_FALSE(WatchedRoute::used_after) << "its scope didn't ask it anything once it was destroyed";
}
