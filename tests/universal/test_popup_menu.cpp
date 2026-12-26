// Flutter's popup menus: RelativeRect, CustomSingleChildLayout, showMenu()
// and its layout, the entries, PopupMenuButton, and Navigator::of's root.

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/render_opacity.hpp>
#include <campello_widgets/ui/render_colored_box.hpp>
#include <campello_widgets/ui/render_flex.hpp>
#include <functional>

#include <chrono>
#include <optional>
#include <string>

namespace cw  = systems::leal::campello_widgets;
namespace cwt = systems::leal::campello_widgets::testing;

namespace
{
    std::shared_ptr<cw::PopupMenuItem<int>> menuItem(int value, const char* label)
    {
        return std::make_shared<cw::PopupMenuItem<int>>(value, std::make_shared<cw::Text>(label));
    }

    std::vector<cw::PopupMenuEntryRef<int>> threeItems()
    {
        return {menuItem(1, "One"), menuItem(2, "Two"), menuItem(3, "Three")};
    }

    /// A Navigator whose home page is `content` (an expanded box by
    /// default); `ctx` is a context on that page.
    struct MenuTest : ::testing::Test
    {
        cwt::WidgetTester tester{{400.0f, 300.0f}};
        cw::BuildContext* ctx = nullptr;

        void mount(cw::WidgetRef content = nullptr)
        {
            auto home = std::make_shared<cw::PageRouteBuilder<>>(
                [this, content](cw::BuildContext&, auto, auto) -> cw::WidgetRef {
                    return cw::Builder::create([this, content](cw::BuildContext& c) -> cw::WidgetRef {
                        ctx = &c;
                        return content ? content : cw::SizedBox::expand();
                    });
                });
            auto navigator           = std::make_shared<cw::Navigator>();
            navigator->initial_route = home;
            tester.pumpWidget(navigator);
        }

        /// A menu at a point, as a context menu opens.
        cw::Future<std::optional<int>> openAt(float x, float y, std::vector<cw::PopupMenuEntryRef<int>> items,
                                              cw::ShowMenuOptions<int> options = {})
        {
            auto f = cw::showMenu<int>(*ctx, cw::RelativeRect::fromSize(cw::Rect::fromLTWH(x, y, 0.0f, 0.0f), {400.0f, 300.0f}),
                                       std::move(items), std::move(options));
            tester.pumpAndSettle();
            return f;
        }

        std::optional<cw::Rect> rect(const char* text) { return tester.rectOf(tester.findText(text)); }

        /// The nearest render ancestor of `text`'s of type R, or nullptr.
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

// ---------------------------------------------------------------------------
// RelativeRect
// ---------------------------------------------------------------------------

TEST(RelativeRect, IsTheDistancesFromTheContainersEdges)
{
    const auto r = cw::RelativeRect::fromRect(cw::Rect::fromLTWH(110.0f, 60.0f, 10.0f, 10.0f),
                                              cw::Rect::fromLTWH(10.0f, 10.0f, 800.0f, 600.0f));
    EXPECT_EQ(r, cw::RelativeRect::fromLTRB(100.0f, 50.0f, 690.0f, 540.0f));
    EXPECT_EQ(cw::RelativeRect::fromSize(cw::Rect::fromLTWH(100.0f, 50.0f, 10.0f, 10.0f), {800.0f, 600.0f}), r);

    const cw::Rect back = r.toRect(cw::Rect::fromLTWH(10.0f, 10.0f, 800.0f, 600.0f));
    EXPECT_FLOAT_EQ(back.x, 110.0f);
    EXPECT_FLOAT_EQ(back.width, 10.0f);
    EXPECT_FLOAT_EQ(r.toSize({800.0f, 600.0f}).height, 10.0f);
    EXPECT_EQ(r.shift({5.0f, -5.0f}), cw::RelativeRect::fromLTRB(105.0f, 45.0f, 685.0f, 545.0f));
    EXPECT_EQ(r.deflate(10.0f), cw::RelativeRect::fromLTRB(110.0f, 60.0f, 700.0f, 550.0f));
    EXPECT_TRUE(r.hasInsets());
}

// ---------------------------------------------------------------------------
// CustomSingleChildLayout
// ---------------------------------------------------------------------------

namespace
{
    struct BottomRightHalf : cw::SingleChildLayoutDelegate
    {
        int* relayouts = nullptr;
        cw::BoxConstraints getConstraintsForChild(const cw::BoxConstraints& c) const override
        {
            return cw::BoxConstraints::loose(c.max_width / 2.0f, c.max_height / 2.0f);
        }
        cw::Offset getPositionForChild(const cw::Size& size, const cw::Size& child) const override
        {
            if (relayouts) ++*relayouts;
            return {size.width - child.width, size.height - child.height};
        }
        bool shouldRelayout(const cw::SingleChildLayoutDelegate&) const override { return false; }
    };
}

TEST(CustomSingleChildLayout, TheDelegateSizesAndPlacesTheChild)
{
    auto key      = std::make_shared<cw::ValueKey<int>>(1);
    auto delegate = std::make_shared<BottomRightHalf>();
    auto box      = cw::SizedBox::expand();
    box->key      = key;
    cwt::WidgetTester tester({400.0f, 300.0f});
    tester.pumpWidget(std::make_shared<cw::CustomSingleChildLayout>(delegate, box));

    const auto r = tester.rectOf(tester.findByKey(*key));
    ASSERT_TRUE(r);
    EXPECT_FLOAT_EQ(r->x, 200.0f);
    EXPECT_FLOAT_EQ(r->y, 150.0f);
    EXPECT_FLOAT_EQ(r->width, 200.0f);
    EXPECT_FLOAT_EQ(r->height, 150.0f);
}

TEST(CustomSingleChildLayout, ADelegateOfTheSameTypeLaysOutAgainOnlyIfItSaysSo)
{
    int relayouts = 0;
    auto make = [&relayouts] {
        auto d = std::make_shared<BottomRightHalf>();
        d->relayouts = &relayouts;
        return std::make_shared<cw::CustomSingleChildLayout>(d, cw::SizedBox::expand());
    };
    cwt::WidgetTester tester({400.0f, 300.0f});
    tester.pumpWidget(make());
    ASSERT_EQ(relayouts, 1);
    tester.pumpWidget(make());   // shouldRelayout() is false
    EXPECT_EQ(relayouts, 1);
}

// ---------------------------------------------------------------------------
// Flex: stretching to an unbounded cross axis
// ---------------------------------------------------------------------------

TEST(Flex, StretchToAnUnboundedWidthTakesTheWidestChild)
{
    // As a stretched column's intrinsic width in Flutter: what IntrinsicWidth measures.
    auto narrow = cw::SizedBox::create(30.0f, 10.0f);
    auto wide   = cw::SizedBox::create(70.0f, 10.0f);
    auto narrow_key = std::make_shared<cw::ValueKey<int>>(1);
    auto column_key = std::make_shared<cw::ValueKey<int>>(2);
    auto padded = std::make_shared<cw::Padding>(cw::EdgeInsets::zero(), narrow);
    padded->key = narrow_key;
    auto column = std::make_shared<cw::Column>(std::vector<cw::WidgetRef>{padded, wide});
    column->main_axis_size       = cw::MainAxisSize::min;
    column->cross_axis_alignment = cw::CrossAxisAlignment::stretch;
    auto measured = std::make_shared<cw::IntrinsicWidth>(column);
    measured->key = column_key;
    cwt::WidgetTester tester({400.0f, 300.0f});
    tester.pumpWidget(cw::Align::create(cw::Alignment::topLeft(), measured));

    const auto col = tester.rectOf(tester.findByKey(*column_key));
    ASSERT_TRUE(col);
    EXPECT_FLOAT_EQ(col->width, 70.0f);
    // Then stretched to it.
    const auto first = tester.rectOf(tester.findByKey(*narrow_key));
    ASSERT_TRUE(first);
    EXPECT_FLOAT_EQ(first->width, 70.0f);
}

// ---------------------------------------------------------------------------
// showMenu: results
// ---------------------------------------------------------------------------

TEST_F(MenuTest, ChoosingAnItemGivesItsValue)
{
    mount();
    std::optional<int> result;
    bool done = false;
    openAt(100.0f, 50.0f, threeItems()).then([&](std::optional<int> v) { result = v; done = true; });
    ASSERT_TRUE(rect("Two"));
    ASSERT_TRUE(tester.tap(tester.findText("Two")));
    tester.pumpAndSettle();
    EXPECT_TRUE(done);
    EXPECT_EQ(result, 2);
    EXPECT_EQ(tester.findText("Two"), nullptr) << "the menu has closed";
}

TEST_F(MenuTest, TappingOutsideDismissesTheMenuWithNoValue)
{
    mount();
    std::optional<int> result = 99;
    bool done = false;
    openAt(100.0f, 50.0f, threeItems()).then([&](std::optional<int> v) { result = v; done = true; });
    tester.tap(cw::Offset{380.0f, 280.0f});
    tester.pumpAndSettle();
    EXPECT_TRUE(done);
    EXPECT_FALSE(result.has_value());
    EXPECT_EQ(tester.findText("One"), nullptr);
}

TEST_F(MenuTest, AnItemPopsTheMenuThenRunsItsOnTap)
{
    mount();
    std::vector<std::string> order;
    auto item    = menuItem(7, "Seven");
    item->on_tap = [&] { order.push_back("on_tap"); };
    openAt(10.0f, 10.0f, {item}).then([&](std::optional<int> v) { order.push_back("result " + std::to_string(v.value_or(-1))); });
    ASSERT_TRUE(tester.tap(tester.findText("Seven")));
    tester.pumpAndSettle();
    ASSERT_EQ(order.size(), 2u);
    EXPECT_EQ(order[0], "on_tap") << "the result comes as a microtask, after the tap";
    EXPECT_EQ(order[1], "result 7");
}

TEST_F(MenuTest, AnItemWithNoValueClosesTheMenuAsCancelled)
{
    mount();
    std::optional<int> result = 99;
    openAt(10.0f, 10.0f, {std::make_shared<cw::PopupMenuItem<int>>(std::nullopt, std::make_shared<cw::Text>("None"))})
        .then([&](std::optional<int> v) { result = v; });
    ASSERT_TRUE(tester.tap(tester.findText("None")));
    tester.pumpAndSettle();
    EXPECT_FALSE(result.has_value());
}

TEST_F(MenuTest, ADisabledItemIgnoresTaps)
{
    mount();
    bool done = false;
    auto off     = menuItem(1, "Off");
    off->enabled = false;
    openAt(10.0f, 10.0f, {off, menuItem(2, "On")}).then([&](std::optional<int>) { done = true; });
    ASSERT_TRUE(tester.tap(tester.findText("Off")));
    tester.pumpAndSettle();
    EXPECT_FALSE(done);
    EXPECT_NE(tester.findText("Off"), nullptr) << "still open";
}

// ---------------------------------------------------------------------------
// showMenu: layout (Flutter's _PopupMenuRouteLayout)
// ---------------------------------------------------------------------------

TEST_F(MenuTest, TheMenuOpensAtThePositionsTopLeft)
{
    mount();
    openAt(100.0f, 50.0f, threeItems());
    const auto one = rect("One");
    ASSERT_TRUE(one);
    // 8 px of menu padding, then a 48 px item with its label centred; 12 px in.
    EXPECT_FLOAT_EQ(one->x, 112.0f);
    EXPECT_NEAR(one->y + one->height / 2.0f, 50.0f + 8.0f + 24.0f, 0.01f);
    const auto two = rect("Two");
    ASSERT_TRUE(two);
    EXPECT_NEAR(two->y - one->y, 48.0f, 0.01f);
}

TEST_F(MenuTest, NearerTheRightEdgeTheMenuGrowsToTheLeft)
{
    mount();
    // 112 px wide (the minimum): its right edge at the position's right.
    openAt(350.0f, 50.0f, threeItems());
    const auto one = rect("One");
    ASSERT_TRUE(one);
    EXPECT_FLOAT_EQ(one->x, 350.0f - 112.0f + 12.0f);
}

TEST_F(MenuTest, TheMenuStaysEightPixelsInsideTheScreen)
{
    mount();
    // Three items: 8 + 3 * 48 + 8 = 160 px tall; at y = 280 it would go off the bottom.
    openAt(2.0f, 280.0f, threeItems());
    const auto one = rect("One");
    ASSERT_TRUE(one);
    EXPECT_FLOAT_EQ(one->x, 8.0f + 12.0f);
    EXPECT_NEAR(one->y + one->height / 2.0f, 300.0f - 8.0f - 160.0f + 8.0f + 24.0f, 0.01f);
}

TEST_F(MenuTest, AMenuTallerThanTheScreenScrolls)
{
    mount();
    // Twelve items: 8 + 12 * 48 + 8 = 592 px, in a 300 px screen. As
    // Flutter's, the menu is the screen less 8 px each side, and scrolls.
    static const char* names[] = {"I1", "I2", "I3", "I4", "I5", "I6", "I7", "I8", "I9", "I10", "I11", "I12"};
    std::vector<cw::PopupMenuEntryRef<int>> items;
    for (int i = 0; i < 12; ++i) items.push_back(menuItem(i + 1, names[i]));
    std::optional<int> result;
    openAt(10.0f, 10.0f, items).then([&](std::optional<int> v) { result = v; });
    auto* scroll = above<cw::RenderSingleChildScrollView>("I1");
    ASSERT_NE(scroll, nullptr) << "the items are in a scroll view";
    EXPECT_FLOAT_EQ(scroll->size().height, 300.0f - 16.0f);
    const auto first = rect("I1");
    ASSERT_TRUE(first);
    EXPECT_NEAR(first->y + first->height / 2.0f, 8.0f + 8.0f + 24.0f, 0.01f) << "from the top, at the first item";
    const auto last = rect("I12");
    ASSERT_TRUE(last);
    EXPECT_GT(last->y, 300.0f) << "the last item is below the screen";

    // Dragged up, the last item comes into view and can be chosen.
    tester.drag(cw::Offset{60.0f, 250.0f}, cw::Offset{0.0f, -400.0f}, 10);
    tester.pumpAndSettle();
    const auto shown = rect("I12");
    ASSERT_TRUE(shown);
    EXPECT_LT(shown->y + shown->height, 300.0f - 8.0f + 0.5f);
    ASSERT_TRUE(tester.tap(tester.findText("I12")));
    tester.pumpAndSettle();
    EXPECT_EQ(result, 12);
}

TEST_F(MenuTest, AShortMenuIsAsTallAsItsItems)
{
    mount();
    openAt(10.0f, 10.0f, threeItems());
    auto* scroll = above<cw::RenderSingleChildScrollView>("One");
    ASSERT_NE(scroll, nullptr);
    EXPECT_FLOAT_EQ(scroll->size().height, 8.0f + 3.0f * 48.0f + 8.0f) << "not the screen's height";
}

TEST_F(MenuTest, TheWidthIsAMultipleOfFiftySixBetweenTheLimits)
{
    mount();
    // A 150 px label: 174 px with its padding, so 224 px (4 * 56). Grown
    // to the left from x = 390, the left edge says the width.
    auto wide = std::make_shared<cw::PopupMenuItem<int>>(1, cw::SizedBox::create(150.0f, 20.0f, std::make_shared<cw::Text>("Wide")));
    openAt(390.0f, 10.0f, {wide});
    const auto label = rect("Wide");
    ASSERT_TRUE(label);
    EXPECT_FLOAT_EQ(label->x, 390.0f - 224.0f + 12.0f);
}

TEST_F(MenuTest, TheInitialValuesItemOpensOverThePositionAndIsHighlighted)
{
    mount();
    cw::ShowMenuOptions<int> options;
    options.initial_value = 3;
    auto f = cw::showMenu<int>(*ctx, cw::RelativeRect::fromSize(cw::Rect::fromLTWH(100.0f, 140.0f, 80.0f, 20.0f), {400.0f, 300.0f}),
                               threeItems(), options);
    tester.pumpAndSettle();
    const auto three = rect("Three");
    ASSERT_TRUE(three);
    EXPECT_NEAR(three->y + three->height / 2.0f, 150.0f, 0.01f) << "the item is centred on the position";

    // Flutter's highlight: a box of colour behind the item, and only that item.
    EXPECT_NE(above<cw::RenderColoredBox>("Three"), nullptr);
    EXPECT_EQ(above<cw::RenderColoredBox>("One"), nullptr);
}

// ---------------------------------------------------------------------------
// Entries
// ---------------------------------------------------------------------------

TEST_F(MenuTest, ACheckedItemShowsItsCheck)
{
    mount();
    auto on  = std::make_shared<cw::CheckedPopupMenuItem<int>>(1, true, std::make_shared<cw::Text>("On"));
    auto off = std::make_shared<cw::CheckedPopupMenuItem<int>>(2, false, std::make_shared<cw::Text>("Off"));
    openAt(10.0f, 10.0f, {on, off});
    const auto on_label  = rect("On");
    const auto off_label = rect("Off");
    ASSERT_TRUE(on_label);
    ASSERT_TRUE(off_label);
    // The 24 px check, then 16 px, then the label: 12 + 24 + 16 in.
    EXPECT_FLOAT_EQ(on_label->x, 10.0f + 12.0f + 24.0f + 16.0f);
    EXPECT_FLOAT_EQ(off_label->x, on_label->x);

    // The check shows only when checked: its fade (the nearest opacity) at 1.
    tester.tap(cw::Offset{380.0f, 280.0f});
    tester.pumpAndSettle();
    openAt(10.0f, 10.0f, {std::make_shared<cw::CheckedPopupMenuItem<int>>(1, true, std::make_shared<cw::Text>("On"))});
    ASSERT_NE(above<cw::RenderOpacity>("\u2713"), nullptr);
    EXPECT_FLOAT_EQ(above<cw::RenderOpacity>("\u2713")->opacity(), 1.0f);
    tester.tap(cw::Offset{380.0f, 280.0f});
    tester.pumpAndSettle();
    openAt(10.0f, 10.0f, {std::make_shared<cw::CheckedPopupMenuItem<int>>(2, false, std::make_shared<cw::Text>("Off"))});
    ASSERT_NE(above<cw::RenderOpacity>("\u2713"), nullptr);
    EXPECT_FLOAT_EQ(above<cw::RenderOpacity>("\u2713")->opacity(), 0.0f);
}

TEST_F(MenuTest, ADividerIsSixteenPixelsTall)
{
    mount();
    openAt(10.0f, 10.0f, {menuItem(1, "One"), std::make_shared<cw::PopupMenuDivider<int>>(), menuItem(2, "Two")});
    const auto one = rect("One");
    const auto two = rect("Two");
    ASSERT_TRUE(one);
    ASSERT_TRUE(two);
    EXPECT_NEAR(two->y - one->y, 48.0f + 16.0f, 0.01f);
}

TEST_F(MenuTest, ItemsFadeInOneAfterAnother)
{
    mount();
    auto f = cw::showMenu<int>(*ctx, cw::RelativeRect::fromLTRB(10.0f, 10.0f, 390.0f, 290.0f), threeItems());
    tester.pump();
    // 300 ms in, unit = 1 / 4.5: the first item fades in over (1/4.5, 2.5/4.5).
    tester.pump(std::chrono::milliseconds(100));   // t = 1/3: the first item is fading in, the last isn't yet
    auto opacityOf = [&](const char* text) -> float {
        for (cw::RenderObject* r = tester.findText(text)->findDescendantRenderObjectElement()->renderObject();
             r; r = r->parent())
            if (auto* o = dynamic_cast<cw::RenderOpacity*>(r)) return o->opacity();
        return -1.0f;
    };
    const float first = opacityOf("One");
    const float last  = opacityOf("Three");
    EXPECT_GT(first, 0.0f);
    EXPECT_LT(first, 1.0f);
    EXPECT_FLOAT_EQ(last, 0.0f);
    tester.pumpAndSettle();
    EXPECT_FLOAT_EQ(opacityOf("Three"), 1.0f);
}

// ---------------------------------------------------------------------------
// PopupMenuButton
// ---------------------------------------------------------------------------

namespace
{
    struct ButtonLog
    {
        int opened = 0, canceled = 0;
        std::optional<int> selected;
    };

    std::shared_ptr<cw::PopupMenuButton<int>> makeButton(ButtonLog& log)
    {
        auto b = std::make_shared<cw::PopupMenuButton<int>>();
        b->child        = cw::SizedBox::create(80.0f, 30.0f, std::make_shared<cw::Text>("Menu"));
        b->item_builder = [](cw::BuildContext&) { return threeItems(); };
        b->on_opened    = [&log] { ++log.opened; };
        b->on_canceled  = [&log] { ++log.canceled; };
        b->on_selected  = [&log](const int& v) { log.selected = v; };
        return b;
    }
}

TEST_F(MenuTest, AButtonOpensItsMenuOverItselfAndReportsTheChoice)
{
    ButtonLog log;
    auto b = makeButton(log);
    mount(cw::Padding::create(cw::EdgeInsets::only(100.0f, 60.0f, 0.0f, 0.0f), cw::Align::create(cw::Alignment::topLeft(), b)));
    ASSERT_TRUE(tester.tap(tester.findText("Menu")));
    tester.pumpAndSettle();
    EXPECT_EQ(log.opened, 1);
    const auto one = rect("One");
    ASSERT_TRUE(one);
    EXPECT_FLOAT_EQ(one->x, 112.0f);
    EXPECT_NEAR(one->y + one->height / 2.0f, 60.0f + 8.0f + 24.0f, 0.01f) << "PopupMenuPosition::over";

    ASSERT_TRUE(tester.tap(tester.findText("Three")));
    tester.pumpAndSettle();
    EXPECT_EQ(log.selected, 3);
    EXPECT_EQ(log.canceled, 0);
}

TEST_F(MenuTest, AButtonsMenuUnderItOpensBelowIt)
{
    ButtonLog log;
    auto b      = makeButton(log);
    b->position = cw::PopupMenuPosition::under;
    mount(cw::Padding::create(cw::EdgeInsets::only(100.0f, 60.0f, 0.0f, 0.0f), cw::Align::create(cw::Alignment::topLeft(), b)));
    ASSERT_TRUE(tester.tap(tester.findText("Menu")));
    tester.pumpAndSettle();
    const auto one = rect("One");
    ASSERT_TRUE(one);
    EXPECT_NEAR(one->y + one->height / 2.0f, 90.0f + 8.0f + 24.0f, 0.01f);
}

TEST_F(MenuTest, DismissingAButtonsMenuCallsOnCanceled)
{
    ButtonLog log;
    mount(cw::Align::create(cw::Alignment::topLeft(), makeButton(log)));
    ASSERT_TRUE(tester.tap(tester.findText("Menu")));
    tester.pumpAndSettle();
    tester.tap(cw::Offset{380.0f, 280.0f});
    tester.pumpAndSettle();
    EXPECT_EQ(log.canceled, 1);
    EXPECT_FALSE(log.selected);
}

TEST_F(MenuTest, AButtonWithNoItemsOrDisabledOpensNothing)
{
    ButtonLog log;
    auto empty          = makeButton(log);
    empty->item_builder = [](cw::BuildContext&) { return std::vector<cw::PopupMenuEntryRef<int>>{}; };
    mount(cw::Align::create(cw::Alignment::topLeft(), empty));
    ASSERT_TRUE(tester.tap(tester.findText("Menu")));
    tester.pumpAndSettle();
    EXPECT_EQ(log.opened, 0);

    auto disabled     = makeButton(log);
    disabled->enabled = false;
    mount(cw::Align::create(cw::Alignment::topLeft(), disabled));
    ASSERT_TRUE(tester.tap(tester.findText("Menu")));
    tester.pumpAndSettle();
    EXPECT_EQ(log.opened, 0);
    EXPECT_EQ(tester.findText("One"), nullptr);
}

TEST_F(MenuTest, AButtonHighlightsItsInitialValueAndOpensOverIt)
{
    ButtonLog log;
    auto b           = makeButton(log);
    b->initial_value = 2;
    mount(cw::Padding::create(cw::EdgeInsets::only(100.0f, 120.0f, 0.0f, 0.0f), cw::Align::create(cw::Alignment::topLeft(), b)));
    ASSERT_TRUE(tester.tap(tester.findText("Menu")));
    tester.pumpAndSettle();
    const auto two = rect("Two");
    ASSERT_TRUE(two);
    EXPECT_NEAR(two->y + two->height / 2.0f, 120.0f + 15.0f, 0.01f) << "Two is over the button's middle";
}

// ---------------------------------------------------------------------------
// Themes
// ---------------------------------------------------------------------------

TEST_F(MenuTest, APopupMenuThemeAtTheCallerStylesTheMenu)
{
    // The menu is built under the Navigator: the theme at showMenu()'s
    // context is carried to it (Flutter's InheritedTheme.capture).
    cw::PopupMenuThemeData data;
    data.menu_padding = cw::EdgeInsets::symmetric(20.0f, 0.0f);
    auto inner = cw::Builder::create([this](cw::BuildContext& c) -> cw::WidgetRef { ctx = &c; return cw::SizedBox::expand(); });
    auto home = std::make_shared<cw::PageRouteBuilder<>>(
        [&](cw::BuildContext&, auto, auto) -> cw::WidgetRef { return std::make_shared<cw::PopupMenuTheme>(data, inner); });
    auto navigator           = std::make_shared<cw::Navigator>();
    navigator->initial_route = home;
    tester.pumpWidget(navigator);

    openAt(100.0f, 50.0f, threeItems());
    const auto one = rect("One");
    ASSERT_TRUE(one);
    EXPECT_NEAR(one->y + one->height / 2.0f, 50.0f + 20.0f + 24.0f, 0.01f);
}

// ---------------------------------------------------------------------------
// Navigator::of(ctx, root_navigator)
// ---------------------------------------------------------------------------

TEST(NavigatorOf, RootNavigatorIsTheOutermost)
{
    cw::NavigatorState* nearest = nullptr;
    cw::NavigatorState* root    = nullptr;
    auto probe = cw::Builder::create([&](cw::BuildContext& c) -> cw::WidgetRef {
        nearest = cw::Navigator::of(c);
        root    = cw::Navigator::of(c, true);
        return cw::SizedBox::expand();
    });
    auto inner           = std::make_shared<cw::Navigator>();
    inner->initial_route = std::make_shared<cw::PageRouteBuilder<>>(
        [probe](cw::BuildContext&, auto, auto) -> cw::WidgetRef { return probe; });
    auto outer           = std::make_shared<cw::Navigator>();
    outer->initial_route = std::make_shared<cw::PageRouteBuilder<>>(
        [inner](cw::BuildContext&, auto, auto) -> cw::WidgetRef { return inner; });
    cwt::WidgetTester tester({400.0f, 300.0f});
    tester.pumpWidget(outer);

    ASSERT_NE(nearest, nullptr);
    ASSERT_NE(root, nullptr);
    EXPECT_NE(nearest, root);
    EXPECT_EQ(nearest->parentNavigator(), root);
    EXPECT_EQ(root->parentNavigator(), nullptr);
}
