#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/widgets/navigator.hpp>
#include <campello_widgets/widgets/pages.hpp>
#include <campello_widgets/widgets/routes.hpp>

#include <chrono>
#include <optional>
#include <string>

namespace cw = systems::leal::campello_widgets;
using cw::testing::WidgetTester;
using namespace std::chrono_literals;

namespace
{
    // Records every NavigatorObserver call, in order.
    struct RecordingObserver : public cw::NavigatorObserver
    {
        struct Call
        {
            std::string    kind; // "didPush" | "didPop" | "didReplace" | "didChangeTop"
            cw::RouteBase* route       = nullptr;
            cw::RouteBase* other_route = nullptr; // previous / old route
            cw::AnimationStatus status = cw::AnimationStatus::dismissed; // of `route`'s animation
        };
        std::vector<Call> calls;

        static cw::AnimationStatus statusOf(cw::RouteBase* r)
        {
            auto a = r ? r->animation() : nullptr;
            return a ? a->status() : cw::AnimationStatus::dismissed;
        }

        void didPush(cw::RouteBase* route, cw::RouteBase* previous) override
        {
            calls.push_back({"didPush", route, previous, statusOf(route)});
        }
        void didPop(cw::RouteBase* route, cw::RouteBase* previous) override
        {
            calls.push_back({"didPop", route, previous, statusOf(route)});
        }
        void didReplace(cw::RouteBase* new_route, cw::RouteBase* old_route) override
        {
            calls.push_back({"didReplace", new_route, old_route, statusOf(new_route)});
        }
        void didChangeTop(cw::RouteBase* top, cw::RouteBase* previous) override
        {
            calls.push_back({"didChangeTop", top, previous, statusOf(top)});
        }
    };

    cw::WidgetRef box(int key, float w, float h)
    {
        auto b = std::make_shared<cw::SizedBox>(w, h);
        b->key = std::make_shared<cw::ValueKey<int>>(key);
        return b;
    }

    cw::WidgetRef tappable(int key, float w, float h, std::function<void()> on_tap)
    {
        auto g    = std::make_shared<cw::GestureDetector>();
        g->on_tap = std::move(on_tap);
        g->child  = box(key, w, h);
        return g;
    }

    template<typename T = void>
    std::shared_ptr<cw::MaterialPageRoute<T>> page(std::function<cw::WidgetRef(cw::BuildContext&)> b)
    {
        return std::make_shared<cw::MaterialPageRoute<T>>(std::move(b));
    }

    // A popup: shown over the route below, which stays visible.
    class TestPopup : public cw::PopupRoute<int>
    {
    public:
        std::function<cw::WidgetRef(cw::BuildContext&)> content;
        bool                     dismissible = true;
        std::optional<cw::Color> color       = cw::Color::fromRGBA(0.0f, 0.0f, 0.0f, 0.5f);

        explicit TestPopup(std::function<cw::WidgetRef(cw::BuildContext&)> c) : content(std::move(c)) {}

        std::chrono::milliseconds transitionDuration() const override { return 200ms; }
        bool                      barrierDismissible() const override { return dismissible; }
        std::optional<cw::Color>  barrierColor() const override { return color; }
        std::string               barrierLabel() const override { return "Dismiss"; }

        cw::WidgetRef buildPage(cw::BuildContext& ctx, std::shared_ptr<cw::AnimationController>,
                                std::shared_ptr<cw::AnimationController>) override
        {
            return content(ctx);
        }
    };

    // A navigator whose home route (key 1, filling the window) records the
    // NavigatorState from inside its own builder: a route builds under its
    // navigator, as in Flutter.
    struct Nav
    {
        WidgetTester                             tester{{400.0f, 300.0f}};
        cw::NavigatorState*                      state = nullptr;
        std::shared_ptr<cw::MaterialPageRoute<>> home;
        std::shared_ptr<cw::Navigator>           nav = std::make_shared<cw::Navigator>();
        int                                      home_taps = 0;

        explicit Nav(std::vector<std::shared_ptr<cw::NavigatorObserver>> observers = {})
        {
            home = page([this](cw::BuildContext& ctx) {
                state = cw::Navigator::of(ctx);
                return tappable(1, 400.0f, 300.0f, [this] { ++home_taps; });
            });
            nav->initial_route = home;
            nav->observers     = std::move(observers);
            tester.pumpWidget(nav);
        }

        bool shown(int key) const
        {
            const auto* e = tester.findByKey(cw::ValueKey<int>(key));
            return e && tester.rectOf(e).has_value();
        }
        bool built(int key) const { return tester.findByKey(cw::ValueKey<int>(key)) != nullptr; }
    };
} // namespace

// ---------------------------------------------------------------------------
// NavigatorObserver
// ---------------------------------------------------------------------------

TEST(NavigatorObserver, TheInitialRouteIsReportedAsPushedOnNothing)
{
    auto observer = std::make_shared<RecordingObserver>();
    Nav  n({observer});

    ASSERT_EQ(observer->calls.size(), 2u);
    EXPECT_EQ(observer->calls[0].kind, "didPush");
    EXPECT_EQ(observer->calls[0].route, n.home.get());
    EXPECT_EQ(observer->calls[0].other_route, nullptr);
    EXPECT_EQ(observer->calls[1].kind, "didChangeTop");
}

TEST(NavigatorObserver, PushFiresDidPushThenDidChangeTop)
{
    auto observer = std::make_shared<RecordingObserver>();
    Nav  n({observer});
    observer->calls.clear();

    auto b = page([](cw::BuildContext&) { return box(2, 20.0f, 20.0f); });
    n.state->push(b);

    ASSERT_EQ(observer->calls.size(), 2u);
    EXPECT_EQ(observer->calls[0].kind, "didPush");
    EXPECT_EQ(observer->calls[0].route, b.get());
    EXPECT_EQ(observer->calls[0].other_route, n.home.get());
    EXPECT_EQ(observer->calls[0].status, cw::AnimationStatus::forward) << "the route's own animation, coming in";
    EXPECT_EQ(observer->calls[1].kind, "didChangeTop");
    EXPECT_EQ(observer->calls[1].route, b.get());
    EXPECT_EQ(observer->calls[1].other_route, n.home.get());
}

TEST(NavigatorObserver, PopFiresDidPopAndDidChangeTopAsTheExitTransitionStarts)
{
    auto observer = std::make_shared<RecordingObserver>();
    Nav  n({observer});
    auto b = page([](cw::BuildContext&) { return box(2, 20.0f, 20.0f); });
    n.state->push(b);
    n.tester.pumpAndSettle();
    observer->calls.clear();

    n.state->pop();

    ASSERT_EQ(observer->calls.size(), 2u);
    EXPECT_EQ(observer->calls[0].kind, "didPop");
    EXPECT_EQ(observer->calls[0].route, b.get());
    EXPECT_EQ(observer->calls[0].other_route, n.home.get());
    EXPECT_EQ(observer->calls[0].status, cw::AnimationStatus::reverse) << "notified while it reverses, not after";
    EXPECT_EQ(observer->calls[1].kind, "didChangeTop");
    EXPECT_EQ(observer->calls[1].route, n.home.get());
    EXPECT_EQ(observer->calls[1].other_route, b.get());
}

TEST(NavigatorObserver, PushReplacementFiresDidReplaceAndDidChangeTop)
{
    auto observer = std::make_shared<RecordingObserver>();
    Nav  n({observer});
    observer->calls.clear();

    auto b = page([](cw::BuildContext&) { return box(2, 20.0f, 20.0f); });
    n.state->pushReplacement(b);

    ASSERT_EQ(observer->calls.size(), 2u);
    EXPECT_EQ(observer->calls[0].kind, "didReplace");
    EXPECT_EQ(observer->calls[0].route, b.get());
    EXPECT_EQ(observer->calls[0].other_route, n.home.get());
    EXPECT_EQ(observer->calls[1].kind, "didChangeTop");
}

TEST(NavigatorObserver, EveryObserverIsNotified)
{
    auto one = std::make_shared<RecordingObserver>();
    auto two = std::make_shared<RecordingObserver>();
    Nav  n({one, two});
    n.state->push(page([](cw::BuildContext&) { return box(2, 20.0f, 20.0f); }));
    EXPECT_EQ(one->calls.size(), 4u);
    EXPECT_EQ(two->calls.size(), 4u);
}

TEST(NavigatorObserver, NavigatorAccessorSetOnMountAndClearedOnDispose)
{
    auto observer = std::make_shared<RecordingObserver>();
    EXPECT_EQ(observer->navigator(), nullptr);
    Nav n({observer});
    ASSERT_NE(observer->navigator(), nullptr);

    n.tester.pumpWidget(std::make_shared<cw::SizedBox>(1.0f, 1.0f));
    EXPECT_EQ(observer->navigator(), nullptr);
}

// ---------------------------------------------------------------------------
// Results
// ---------------------------------------------------------------------------

TEST(Navigator, PushReturnsTheValuePopGives)
{
    Nav n;
    std::optional<int> result;
    bool               done = false;
    n.state->push(page<int>([](cw::BuildContext&) { return box(2, 50.0f, 50.0f); }))
        .then([&](std::optional<int> v) { result = v; done = true; });
    n.tester.pumpAndSettle();
    EXPECT_TRUE(n.state->canPop());

    n.state->pop(7);
    EXPECT_FALSE(n.state->canPop()) << "the popped route no longer counts, as in Flutter";
    n.tester.pump();
    EXPECT_TRUE(done) << "popped() completes at the pop, not once the route has left";
    EXPECT_EQ(result, std::optional<int>(7));

    EXPECT_TRUE(n.built(2)) << "still leaving";
    n.tester.pumpAndSettle();
    EXPECT_FALSE(n.built(2));
}

TEST(Navigator, PoppingWithoutAResultGivesNothing)
{
    Nav n;
    std::optional<std::string> result = "unset";
    n.state->push(page<std::string>([](cw::BuildContext&) { return box(2, 50.0f, 50.0f); }))
        .then([&](std::optional<std::string> v) { result = v; });
    n.tester.pumpAndSettle();
    n.state->pop();
    n.tester.pumpAndSettle();
    EXPECT_EQ(result, std::nullopt);
}

TEST(Navigator, AVoidRouteCompletesWithNothing)
{
    Nav  n;
    bool done = false;
    n.state->push(page([](cw::BuildContext&) { return box(2, 50.0f, 50.0f); })).then([&] { done = true; });
    n.tester.pumpAndSettle();
    n.state->pop();
    n.tester.pumpAndSettle();
    EXPECT_TRUE(done);
}

TEST(Navigator, ARouteCanPopItselfWithAResultFromItsOwnContext)
{
    Nav n;
    std::optional<std::string> picked;
    n.state->push(page<std::string>([](cw::BuildContext& ctx) {
        auto* ctx_ptr = &ctx;
        return tappable(2, 400.0f, 300.0f, [ctx_ptr] { cw::Navigator::pop(*ctx_ptr, std::string("picked")); });
    })).then([&](std::optional<std::string> v) { picked = v; });
    n.tester.pumpAndSettle();

    n.tester.tap({200.0f, 150.0f});
    n.tester.pumpAndSettle();
    EXPECT_EQ(picked, std::optional<std::string>("picked"));
    EXPECT_EQ(n.home_taps, 0);
}

TEST(Navigator, CompletedWaitsForTheExitTransition)
{
    Nav  n;
    auto b      = page<int>([](cw::BuildContext&) { return box(2, 50.0f, 50.0f); });
    bool popped = false, completed = false;
    n.state->push(b);
    b->completed().then([&](std::optional<int>) { completed = true; });
    n.tester.pumpAndSettle();

    n.state->pop(1);
    b->popped().then([&](std::optional<int>) { popped = true; });
    n.tester.pump(16ms);
    EXPECT_TRUE(popped);
    EXPECT_FALSE(completed);
    n.tester.pumpAndSettle();
    EXPECT_TRUE(completed);
}

TEST(Navigator, PushReplacementCompletesTheOldRouteWhichLeavesOnceTheNewOneIsIn)
{
    Nav  n;
    auto b = page<int>([](cw::BuildContext&) { return box(2, 400.0f, 300.0f); });
    std::optional<int> b_result;
    n.state->push(b).then([&](std::optional<int> v) { b_result = v; });
    n.tester.pumpAndSettle();

    n.state->pushReplacement(page([](cw::BuildContext&) { return box(3, 400.0f, 300.0f); }), 5);
    EXPECT_FALSE(b->isActive());
    n.tester.pump(16ms);
    EXPECT_EQ(b_result, std::optional<int>(5));
    EXPECT_TRUE(n.shown(2)) << "the old route stays below the new one while it comes in";

    n.tester.pumpAndSettle();
    EXPECT_FALSE(n.built(2));
    EXPECT_TRUE(n.shown(3));
    EXPECT_TRUE(n.state->canPop()) << "home is still below";
}

TEST(Navigator, TheLastRouteDoesNotPop)
{
    Nav n;
    EXPECT_FALSE(n.state->canPop());
    n.state->pop();
    n.tester.pumpAndSettle();
    EXPECT_TRUE(n.shown(1));
    EXPECT_TRUE(n.home->isCurrent());

    bool first = true, second = false;
    n.state->maybePop().then([&](bool v) { first = v; });
    n.state->push(page([](cw::BuildContext&) { return box(2, 50.0f, 50.0f); }));
    n.state->maybePop().then([&](bool v) { second = v; });
    n.tester.pumpAndSettle();
    EXPECT_FALSE(first);
    EXPECT_TRUE(second);
}

TEST(Navigator, PopUntilStopsAtTheRouteThePredicateAccepts)
{
    Nav n;
    n.state->push(page([](cw::BuildContext&) { return box(2, 50.0f, 50.0f); }));
    n.state->push(page([](cw::BuildContext&) { return box(3, 50.0f, 50.0f); }));
    n.tester.pumpAndSettle();

    n.state->popUntil([](cw::RouteBase& r) { return r.isFirst(); });
    n.tester.pumpAndSettle();
    EXPECT_TRUE(n.home->isCurrent());
    EXPECT_FALSE(n.built(2));
    EXPECT_FALSE(n.built(3));
}

// ---------------------------------------------------------------------------
// Building
// ---------------------------------------------------------------------------

TEST(Navigator, ARouteIsBuiltUnderItsNavigatorAndItsRoute)
{
    Nav n;
    ASSERT_NE(n.state, nullptr) << "Navigator::of works inside a route's builder";

    cw::ModalRoute<int>* found     = nullptr;
    cw::ModalRouteBase*  found_any = nullptr;
    auto b = page<int>([&](cw::BuildContext& ctx) {
        found     = cw::ModalRoute<int>::of(ctx);
        found_any = cw::ModalRouteBase::of(ctx);
        return box(2, 50.0f, 50.0f);
    });
    n.state->push(b);
    n.tester.pump();
    EXPECT_EQ(found, b.get());
    EXPECT_EQ(found_any, static_cast<cw::ModalRouteBase*>(b.get()));
}

TEST(Navigator, TheRouteBelowStaysUntilAnOpaqueRouteIsInThenKeepsItsStateOffstage)
{
    Nav n;
    const cw::Element* home_before = n.tester.findByKey(cw::ValueKey<int>(1));
    n.state->push(page([](cw::BuildContext&) { return box(2, 400.0f, 300.0f); }));
    n.tester.pump(16ms);
    EXPECT_TRUE(n.shown(1)) << "still shown while the new route comes in";

    n.tester.pumpAndSettle();
    EXPECT_FALSE(n.shown(1)) << "covered: not painted";
    EXPECT_EQ(n.tester.findByKey(cw::ValueKey<int>(1)), home_before) << "but kept: the same element";

    n.state->pop();
    n.tester.pumpAndSettle();
    EXPECT_TRUE(n.shown(1));
    EXPECT_EQ(n.tester.findByKey(cw::ValueKey<int>(1)), home_before);
}

TEST(Navigator, ARouteThatDoesNotMaintainStateIsDroppedWhenCovered)
{
    WidgetTester tester({400.0f, 300.0f});
    cw::NavigatorState* state = nullptr;
    auto home = std::make_shared<cw::PageRouteBuilder<>>([&](cw::BuildContext& ctx, auto, auto) {
        state = cw::Navigator::of(ctx);
        return box(1, 400.0f, 300.0f);
    });
    home->maintain_state = false;
    auto nav = std::make_shared<cw::Navigator>();
    nav->initial_route = home;
    tester.pumpWidget(nav);
    ASSERT_NE(state, nullptr);

    state->push(page([](cw::BuildContext&) { return box(2, 400.0f, 300.0f); }));
    tester.pumpAndSettle();
    EXPECT_EQ(tester.findByKey(cw::ValueKey<int>(1)), nullptr);
}

TEST(Navigator, ThePageIsBuiltOnceNotOnEveryFrameOfItsTransition)
{
    Nav  n;
    int  builds = 0;
    auto b = page<int>([&](cw::BuildContext&) { ++builds; return box(2, 50.0f, 50.0f); });
    n.state->push(b);
    n.tester.pumpAndSettle();
    EXPECT_EQ(builds, 1);

    // ModalRoute::setState builds it again.
    b->setState([] {});
    n.tester.pump();
    EXPECT_EQ(builds, 2);
}

// ---------------------------------------------------------------------------
// Popup routes and the barrier
// ---------------------------------------------------------------------------

TEST(PopupRoute, TheRouteBelowStaysShown)
{
    Nav  n;
    auto popup = std::make_shared<TestPopup>([](cw::BuildContext&) {
        return std::make_shared<cw::Center>(box(2, 50.0f, 50.0f));
    });
    n.state->push(popup);
    n.tester.pumpAndSettle();
    EXPECT_TRUE(n.shown(1));
    EXPECT_TRUE(n.shown(2));
}

TEST(PopupRoute, TappingADismissibleBarrierPopsItWithNothing)
{
    Nav  n;
    auto popup = std::make_shared<TestPopup>([](cw::BuildContext&) {
        return std::make_shared<cw::Center>(box(2, 50.0f, 50.0f));
    });
    std::optional<int> result = 99;
    bool               done   = false;
    n.state->push(popup).then([&](std::optional<int> v) { result = v; done = true; });
    n.tester.pumpAndSettle();

    n.tester.tap({10.0f, 10.0f});  // outside the popup's content
    n.tester.pumpAndSettle();
    EXPECT_TRUE(done);
    EXPECT_EQ(result, std::nullopt);
    EXPECT_EQ(n.home_taps, 0) << "the barrier took the tap";
    EXPECT_FALSE(n.built(2));
}

TEST(PopupRoute, ANonDismissibleBarrierTakesTheTapAndStays)
{
    Nav  n;
    auto popup = std::make_shared<TestPopup>([](cw::BuildContext&) {
        return std::make_shared<cw::Center>(box(2, 50.0f, 50.0f));
    });
    popup->dismissible = false;
    popup->color       = std::nullopt;  // clear, and still in the way
    n.state->push(popup);
    n.tester.pumpAndSettle();

    n.tester.tap({10.0f, 10.0f});
    n.tester.pumpAndSettle();
    EXPECT_EQ(n.home_taps, 0);
    EXPECT_TRUE(popup->isCurrent());
}

TEST(PopupRoute, ARouteOnItsWayOutTakesNoTaps)
{
    Nav  n;
    int  taps  = 0;
    auto popup = std::make_shared<TestPopup>([&](cw::BuildContext&) {
        return tappable(2, 400.0f, 300.0f, [&] { ++taps; });
    });
    n.state->push(popup);
    n.tester.pumpAndSettle();
    n.tester.tap({200.0f, 150.0f});
    EXPECT_EQ(taps, 1);

    n.state->pop();
    n.tester.pump(16ms);
    n.tester.tap({200.0f, 150.0f});
    EXPECT_EQ(taps, 1);
    EXPECT_EQ(n.home_taps, 1) << "the route below takes it";
}

// ---------------------------------------------------------------------------
// elementForRoute (Hero)
// ---------------------------------------------------------------------------

TEST(NavigatorState, ElementForRouteFindsEachBuiltRoute)
{
    Nav  n;
    auto popup = std::make_shared<TestPopup>([](cw::BuildContext&) { return box(2, 20.0f, 20.0f); });
    n.state->push(popup);
    n.tester.pumpAndSettle();

    cw::Element* a = n.state->elementForRoute(n.home.get());
    cw::Element* b = n.state->elementForRoute(popup.get());
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_NE(a, b);

    auto elsewhere = page([](cw::BuildContext&) { return box(5, 5.0f, 5.0f); });
    EXPECT_EQ(n.state->elementForRoute(elsewhere.get()), nullptr);
    EXPECT_EQ(n.state->elementForRoute(nullptr), nullptr);
}

// ---------------------------------------------------------------------------
// AnimationController (what routes need of it) and Curves::ease
// ---------------------------------------------------------------------------

TEST(AnimationControllerStatus, StatusListenersHearEachChangeAfterTheValueListeners)
{
    WidgetTester tester({10.0f, 10.0f});
    auto c = std::make_shared<cw::AnimationController>(100.0);
    std::vector<std::string> heard;
    c->addListener([&] {
        if (c->status() == cw::AnimationStatus::completed) heard.push_back("value at completed");
    });
    c->addStatusListener([&](cw::AnimationStatus s) {
        heard.push_back(s == cw::AnimationStatus::forward     ? "forward"
                        : s == cw::AnimationStatus::completed ? "completed"
                                                              : "other");
    });
    c->forward();
    tester.pumpAndSettle();
    EXPECT_EQ(heard, (std::vector<std::string>{"forward", "value at completed", "completed"}));
}

TEST(AnimationControllerStatus, ReverseRunsTakeTheReverseDuration)
{
    WidgetTester tester({10.0f, 10.0f});
    auto c = std::make_shared<cw::AnimationController>(100.0);
    c->setReverseDuration(400.0);
    c->setValue(1.0);
    EXPECT_EQ(c->status(), cw::AnimationStatus::completed);

    c->reverse();
    tester.pump();  // baseline tick
    tester.pump(200ms);
    EXPECT_NEAR(c->value(), 0.5, 0.01);
    tester.pump(200ms);
    EXPECT_EQ(c->status(), cw::AnimationStatus::dismissed);
}

TEST(Curves, EaseIsFlutters)
{
    EXPECT_DOUBLE_EQ(cw::Curves::ease(0.0), 0.0);
    EXPECT_DOUBLE_EQ(cw::Curves::ease(1.0), 1.0);
    // cubic-bezier(0.25, 0.1, 0.25, 1.0) at 0.5.
    EXPECT_NEAR(cw::Curves::ease(0.5), 0.8024, 1e-3);
}
