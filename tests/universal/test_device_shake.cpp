#include <gtest/gtest.h>
#include <campello_widgets/ui/device_shake.hpp>

#include <vector>

using namespace systems::leal::campello_widgets;

TEST(DeviceShake, DispatchReachesTheHandler)
{
    std::vector<ShakeEvent> got;
    DeviceShake::setHandler([&](const ShakeEvent& e) { got.push_back(e); });
    DeviceShake::dispatch(ShakeEvent{});
    DeviceShake::dispatch(ShakeEvent{false, 7});
    ASSERT_EQ(got.size(), 2u);
    EXPECT_TRUE(got[0].undo_enabled);
    EXPECT_FALSE(got[1].undo_enabled);
    EXPECT_EQ(got[1].timestamp_ns, 7u);
    DeviceShake::setHandler(nullptr);
}

TEST(DeviceShake, NoHandlerIsFine)
{
    DeviceShake::setHandler(nullptr);
    EXPECT_FALSE(DeviceShake::handler());
    DeviceShake::dispatch(ShakeEvent{});
}

TEST(DeviceShake, TheHandlerMayReplaceItself)
{
    int first = 0, second = 0;
    DeviceShake::setHandler([&](const ShakeEvent&) {
        ++first;
        DeviceShake::setHandler([&](const ShakeEvent&) { ++second; });
    });
    DeviceShake::dispatch(ShakeEvent{});
    DeviceShake::dispatch(ShakeEvent{});
    EXPECT_EQ(first, 1);
    EXPECT_EQ(second, 1);
    DeviceShake::setHandler(nullptr);
}
