#include <gtest/gtest.h>
#include <campello_widgets/ui/render_list_view.hpp>
#include <campello_widgets/ui/box_constraints.hpp>
#include <campello_widgets/ui/pointer_dispatcher.hpp>
#include <campello_widgets/ui/pointer_event.hpp>
#include <campello_widgets/ui/scroll_controller.hpp>
#include <memory>

namespace cw = systems::leal::campello_widgets;

// A scroll gesture stays with what was under the cursor when it began. Before,
// each event went to whatever the cursor was over by then: moving it from a
// gliding list to another one made the second list take over the glide.

namespace
{
    /// Two lists side by side, each 200 wide: the left one from x = 0.
    struct TwoListsBox : cw::RenderBox
    {
        std::shared_ptr<cw::RenderListView> left = std::make_shared<cw::RenderListView>();
        std::shared_ptr<cw::RenderListView> right = std::make_shared<cw::RenderListView>();
        bool hitTest(cw::HitTestResult& result, const cw::Offset& p) override
        {
            auto& side = p.x < 200.0f ? left : right;
            return side && side->hitTest(result, {p.x < 200.0f ? p.x : p.x - 200.0f, p.y});
        }
    };

    struct TwoListsFixture
    {
        std::shared_ptr<TwoListsBox> root = std::make_shared<TwoListsBox>();
        cw::PointerDispatcher dispatcher{root};
        std::shared_ptr<cw::ScrollController> left = std::make_shared<cw::ScrollController>();
        std::shared_ptr<cw::ScrollController> right = std::make_shared<cw::ScrollController>();
        uint64_t t = 10'000;

        TwoListsFixture()
        {
            cw::PointerDispatcher::setActiveDispatcher(&dispatcher);
            prepare(*root->left, left);
            prepare(*root->right, right);
        }
        ~TwoListsFixture()
        {
            if (root->left) root->left->detach();
            if (root->right) root->right->detach();
            cw::PointerDispatcher::setActiveDispatcher(nullptr);
        }
        static void prepare(cw::RenderListView& list, const std::shared_ptr<cw::ScrollController>& controller)
        {
            list.setController(controller);
            list.item_count  = 1000;
            list.item_extent = 50.0f;
            list.layout(cw::BoxConstraints::tight(200.0f, 200.0f));
            list.attach();
        }
        void scroll(float x, cw::ScrollPhase phase, float dy)
        {
            t += 16;
            cw::PointerEvent e;
            e.kind           = cw::PointerEventKind::scroll;
            e.position       = {x, 100.0f};
            e.device_kind    = cw::PointerDeviceKind::mouse;
            e.scroll_delta_y = dy;
            e.scroll_phase   = phase;
            e.timestamp_ms   = t;
            dispatcher.handlePointerEvent(e);
        }
    };
} // namespace

TEST(ScrollGestureLatching, PlatformInertiaStaysWithTheListItBeganOn)
{
    // The web (direct), and a wheel stream without phases (none).
    for (auto phase : {cw::ScrollPhase::direct, cw::ScrollPhase::none})
    {
        TwoListsFixture f;
        for (int i = 0; i < 5; ++i) f.scroll(100.0f, phase, 20.0f);
        for (int i = 0; i < 5; ++i) f.scroll(300.0f, phase, 20.0f);   // the cursor went to the other list
        EXPECT_FLOAT_EQ(f.left->offset(), 200.0f);
        EXPECT_FLOAT_EQ(f.right->offset(), 0.0f);
    }
}

TEST(ScrollGestureLatching, AfterAPauseTheListUnderTheCursorScrolls)
{
    TwoListsFixture f;
    f.scroll(100.0f, cw::ScrollPhase::none, 20.0f);
    f.t += cw::PointerDispatcher::kScrollGestureGapMs;
    f.scroll(300.0f, cw::ScrollPhase::none, 20.0f);
    EXPECT_FLOAT_EQ(f.left->offset(), 20.0f);
    EXPECT_FLOAT_EQ(f.right->offset(), 20.0f);
}

TEST(ScrollGestureLatching, FingersUpFlingsTheListTheyScrolled)
{
    // A Magic Mouse can move while the finger still swipes on it.
    TwoListsFixture f;
    f.scroll(100.0f, cw::ScrollPhase::began, 0.0f);
    for (int i = 0; i < 5; ++i) f.scroll(100.0f, cw::ScrollPhase::update, 20.0f);
    for (int i = 0; i < 5; ++i) f.scroll(300.0f, cw::ScrollPhase::update, 20.0f);
    f.scroll(300.0f, cw::ScrollPhase::ended, 0.0f);
    const float released = f.left->offset();
    EXPECT_FLOAT_EQ(released, 200.0f);
    for (int i = 0; i < 5; ++i) { f.t += 16; f.dispatcher.tick(f.t); }
    EXPECT_GT(f.left->offset(), released);
    EXPECT_FLOAT_EQ(f.right->offset(), 0.0f);
}

TEST(ScrollGestureLatching, ANewGestureTakesTheListUnderTheCursorAtOnce)
{
    TwoListsFixture f;
    f.scroll(100.0f, cw::ScrollPhase::began, 0.0f);
    f.scroll(100.0f, cw::ScrollPhase::update, 20.0f);
    f.scroll(100.0f, cw::ScrollPhase::ended, 0.0f);
    f.scroll(300.0f, cw::ScrollPhase::began, 0.0f);
    f.scroll(300.0f, cw::ScrollPhase::update, 30.0f);
    EXPECT_FLOAT_EQ(f.right->offset(), 30.0f);
}

TEST(ScrollGestureLatching, AListenerDoesNotGetAnotherBoxesGlide)
{
    // What a Listener does with the wheel (zooming a map) has no physics of
    // its own to replace the platform's momentum: it must not see this one.
    TwoListsFixture f;
    int heard = 0;
    f.dispatcher.addHandler(f.root->right.get(), [&](const cw::PointerEvent&) { ++heard; });
    f.scroll(100.0f, cw::ScrollPhase::began, 0.0f);
    f.scroll(100.0f, cw::ScrollPhase::update, 20.0f);
    f.scroll(100.0f, cw::ScrollPhase::ended, 0.0f);
    for (int i = 0; i < 5; ++i) f.scroll(300.0f, cw::ScrollPhase::momentum, 15.0f);
    EXPECT_EQ(heard, 0);
}

TEST(ScrollGestureLatching, AListThatGoesAwayLeavesTheGesture)
{
    TwoListsFixture f;
    f.scroll(100.0f, cw::ScrollPhase::direct, 20.0f);
    f.root->left->detach();
    f.root->left.reset();
    f.scroll(300.0f, cw::ScrollPhase::direct, 20.0f);   // still scrolling: what is there now takes it
    EXPECT_FLOAT_EQ(f.right->offset(), 20.0f);
}
