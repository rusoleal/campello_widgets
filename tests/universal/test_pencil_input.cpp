#include <gtest/gtest.h>
#include <campello_widgets/ui/pencil_input.hpp>
#include <campello_widgets/ui/pointer_event.hpp>

#include <vector>

using namespace systems::leal::campello_widgets;

TEST(PencilInput, DispatchReachesTheHandler)
{
    std::vector<PencilEvent> got;
    PencilInput::setHandler([&](const PencilEvent& e) { got.push_back(e); });

    PencilEvent e;
    e.kind   = PencilEventKind::button_down;
    e.button = StylusButtons::primary;
    PencilInput::dispatch(e);
    e.kind = PencilEventKind::button_up;
    PencilInput::dispatch(e);

    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[0].kind, PencilEventKind::button_down);
    EXPECT_EQ(got[0].button, StylusButtons::primary);
    EXPECT_EQ(got[1].kind, PencilEventKind::button_up);
    PencilInput::setHandler(nullptr);
}

TEST(PencilInput, NoHandlerIsFine)
{
    PencilInput::setHandler(nullptr);
    EXPECT_FALSE(PencilInput::handler());
    PencilInput::dispatch(PencilEvent{});
}

TEST(PencilInput, TheHandlerMayReplaceItself)
{
    int first = 0, second = 0;
    PencilInput::setHandler([&](const PencilEvent&) {
        ++first;
        PencilInput::setHandler([&](const PencilEvent&) { ++second; });
    });
    PencilInput::dispatch(PencilEvent{});
    PencilInput::dispatch(PencilEvent{});
    EXPECT_EQ(first, 1);
    EXPECT_EQ(second, 1);
    PencilInput::setHandler(nullptr);
}

TEST(PencilInput, PointerEventsCarryNoButtonsByDefault)
{
    PointerEvent e{};
    EXPECT_EQ(e.stylus_buttons, StylusButtons::none);
}
