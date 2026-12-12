#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/widgets/grid_view.hpp>

#include <string>

using namespace systems::leal::campello_widgets;

namespace
{
    // A grid whose cells say "<label> <i>"; the test changes the label and
    // the count through the state, as an app's setState would.
    class Cells;
    class CellsState;
    CellsState* g_cells = nullptr;

    class Cells : public StatefulWidget
    {
    public:
        std::unique_ptr<StateBase> createState() const override;
    };

    class CellsState : public State<Cells>
    {
    public:
        std::string label = "a";
        int         count = 6;

        void initState() override { g_cells = this; }
        void dispose() override { g_cells = nullptr; }
        void change(std::string l, int c)
        {
            setState([&] {
                label = std::move(l);
                count = c;
            });
        }

        WidgetRef build(BuildContext&) override
        {
            auto g = std::make_shared<GridView>();
            g->cross_axis_count = 3;
            g->item_count = count;
            g->item_extent = 50.0f;
            const std::string l = label;
            g->builder = [l](BuildContext&, int i) -> WidgetRef {
                return std::make_shared<Text>(l + " " + std::to_string(i));
            };
            return g;
        }
    };

    std::unique_ptr<StateBase> Cells::createState() const { return std::make_unique<CellsState>(); }
}

// A rebuild shows each visible cell's new content, not the widget it was
// first built with; cells past a smaller count go.
TEST(GridViewItems, RebuildRefreshesMountedCells)
{
    systems::leal::campello_widgets::testing::WidgetTester tester;
    tester.pumpWidget(std::make_shared<Cells>());
    ASSERT_NE(tester.findText("a 0"), nullptr);
    ASSERT_NE(tester.findText("a 5"), nullptr);

    ASSERT_NE(g_cells, nullptr);
    g_cells->change("b", 6);
    tester.pump();
    EXPECT_NE(tester.findText("b 0"), nullptr);
    EXPECT_NE(tester.findText("b 5"), nullptr);
    EXPECT_EQ(tester.findText("a 0"), nullptr);

    g_cells->change("c", 2);
    tester.pump();
    EXPECT_NE(tester.findText("c 1"), nullptr);
    EXPECT_EQ(tester.findText("c 2"), nullptr);
    EXPECT_EQ(tester.findText("b 5"), nullptr);

    g_cells->change("d", 0);
    tester.pump();
    EXPECT_EQ(tester.findText("c 0"), nullptr);
}
