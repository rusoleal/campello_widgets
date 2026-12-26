// WidgetTester (inc/campello_widgets/testing/widget_tester.hpp): mounting,
// the fake clock, input, finding elements and where they were painted.
// No GPU needed.

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/gesture_constants.hpp>
#include <campello_widgets/ui/key.hpp>
#include <campello_widgets/ui/text_editing_controller.hpp>
#include <campello_widgets/widgets/animated_container.hpp>
#include <campello_widgets/widgets/gesture_detector.hpp>
#include <campello_widgets/widgets/keyboard_listener.hpp>
#include <campello_widgets/widgets/text_field.hpp>

#include <chrono>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;
using namespace std::chrono_literals;

namespace
{
    // A counter: a "+" button and a label.
    class Counter;
    class CounterState : public cw::State<Counter>
    {
    public:
        cw::WidgetRef build(cw::BuildContext&) override
        {
            auto plus = std::make_shared<cw::GestureDetector>();
            plus->on_tap = [this] { setState([this] { ++count_; }); };
            plus->child  = cw::SizedBox::create(40.0f, 40.0f, std::make_shared<cw::Text>("+"));
            return cw::Align::create(cw::Alignment::topLeft(),
                std::make_shared<cw::Column>(std::vector<cw::WidgetRef>{
                    plus, std::make_shared<cw::Text>("count: " + std::to_string(count_))}));
        }
    private:
        int count_ = 0;
    };
    class Counter : public cw::StatefulWidget
    {
    public:
        std::unique_ptr<cw::StateBase> createState() const override { return std::make_unique<CounterState>(); }
    };

    template<typename W>
    std::shared_ptr<W> keyed(std::shared_ptr<W> w, int id)
    {
        w->key = std::make_shared<cw::ValueKey<int>>(id);
        return w;
    }
} // namespace

TEST(WidgetTester, TapRebuildsState)
{
    cwt::WidgetTester tester({300.0f, 200.0f});
    tester.pumpWidget(std::make_shared<Counter>());
    ASSERT_NE(tester.findText("count: 0"), nullptr);

    ASSERT_TRUE(tester.tap(tester.findText("+")));
    tester.pump();
    EXPECT_NE(tester.findText("count: 1"), nullptr);
    EXPECT_EQ(tester.findText("count: 0"), nullptr);

    tester.tap(tester.findText("+"));
    tester.tap(tester.findText("+"));
    tester.pump();
    EXPECT_NE(tester.findText("count: 3"), nullptr);
}

TEST(WidgetTester, RectsAreWhereThingsWerePainted)
{
    cwt::WidgetTester tester({300.0f, 200.0f});
    tester.pumpWidget(cw::Align::create(cw::Alignment::topLeft(),
        cw::Padding::create(cw::EdgeInsets::all(10.0f),
            keyed(cw::SizedBox::create(50.0f, 20.0f), 7))));

    auto* box = tester.findByKey(cw::ValueKey<int>(7));
    ASSERT_NE(box, nullptr);
    const auto rect = tester.rectOf(box);
    ASSERT_TRUE(rect.has_value());
    EXPECT_FLOAT_EQ(rect->x, 10.0f);
    EXPECT_FLOAT_EQ(rect->y, 10.0f);
    EXPECT_FLOAT_EQ(rect->width, 50.0f);
    EXPECT_FLOAT_EQ(rect->height, 20.0f);
    EXPECT_FLOAT_EQ(tester.centerOf(box).x, 35.0f);
    EXPECT_EQ(tester.findByKey(cw::ValueKey<int>(8)), nullptr);
    EXPECT_NE(tester.findWidget<cw::Padding>(), nullptr);

    // The window size reaches layout at the next pump.
    tester.setSize({100.0f, 100.0f});
    tester.pumpWidget(cw::Align::create(cw::Alignment::bottomRight(),
        keyed(cw::SizedBox::create(50.0f, 20.0f), 7)));
    const auto moved = tester.rectOf(tester.findByKey(cw::ValueKey<int>(7)));
    ASSERT_TRUE(moved.has_value());
    EXPECT_FLOAT_EQ(moved->x, 50.0f);
    EXPECT_FLOAT_EQ(moved->y, 80.0f);
}

TEST(WidgetTester, FakeClockDrivesAnimations)
{
    cwt::WidgetTester tester({300.0f, 200.0f});
    EXPECT_EQ(cw::currentMonotonicMs(), tester.nowMs());

    auto make = [](float width) {
        auto c = std::make_shared<cw::AnimatedContainer>();
        c->width       = width;
        c->height      = 10.0f;
        c->duration_ms = 300.0;
        c->curve       = [](double t) { return t; };  // linear
        c->key         = std::make_shared<cw::ValueKey<int>>(1);
        return cw::Align::create(cw::Alignment::topLeft(), c);
    };
    tester.pumpWidget(make(100.0f));
    auto width = [&] { return tester.rectOf(tester.findByKey(cw::ValueKey<int>(1)))->width; };
    EXPECT_FLOAT_EQ(width(), 100.0f);

    const uint64_t start = tester.nowMs();
    tester.pumpWidget(make(200.0f));  // starts the animation
    tester.pump(150ms);
    EXPECT_EQ(tester.nowMs(), start + 150);
    EXPECT_EQ(cw::currentMonotonicMs(), start + 150);
    EXPECT_GT(width(), 120.0f);
    EXPECT_LT(width(), 180.0f);

    EXPECT_TRUE(tester.pumpAndSettle());
    EXPECT_FLOAT_EQ(width(), 200.0f);
}

TEST(WidgetTester, LongPressAndDrag)
{
    cwt::WidgetTester tester({300.0f, 200.0f});
    int long_presses = 0, taps = 0;
    cw::Offset dragged{0.0f, 0.0f};
    auto target = std::make_shared<cw::GestureDetector>();
    target->on_tap        = [&] { ++taps; };
    target->on_long_press = [&] { ++long_presses; };
    target->on_pan_update = [&](cw::DragUpdateDetails d) { dragged = dragged + d.delta; };
    target->child         = cw::SizedBox::create(100.0f, 100.0f);
    target->key           = std::make_shared<cw::ValueKey<int>>(1);
    tester.pumpWidget(cw::Align::create(cw::Alignment::topLeft(), target));
    auto* element = tester.findByKey(cw::ValueKey<int>(1));

    tester.longPress(tester.centerOf(element));
    tester.pump();
    EXPECT_EQ(long_presses, 1);
    EXPECT_EQ(taps, 0);

    ASSERT_TRUE(tester.drag(element, {60.0f, 0.0f}));
    tester.pump();
    // A pan reports the movement after its slop (36 px for touch).
    EXPECT_FLOAT_EQ(dragged.x, 60.0f - cw::computePanSlop(cw::PointerDeviceKind::touch));
    EXPECT_FLOAT_EQ(dragged.y, 0.0f);
    EXPECT_EQ(taps, 0);
}

TEST(WidgetTester, TypesIntoAFocusedTextField)
{
    cwt::WidgetTester tester({300.0f, 200.0f});
    auto controller = std::make_shared<cw::TextEditingController>();
    auto field = std::make_shared<cw::TextField>();
    field->controller = controller;
    field->key        = std::make_shared<cw::ValueKey<int>>(1);
    tester.pumpWidget(cw::Align::create(cw::Alignment::topLeft(), cw::SizedBox::create(200.0f, 40.0f, field)));

    EXPECT_FALSE(tester.enterText("nobody listening"));  // not focused yet
    ASSERT_TRUE(tester.tap(tester.findByKey(cw::ValueKey<int>(1))));
    tester.pump();
    EXPECT_TRUE(tester.enterText("hello"));
    tester.pump();
    EXPECT_EQ(controller->text(), "hello");

    tester.sendKey(cw::KeyCode::backspace);
    tester.pump();
    EXPECT_EQ(controller->text(), "hell");
    // A focused field's blinking cursor asks for frames forever; settling
    // ignores that.
    EXPECT_TRUE(tester.pumpAndSettle());
}

// An app may keep a field's FocusNode (and controller) across rebuilds, so
// the field keeps the keyboard while its panel is rebuilt. When a rebuild
// makes a new TextField on that node (here: under another parent), the old
// one letting go must leave the node to the new one: before, it cleared the
// handlers the new one had just set, and the field's keys (⌫, Enter, ⌘V)
// went past it to the app's shortcuts.
TEST(WidgetTester, ATextFieldRebuiltOnTheSameFocusNodeStillTakesItsKeys)
{
    cwt::WidgetTester tester({300.0f, 200.0f});
    auto controller = std::make_shared<cw::TextEditingController>("abc");
    auto node       = std::make_shared<cw::FocusNode>();
    auto root       = std::make_shared<cw::FocusNode>();
    int reachedApp  = 0;
    const auto app = [&](bool padded) {
        auto field        = std::make_shared<cw::TextField>();
        field->controller = controller;
        field->focus_node = node;
        field->key        = std::make_shared<cw::ValueKey<int>>(1);
        // In a keyed row of a column that's now another row (as an
        // inspector's sections changing): the column builds the new row,
        // and its field, before the old one goes.
        auto row = keyed(cw::SizedBox::from_width(200.0f, field), padded ? 2 : 1);
        cw::WidgetRef inner = std::make_shared<cw::Column>(std::vector<cw::WidgetRef>{row});
        auto keys          = std::make_shared<cw::KeyboardListener>();
        keys->focus_node   = root;
        keys->on_key_event = [&reachedApp](const cw::KeyEvent& e) {
            if (e.kind == cw::KeyEventKind::down) ++reachedApp;
        };
        keys->child = cw::Align::create(cw::Alignment::topLeft(), inner);
        return keys;
    };
    tester.pumpWidget(app(false));
    tester.pumpWidget(app(true));  // a new TextField, the same node
    tester.pump();

    ASSERT_TRUE(tester.tap(tester.findByKey(cw::ValueKey<int>(1))));
    tester.pump();
    EXPECT_EQ(cw::TextEditingController::focused(), controller.get());
    tester.sendKey(cw::KeyCode::end);
    tester.sendKey(cw::KeyCode::backspace);
    tester.pump();
    EXPECT_EQ(controller->text(), "ab") << "the field took its keys";
    tester.sendKey(cw::KeyCode::v, cw::KeyModifiers::meta);
    EXPECT_EQ(reachedApp, 0) << "⌘V is the field's, not the app's";

    // Rebuilt again while focused: it keeps the keyboard.
    tester.pumpWidget(app(false));
    tester.pump();
    EXPECT_TRUE(node->hasFocus()) << "still focused after another rebuild";
    EXPECT_TRUE(tester.pumpAndSettle());
}

TEST(WidgetTester, TappingAPopupMenuItemClosesTheMenu)
{
    // Choosing an item pops the menu's route: the item's tap must not be
    // called on recognizers the closing menu destroys.
    std::string chosen;
    auto menu = std::make_shared<cw::PopupMenuButton<std::string>>();
    menu->child = cw::SizedBox::create(80.0f, 30.0f, std::make_shared<cw::Text>("Menu"));
    menu->item_builder = [](cw::BuildContext&) {
        std::vector<cw::PopupMenuEntryRef<std::string>> items;
        for (const char* name : {"One", "Two"})
            items.push_back(std::make_shared<cw::PopupMenuItem<std::string>>(name, std::make_shared<cw::Text>(name)));
        return items;
    };
    menu->on_selected = [&chosen](const std::string& v) { chosen = v; };
    auto home = std::make_shared<cw::PageRouteBuilder<>>(
        [menu](cw::BuildContext&, auto, auto) -> cw::WidgetRef { return cw::Align::create(cw::Alignment::topLeft(), menu); });
    auto navigator = std::make_shared<cw::Navigator>();
    navigator->initial_route = home;
    cwt::WidgetTester tester({400.0f, 300.0f});
    tester.pumpWidget(navigator);

    ASSERT_TRUE(tester.tap(tester.findText("Menu")));
    tester.pumpAndSettle();
    ASSERT_NE(tester.findText("Two"), nullptr);
    ASSERT_TRUE(tester.tap(tester.findText("Two")));
    tester.pumpAndSettle();
    EXPECT_EQ(chosen, "Two");
    EXPECT_EQ(tester.findText("Two"), nullptr);
}

TEST(WidgetTester, ChoosingADropdownItemClosesItAndReportsIt)
{
    int chosen = 0;
    auto dropdown = std::make_shared<cw::DropdownButton<int>>();
    dropdown->value = 1;
    dropdown->items = {cw::DropdownMenuItem<int>{1, std::make_shared<cw::Text>("One")},
                       cw::DropdownMenuItem<int>{2, std::make_shared<cw::Text>("Two")}};
    dropdown->on_changed = [&chosen](int v) { chosen = v; };
    auto entry = std::make_shared<cw::OverlayEntry>();
    entry->child = cw::Align::create(cw::Alignment::topLeft(), cw::SizedBox::create(120.0f, 40.0f, dropdown));
    cwt::WidgetTester tester({400.0f, 300.0f});
    tester.pumpWidget(std::make_shared<cw::Overlay>(std::vector<std::shared_ptr<cw::OverlayEntry>>{entry}));

    ASSERT_TRUE(tester.tap(tester.findText("One")));
    tester.pump();
    ASSERT_NE(tester.findText("Two"), nullptr);
    ASSERT_TRUE(tester.tap(tester.findText("Two")));
    tester.pump();
    EXPECT_EQ(chosen, 2);
}
