#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/widgets/single_child_scroll_view.hpp>
#include <campello_widgets/widgets/text_field.hpp>

#include <memory>
#include <vector>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

// A box that captures a pointer on down (TextField does, so the scroll view
// it sits in doesn't scroll while selecting) used to leave the boxes above it
// with a down and no up: the scroll view kept thinking the button was held
// and, once the field released the pointer, panned with the mouse's hover.

namespace pointer_capture_tests
{
    struct Scene
    {
        std::shared_ptr<cw::ScrollController> scroll = std::make_shared<cw::ScrollController>();
        std::shared_ptr<cw::FocusNode> focus = std::make_shared<cw::FocusNode>();

        cw::WidgetRef build()
        {
            auto field = std::make_shared<cw::TextField>();
            field->controller = std::make_shared<cw::TextEditingController>("12");
            field->focus_node = focus;
            std::vector<cw::WidgetRef> rows;
            rows.push_back(cw::SizedBox::create(300.0f, 40.0f, field));
            for (int i = 0; i < 30; ++i) rows.push_back(cw::SizedBox::create(300.0f, 40.0f, nullptr));
            auto list = std::make_shared<cw::SingleChildScrollView>();
            list->controller = scroll;
            list->child = std::make_shared<cw::Column>(std::move(rows));
            return cw::Align::create(cw::Alignment::topLeft(), cw::SizedBox::create(300.0f, 200.0f, list));
        }
    };

    TEST(PointerCapture, AfterClickingAFieldTheScrollViewDoesNotPanOnHover)
    {
        Scene scene;
        cwt::WidgetTester tester({400.0f, 400.0f});
        tester.pointer_kind = cw::PointerDeviceKind::mouse;
        tester.pumpWidget(scene.build());
        scene.scroll->jumpTo(0.0f);
        tester.pump();

        tester.tap(cw::Offset{150.0f, 20.0f});
        tester.pump();
        EXPECT_TRUE(scene.focus->hasFocus());

        for (int i = 1; i <= 10; ++i)
        {
            tester.hover({150.0f, 20.0f + 15.0f * static_cast<float>(i)});
            tester.pump();
        }
        EXPECT_FLOAT_EQ(scene.scroll->offset(), 0.0f);
        EXPECT_TRUE(scene.focus->hasFocus());

        // The scroll view still drags from elsewhere.
        tester.drag(cw::Offset{150.0f, 150.0f}, {0.0f, -80.0f}, 8);
        tester.pump();
        EXPECT_GT(scene.scroll->offset(), 0.0f);
    }

    TEST(PointerCapture, DraggingInAFieldSelectsAndDoesNotScroll)
    {
        Scene scene;
        cwt::WidgetTester tester({400.0f, 400.0f});
        tester.pointer_kind = cw::PointerDeviceKind::mouse;
        tester.pumpWidget(scene.build());
        tester.drag(cw::Offset{10.0f, 20.0f}, {0.0f, 100.0f}, 8);
        tester.pump();
        EXPECT_FLOAT_EQ(scene.scroll->offset(), 0.0f);
    }
} // namespace pointer_capture_tests

// FocusNode listeners: TextField takes on_focus_changed, so an app that hands
// it a node listens with addListener(), e.g. to commit on losing focus.
namespace focus_listener_tests
{
    TEST(FocusNodeListeners, AFieldsOwnerHearsItLoseFocus)
    {
        auto first = std::make_shared<cw::FocusNode>();
        auto second = std::make_shared<cw::FocusNode>();
        std::vector<bool> heard;
        const int id = first->addListener([&](bool focused) { heard.push_back(focused); });

        auto field = [](std::shared_ptr<cw::FocusNode> node) {
            auto f = std::make_shared<cw::TextField>();
            f->controller = std::make_shared<cw::TextEditingController>("x");
            f->focus_node = std::move(node);
            return cw::SizedBox::create(200.0f, 40.0f, f);
        };
        cwt::WidgetTester tester({400.0f, 200.0f});
        tester.pointer_kind = cw::PointerDeviceKind::mouse;
        tester.pumpWidget(cw::Align::create(cw::Alignment::topLeft(),
            std::make_shared<cw::Column>(std::vector<cw::WidgetRef>{field(first), field(second)})));

        tester.tap(cw::Offset{100.0f, 20.0f});
        tester.pump();
        EXPECT_TRUE(first->hasFocus());
        tester.tap(cw::Offset{100.0f, 60.0f});
        tester.pump();
        EXPECT_TRUE(second->hasFocus());
        EXPECT_EQ(heard, (std::vector<bool>{true, false}));

        first->removeListener(id);
        tester.tap(cw::Offset{100.0f, 20.0f});
        tester.pump();
        EXPECT_EQ(heard.size(), 2u);
    }

    TEST(FocusNodeListeners, AListenerMayRemoveItselfAndOthersStillHear)
    {
        cw::FocusNode node;
        int a = 0, b = 0;
        int ida = 0;
        ida = node.addListener([&](bool) { ++a; node.removeListener(ida); });
        node.addListener([&](bool) { ++b; });
        cw::FocusManager manager;
        manager.registerNode(&node);
        manager.requestFocus(&node);
        manager.unfocus(&node);
        EXPECT_EQ(a, 1);
        EXPECT_EQ(b, 2);
        manager.unregisterNode(&node);
    }
} // namespace focus_listener_tests

// One text input target per window, the focused field's: a field disposed
// while another has focus used to clear it, and typing then went nowhere.
namespace text_input_target_tests
{
    TEST(TextFieldInputTarget, DisposingAnotherFieldKeepsTypingInTheFocusedOne)
    {
        auto focused = std::make_shared<cw::TextEditingController>("");
        auto focus = std::make_shared<cw::FocusNode>();
        const auto build = [&](bool withOther) {
            auto a = std::make_shared<cw::TextField>();
            a->controller = focused;
            a->focus_node = focus;
            std::vector<cw::WidgetRef> rows{cw::SizedBox::create(200.0f, 40.0f, a)};
            if (withOther)
            {
                auto b = std::make_shared<cw::TextField>();
                b->controller = std::make_shared<cw::TextEditingController>("other");
                rows.push_back(cw::SizedBox::create(200.0f, 40.0f, b));
            }
            return cw::Align::create(cw::Alignment::topLeft(), std::make_shared<cw::Column>(std::move(rows)));
        };
        cwt::WidgetTester tester({400.0f, 200.0f});
        tester.pumpWidget(build(true));
        tester.tap(cw::Offset{100.0f, 20.0f});
        tester.pump();
        ASSERT_TRUE(focus->hasFocus());

        tester.pumpWidget(build(false));  // the other field goes
        tester.pump();
        EXPECT_TRUE(tester.enterText("42"));
        EXPECT_EQ(focused->text(), "42");
    }
} // namespace text_input_target_tests
