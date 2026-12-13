// A trackpad's pinch and rotate (PointerEventKind::pinch): a signal routed
// like scroll, to Listener::on_pointer_signal and GestureDetector's
// on_scale_*; scrollables ignore it.

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/widgets/gesture_detector.hpp>
#include <campello_widgets/widgets/listener.hpp>

#include <cmath>
#include <vector>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

TEST(TrackpadPinch, GestureDetectorScalesAndTurns)
{
    int starts = 0, updates = 0, ends = 0;
    float scale = 0.0f, rotation = 0.0f;
    int pointers = 0;
    cw::Offset local{-1.0f, -1.0f};
    auto det = std::make_shared<cw::GestureDetector>();
    det->on_scale_start  = [&](cw::ScaleStartDetails d) { ++starts; pointers = d.pointer_count; };
    det->on_scale_update = [&](cw::ScaleUpdateDetails d) {
        ++updates;
        scale = d.scale;
        rotation = d.rotation;
        local = d.local_focal_point;
    };
    det->on_scale_end = [&](cw::ScaleEndDetails) { ++ends; };
    det->child = cw::SizedBox::create(200.0f, 100.0f, nullptr);
    auto root = cw::Align::create(cw::Alignment::topLeft(),
                                  std::make_shared<cw::Padding>(cw::EdgeInsets::all(10.0f), det));

    cwt::WidgetTester tester({300.0f, 200.0f});
    tester.pumpWidget(root);
    tester.pinch({60.0f, 40.0f}, 2.0f, 0.5f, 4);

    EXPECT_EQ(starts, 1);
    EXPECT_EQ(updates, 4);
    EXPECT_EQ(ends, 1);
    EXPECT_EQ(pointers, 2);
    EXPECT_NEAR(scale, 2.0f, 1e-4f);
    EXPECT_NEAR(rotation, 0.5f, 1e-5f);
    EXPECT_NEAR(local.x, 50.0f, 1e-3f);   // in the detector's own space
    EXPECT_NEAR(local.y, 30.0f, 1e-3f);

    // A second gesture starts again from 1.
    tester.pinch({60.0f, 40.0f}, 0.5f, 0.0f, 2);
    EXPECT_EQ(starts, 2);
    EXPECT_NEAR(scale, 0.5f, 1e-4f);
    EXPECT_NEAR(rotation, 0.0f, 1e-6f);
}

TEST(TrackpadPinch, ListenerGetsItAsASignal)
{
    std::vector<cw::PointerEvent> got;
    auto listener = std::make_shared<cw::Listener>(cw::SizedBox::create(100.0f, 100.0f, nullptr));
    listener->on_pointer_signal = [&](const cw::PointerEvent& e) { got.push_back(e); };
    cwt::WidgetTester tester({200.0f, 200.0f});
    tester.pumpWidget(cw::Align::create(cw::Alignment::topLeft(), listener));

    tester.pinch({50.0f, 50.0f}, 1.5f, 0.0f, 1);
    ASSERT_EQ(got.size(), 3u);
    EXPECT_EQ(got[0].kind, cw::PointerEventKind::pinch);
    EXPECT_EQ(got[0].scroll_phase, cw::ScrollPhase::began);
    EXPECT_EQ(got[1].scroll_phase, cw::ScrollPhase::update);
    EXPECT_NEAR(got[1].pinch_scale, 1.5f, 1e-5f);
    EXPECT_EQ(got[2].scroll_phase, cw::ScrollPhase::ended);

    // Outside the listener: not routed to it.
    got.clear();
    tester.pinch({150.0f, 150.0f}, 1.5f);
    EXPECT_TRUE(got.empty());
}

TEST(TrackpadPinch, AScrollViewDoesntScroll)
{
    std::vector<cw::WidgetRef> rows;
    for (int i = 0; i < 40; ++i) rows.push_back(cw::SizedBox::create(100.0f, 30.0f, nullptr));
    auto controller = std::make_shared<cw::ScrollController>();
    auto view = std::make_shared<cw::SingleChildScrollView>();
    view->controller = controller;
    view->child = std::make_shared<cw::Column>(rows);
    cwt::WidgetTester tester({200.0f, 200.0f});
    tester.pumpWidget(view);

    tester.pinch({100.0f, 100.0f}, 3.0f, 1.0f);
    tester.pump(std::chrono::milliseconds{500});
    EXPECT_EQ(controller->offset(), 0.0f);
    tester.scroll({100.0f, 100.0f}, {0.0f, 60.0f});   // a scroll still scrolls
    tester.pump(std::chrono::milliseconds{500});
    EXPECT_GT(controller->offset(), 0.0f);
}
