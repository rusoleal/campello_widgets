#include <gtest/gtest.h>

#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/line_breaker.hpp>
#include <campello_widgets/ui/paragraph.hpp>
#include <campello_widgets/ui/text_editing_controller.hpp>
#include <campello_widgets/ui/tween.hpp>
#include <campello_widgets/widgets/directionality.hpp>
#include <campello_widgets/widgets/grid_view.hpp>
#include <campello_widgets/widgets/list_view.hpp>
#include <campello_widgets/widgets/localizations.hpp>
#include <campello_widgets/widgets/tooltip.hpp>
#include <campello_widgets/widgets/wrap.hpp>

#include <string>

namespace cw = systems::leal::campello_widgets;
using cw::testing::WidgetTester;

namespace
{
    cw::WidgetRef box(int key, float w, float h)
    {
        auto b = std::make_shared<cw::SizedBox>(w, h);
        b->key = std::make_shared<cw::ValueKey<int>>(key);
        return b;
    }

    cw::WidgetRef rtl(cw::WidgetRef child)
    {
        return std::make_shared<cw::Directionality>(cw::TextDirection::rtl, std::move(child));
    }

    cw::Rect rectOf(WidgetTester& t, int key)
    {
        const auto* e = t.findByKey(cw::ValueKey<int>(key));
        EXPECT_NE(e, nullptr) << "no element keyed " << key;
        const auto r = e ? t.rectOf(e) : std::nullopt;
        EXPECT_TRUE(r.has_value());
        return r.value_or(cw::Rect{});
    }

    // Records what a build sees.
    struct DirectionReader : cw::StatelessWidget
    {
        cw::TextDirection* seen;
        explicit DirectionReader(cw::TextDirection* s) : seen(s) {}
        cw::WidgetRef build(cw::BuildContext& context) const override
        {
            *seen = cw::Directionality::of(context);
            return std::make_shared<cw::SizedBox>();
        }
    };
}

// ---------------------------------------------------------------------------
// Values
// ---------------------------------------------------------------------------

TEST(Directionality, LanguagesAndScripts)
{
    for (const char* tag : {"ar", "ar-EG", "fa", "ur-PK", "he", "iw", "yi", "ps", "sd", "ug", "dv", "ckb", "ku-Arab", "pa-Arab"})
        EXPECT_EQ(cw::textDirectionOf(cw::Locale::parse(tag)), cw::TextDirection::rtl) << tag;
    for (const char* tag : {"en", "es", "zh-Hans", "ja", "hi", "bn", "ta", "th", "sw", "tr", "ku", "ku-Latn", "az-Cyrl"})
        EXPECT_EQ(cw::textDirectionOf(cw::Locale::parse(tag)), cw::TextDirection::ltr) << tag;
}

TEST(Directionality, DirectionalInsetsAndAlignmentResolve)
{
    const auto d = cw::EdgeInsets::directional(1, 2, 3, 4);
    EXPECT_EQ(d.resolve(cw::TextDirection::ltr), (cw::EdgeInsets{1, 2, 3, 4}));
    EXPECT_EQ(d.resolve(cw::TextDirection::rtl), (cw::EdgeInsets{3, 2, 1, 4}));
    const auto p = cw::EdgeInsets::only(1, 2, 3, 4);
    EXPECT_EQ(p.resolve(cw::TextDirection::rtl), p) << "physical insets never flip";

    EXPECT_EQ(cw::Alignment::centerStart().resolve(cw::TextDirection::rtl), cw::Alignment::centerRight());
    EXPECT_EQ(cw::Alignment::topEnd().resolve(cw::TextDirection::ltr), cw::Alignment::topRight());
    EXPECT_EQ(cw::Alignment::topLeft().resolve(cw::TextDirection::rtl), cw::Alignment::topLeft());
}

TEST(Directionality, LerpKeepsTheKind)
{
    const auto a = cw::lerp<cw::EdgeInsets>(cw::EdgeInsets::directional(0, 0, 10, 0), cw::EdgeInsets::directional(10, 0, 0, 0), 0.5);
    EXPECT_TRUE(a.is_directional);
    EXPECT_FLOAT_EQ(a.left, 5.0f);
    // Physical to directional: resolved for the direction first.
    const auto b = cw::lerp(cw::EdgeInsets::only(0, 0, 0, 0), cw::EdgeInsets::directional(10, 0, 0, 0), 1.0, cw::TextDirection::rtl);
    EXPECT_FALSE(b.is_directional);
    EXPECT_FLOAT_EQ(b.right, 10.0f);
    const auto c = cw::lerp(cw::Alignment::centerLeft(), cw::Alignment::centerStart(), 1.0, cw::TextDirection::rtl);
    EXPECT_FLOAT_EQ(c.x, 1.0f);
}

// ---------------------------------------------------------------------------
// Inheritance
// ---------------------------------------------------------------------------

TEST(Directionality, ReachesBuildsAndFallsBackToTheLocale)
{
    WidgetTester t;
    cw::TextDirection seen = cw::TextDirection::ltr;
    t.pumpWidget(rtl(std::make_shared<DirectionReader>(&seen)));
    EXPECT_EQ(seen, cw::TextDirection::rtl);

    t.pumpWidget(std::make_shared<cw::Localizations>(cw::Locale{"fa", "", ""}, std::make_shared<DirectionReader>(&seen)));
    EXPECT_EQ(seen, cw::TextDirection::rtl) << "a right-to-left locale without a Directionality";

    t.pumpWidget(std::make_shared<cw::Localizations>(cw::Locale{"fa", "", ""},
        std::make_shared<cw::Directionality>(cw::TextDirection::ltr, std::make_shared<DirectionReader>(&seen))));
    EXPECT_EQ(seen, cw::TextDirection::ltr) << "a Directionality wins over the locale";

    t.pumpWidget(std::make_shared<DirectionReader>(&seen));
    EXPECT_EQ(seen, cw::TextDirection::ltr) << "left to right without either";
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

TEST(Directionality, RowRunsFromTheRight)
{
    WidgetTester t({400.0f, 100.0f});
    auto row = [] { return std::make_shared<cw::Row>(std::vector<cw::WidgetRef>{box(1, 50, 20), box(2, 30, 20)}); };

    t.pumpWidget(row());
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 0.0f);
    EXPECT_FLOAT_EQ(rectOf(t, 2).x, 50.0f);

    t.pumpWidget(rtl(row()));
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 350.0f);
    EXPECT_FLOAT_EQ(rectOf(t, 2).x, 320.0f);
}

TEST(Directionality, ColumnStartIsTheRight)
{
    WidgetTester t({400.0f, 300.0f});
    auto col = std::make_shared<cw::Column>(std::vector<cw::WidgetRef>{box(1, 50, 20)});
    col->cross_axis_alignment = cw::CrossAxisAlignment::start;
    auto sized = std::make_shared<cw::SizedBox>(200.0f, 100.0f, col);
    t.pumpWidget(rtl(std::make_shared<cw::Align>(cw::Alignment::topLeft(), sized)));
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 150.0f);
}

TEST(Directionality, ChangingItRelaysOut)
{
    WidgetTester t({400.0f, 100.0f});
    auto row = [] { return std::make_shared<cw::Row>(std::vector<cw::WidgetRef>{box(1, 50, 20)}); };
    t.pumpWidget(std::make_shared<cw::Directionality>(cw::TextDirection::ltr, row()));
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 0.0f);
    t.pumpWidget(std::make_shared<cw::Directionality>(cw::TextDirection::rtl, row()));
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 350.0f);
    t.pumpWidget(std::make_shared<cw::Directionality>(cw::TextDirection::ltr, row()));
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 0.0f);
}

TEST(Directionality, PaddingAndAlignResolve)
{
    WidgetTester t({400.0f, 100.0f});
    auto padded = std::make_shared<cw::Padding>();
    padded->padding = cw::EdgeInsets::directional(40, 0, 0, 0);
    padded->child   = std::make_shared<cw::Align>(cw::Alignment::topStart(), box(1, 10, 10));
    t.pumpWidget(rtl(padded));
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 350.0f) << "40 from the right, at its start";

    auto physical = std::make_shared<cw::Padding>();
    physical->padding = cw::EdgeInsets::only(40, 0, 0, 0);
    physical->child   = std::make_shared<cw::Align>(cw::Alignment::topLeft(), box(2, 10, 10));
    t.pumpWidget(rtl(physical));
    EXPECT_FLOAT_EQ(rectOf(t, 2).x, 40.0f) << "physical values don't flip";
}

TEST(Directionality, StackAlignsAndPositionsByStartAndEnd)
{
    WidgetTester t({400.0f, 300.0f});
    auto stack = cw::Stack::create(cw::StackFit::loose, {
        box(1, 20, 20),
        cw::Positioned::directional(10.0f, 0.0f, std::nullopt, std::nullopt, 30.0f, 30.0f, box(2, 30, 30)),
    });
    t.pumpWidget(rtl(stack));
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 380.0f) << "non-positioned: top start, the top right";
    EXPECT_FLOAT_EQ(rectOf(t, 2).x, 360.0f) << "start 10: 10 from the right";

    t.pumpWidget(stack);
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 0.0f);
    EXPECT_FLOAT_EQ(rectOf(t, 2).x, 10.0f);
}

TEST(Directionality, WrapFillsRunsFromTheRight)
{
    WidgetTester t({100.0f, 300.0f});
    auto wrap = std::make_shared<cw::Wrap>();
    wrap->children = {box(1, 40, 10), box(2, 40, 10), box(3, 40, 10)};
    t.pumpWidget(rtl(wrap));
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 60.0f);
    EXPECT_FLOAT_EQ(rectOf(t, 2).x, 20.0f);
    EXPECT_FLOAT_EQ(rectOf(t, 3).x, 60.0f) << "the second run starts at the right too";
    EXPECT_FLOAT_EQ(rectOf(t, 3).y, 10.0f);
}

TEST(Directionality, GridFillsRowsFromTheRight)
{
    WidgetTester t({300.0f, 300.0f});
    auto grid = std::make_shared<cw::GridView>();
    grid->cross_axis_count = 3;
    grid->item_count       = 4;
    grid->item_extent      = 50.0f;
    grid->builder = [](cw::BuildContext&, int i) -> cw::WidgetRef { return box(i + 1, 100, 50); };
    t.pumpWidget(rtl(grid));
    t.pump();   // the cells mount during the first layout
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 200.0f);
    EXPECT_FLOAT_EQ(rectOf(t, 3).x, 0.0f);
    EXPECT_FLOAT_EQ(rectOf(t, 4).x, 200.0f);
}

TEST(Directionality, HorizontalListStartsAtTheRightAndScrollsLeftwards)
{
    WidgetTester t({300.0f, 100.0f});
    auto list = std::make_shared<cw::ListView>();
    list->scroll_axis = cw::Axis::horizontal;
    list->item_count  = 10;
    list->item_extent = 100.0f;
    list->builder = [](cw::BuildContext&, int i) -> cw::WidgetRef { return box(i + 1, 100, 100); };
    t.pumpWidget(rtl(list));
    t.pump();   // the items mount during the first layout
    EXPECT_FLOAT_EQ(rectOf(t, 1).x, 200.0f);
    EXPECT_FLOAT_EQ(rectOf(t, 2).x, 100.0f);

    // Dragging to the right brings the next items in from the left.
    t.drag(cw::Offset{150.0f, 50.0f}, cw::Offset{120.0f, 0.0f}, 8);
    t.pump(std::chrono::milliseconds{1000});
    EXPECT_GT(rectOf(t, 2).x, 150.0f) << "the second item moved right, towards the start";
}

// ---------------------------------------------------------------------------
// Controls
// ---------------------------------------------------------------------------

TEST(Directionality, SliderGrowsToTheLeft)
{
    WidgetTester t({220.0f, 100.0f});
    float got = -1.0f;
    auto slider = std::make_shared<cw::Slider>(0.5f, [&](float v) { got = v; });
    t.pumpWidget(rtl(std::make_shared<cw::Align>(cw::Alignment::topLeft(), std::make_shared<cw::SizedBox>(220.0f, 36.0f, slider))));
    t.tap(cw::Offset{12.0f, 18.0f});
    EXPECT_GT(got, 0.95f) << "the left end is the maximum";
    t.tap(cw::Offset{208.0f, 18.0f});
    EXPECT_LT(got, 0.05f) << "the right end is the minimum";
}

TEST(Directionality, TooltipWithoutLongPressLeavesTheChildsOwn)
{
    WidgetTester t;
    int long_presses = 0;
    auto gd = std::make_shared<cw::GestureDetector>();
    gd->on_long_press = [&] { ++long_presses; };
    gd->child = box(1, 100, 100);
    auto tip = std::make_shared<cw::Tooltip>("tip", gd);
    tip->show_on_long_press = false;
    t.pumpWidget(std::make_shared<cw::Align>(cw::Alignment::topLeft(), tip));
    t.longPress(cw::Offset{50.0f, 50.0f});
    t.pump(std::chrono::milliseconds{100});
    EXPECT_EQ(long_presses, 1);
}

TEST(Directionality, TextEditingDeletesWholeCharacters)
{
    cw::TextEditingController c;
    c.setText("aé日");
    c.setSelection(static_cast<int>(c.text().size()), static_cast<int>(c.text().size()));
    c.deleteBackward();
    EXPECT_EQ(c.text(), "aé");
    c.deleteBackward();
    EXPECT_EQ(c.text(), "a");
    c.setText("سلام");
    c.setSelection(0, 0);
    c.deleteForward();
    EXPECT_EQ(c.text(), "لام");
    EXPECT_EQ(c.nextBoundary(0), 2);
    EXPECT_EQ(c.previousBoundary(2), 0);
}

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------

namespace
{
    // One unit per code point.
    float units(std::string_view s)
    {
        float n = 0.0f;
        for (unsigned char ch : s) if ((ch & 0xC0) != 0x80) n += 1.0f;
        return n;
    }
}

TEST(LineBreaker, SpacesAndNewlines)
{
    const auto lines = cw::breakLines("one two three\nfour", 8.0f, units);
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(lines[0], "one two");
    EXPECT_EQ(lines[1], "three");
    EXPECT_EQ(lines[2], "four");
    EXPECT_EQ(cw::breakLines("a\nb", INFINITY, units).size(), 2u) << "newlines break even unbounded";
    EXPECT_EQ(cw::breakLines("", 10.0f, units).size(), 1u);
}

TEST(LineBreaker, ChineseAndJapaneseBreakBetweenCharacters)
{
    const auto lines = cw::breakLines("新しい絵を描く", 3.0f, units);
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(lines[0], "新しい");
    EXPECT_EQ(lines[1], "絵を描");
    EXPECT_EQ(lines[2], "く");
    // A closing mark never starts a line: "描。" stay together.
    const auto kinsoku = cw::breakLines("絵を描く。", 4.0f, units);
    ASSERT_EQ(kinsoku.size(), 2u);
    EXPECT_EQ(kinsoku[0], "絵を描");
    EXPECT_EQ(kinsoku[1], "く。");
}

TEST(LineBreaker, CutsLongWordsBetweenClustersOnly)
{
    const auto word = cw::breakLines("abcdefgh", 3.0f, units);
    ASSERT_EQ(word.size(), 3u);
    EXPECT_EQ(word[0], "abc");
    EXPECT_EQ(word[2], "gh");
    // Thai: a vowel mark (U+0E34) stays with its consonant.
    const std::string thai = "กินข้าว";   // กินข้าว
    for (const auto& line : cw::breakLines(thai, 2.0f, units))
    {
        ASSERT_FALSE(line.empty());
        const char32_t first = (static_cast<unsigned char>(line[0]) & 0x0F) << 12 |
                               (static_cast<unsigned char>(line[1]) & 0x3F) << 6 |
                               (static_cast<unsigned char>(line[2]) & 0x3F);
        EXPECT_FALSE(cw::line_breaking::joinsPrevious(first)) << "a line starts with a mark";
    }
}

TEST(Paragraph, RightToLeftRunsGoFromTheRight)
{
    cw::ParagraphStyle style;
    style.text_direction = cw::TextDirection::rtl;
    cw::ParagraphBuilder b(style);
    cw::TextStyle bold;
    bold.font_weight = cw::FontWeight::bold;
    b.addText("سلام ");      // 1st run: Arabic
    b.pushStyle(bold);
    b.addText("Pure Draw");  // 2nd run: Latin, its own style
    b.pop();
    auto p = b.build();
    p.layout(1000.0f);
    const auto arabic = p.getBoxesForRange(0, 2);
    const auto latin  = p.getBoxesForRange(std::string("سلام ").size(), std::string("سلام ").size() + 4);
    ASSERT_FALSE(arabic.empty());
    ASSERT_FALSE(latin.empty());
    EXPECT_GT(arabic.front().x, latin.front().x) << "the first (Arabic) run is to the right of the Latin one";
}

