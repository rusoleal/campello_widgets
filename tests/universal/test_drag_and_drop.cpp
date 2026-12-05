// Draggable and DragTarget, driven through WidgetTester: a drop lands on
// the target under the pointer, also inside scrolled content (whose
// translation is a canvas transform, not part of the paint offset).
// No GPU needed.

#include <gtest/gtest.h>
#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/widgets/drag_target.hpp>
#include <campello_widgets/widgets/draggable.hpp>
#include <campello_widgets/widgets/single_child_scroll_view.hpp>

#include <memory>
#include <string>
#include <vector>

namespace drag_and_drop_tests
{
    namespace cw  = systems::leal::campello_widgets;
    namespace cwt = systems::leal::campello_widgets::testing;

    constexpr float ROW = 40.0f;

    cw::WidgetRef rowOf(const std::string& text)
    {
        return cw::SizedBox::create(300.0f, ROW, std::make_shared<cw::Text>(text));
    }

    /// A draggable "drag" (data 7) above a 200 px scroll view of 20 targets,
    /// "target 0".."target 19"; each drop is recorded as {target, data}.
    struct Scene
    {
        std::shared_ptr<cw::ScrollController> scroll = std::make_shared<cw::ScrollController>();
        std::vector<std::pair<int, int>> drops;

        cw::WidgetRef build()
        {
            auto drag = std::make_shared<cw::Draggable<int>>(7, rowOf("drag"));

            std::vector<cw::WidgetRef> targets;
            for (int i = 0; i < 20; ++i)
            {
                auto target = std::make_shared<cw::DragTarget<int>>(
                    [i](cw::BuildContext&, bool) { return rowOf("target " + std::to_string(i)); },
                    [this, i](const int& data) { drops.emplace_back(i, data); });
                targets.push_back(target);
            }
            auto list = std::make_shared<cw::SingleChildScrollView>();
            list->controller = scroll;
            list->child = std::make_shared<cw::Column>(std::move(targets));

            return cw::Align::create(cw::Alignment::topLeft(),
                std::make_shared<cw::Column>(std::vector<cw::WidgetRef>{
                    drag, cw::SizedBox::create(300.0f, 200.0f, list)}));
        }
    };

    void dropOn(cwt::WidgetTester& tester, const std::string& target)
    {
        const cw::Element* from = tester.findText("drag");
        const cw::Element* to = tester.findText(target);
        ASSERT_NE(from, nullptr);
        ASSERT_NE(to, nullptr);
        const cw::Offset a = tester.centerOf(from);
        const cw::Offset b = tester.centerOf(to);
        tester.drag(a, {b.x - a.x, b.y - a.y}, 8);
        tester.pump();
    }

    TEST(DragAndDrop, DropsOnTheTargetUnderThePointer)
    {
        Scene scene;
        cwt::WidgetTester tester({400.0f, 400.0f});
        tester.pumpWidget(scene.build());
        dropOn(tester, "target 2");
        ASSERT_EQ(scene.drops.size(), 1u);
        EXPECT_EQ(scene.drops[0], (std::pair<int, int>{2, 7}));
    }

    TEST(DragAndDrop, DropsOnTheTargetUnderThePointerInScrolledContent)
    {
        Scene scene;
        cwt::WidgetTester tester({400.0f, 400.0f});
        tester.pumpWidget(scene.build());
        scene.scroll->jumpTo(5.0f * ROW);  // "target 5" now at the top of the list
        tester.pump();
        dropOn(tester, "target 6");
        ASSERT_EQ(scene.drops.size(), 1u);
        EXPECT_EQ(scene.drops[0], (std::pair<int, int>{6, 7}));
    }
} // namespace drag_and_drop_tests
