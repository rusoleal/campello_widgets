#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>

namespace cw = systems::leal::campello_widgets;
using cw::testing::WidgetTester;

namespace
{
    cw::WidgetRef underneath(int& taps)
    {
        auto g    = std::make_shared<cw::GestureDetector>();
        g->on_tap = [&taps] { ++taps; };
        g->child  = std::make_shared<cw::SizedBox>(200.0f, 200.0f);
        return g;
    }
} // namespace

TEST(SizedBox, ExpandFillsLooseConstraintsWithOrWithoutAChild)
{
    // Flutter's SizedBox.expand: infinite both ways, clamped to the maximum.
    WidgetTester tester({200.0f, 100.0f});
    auto empty = cw::SizedBox::expand();
    empty->key = std::make_shared<cw::ValueKey<int>>(1);
    tester.pumpWidget(std::make_shared<cw::Center>(empty));

    const auto r = tester.rectOf(tester.findByKey(cw::ValueKey<int>(1)));
    ASSERT_TRUE(r.has_value());
    EXPECT_FLOAT_EQ(r->width, 200.0f);
    EXPECT_FLOAT_EQ(r->height, 100.0f);
}

TEST(ModalBarrier, TakesEveryTapEvenWhenClearAndNotDismissible)
{
    WidgetTester tester({200.0f, 200.0f});
    int  below = 0;
    auto stack = cw::Stack::create(cw::StackFit::expand, {
        underneath(below),
        cw::ModalBarrier::create(cw::Color::transparent(), /*dismissible=*/false),
    });
    tester.pumpWidget(stack);
    tester.tap({100.0f, 100.0f});
    EXPECT_EQ(below, 0);
}

TEST(ModalBarrier, ADismissibleBarrierCallsOnDismiss)
{
    WidgetTester tester({200.0f, 200.0f});
    int  below = 0, dismissed = 0;
    auto stack = cw::Stack::create(cw::StackFit::expand, {
        underneath(below),
        cw::ModalBarrier::create(cw::Color::fromRGBA(0.0f, 0.0f, 0.0f, 0.5f), true, [&] { ++dismissed; }),
    });
    tester.pumpWidget(stack);
    tester.tap({100.0f, 100.0f});
    EXPECT_EQ(dismissed, 1);
    EXPECT_EQ(below, 0);
}

TEST(ModalBarrier, WorksOutsideAStackToo)
{
    // It fills what it's given, as Flutter's, instead of needing a Stack parent.
    WidgetTester tester({200.0f, 200.0f});
    int  dismissed = 0;
    auto barrier = cw::ModalBarrier::create(cw::Color::transparent(), true, [&] { ++dismissed; });
    tester.pumpWidget(std::make_shared<cw::Center>(barrier));
    tester.tap({20.0f, 20.0f});
    EXPECT_EQ(dismissed, 1);
}
