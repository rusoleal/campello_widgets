// Displays (the list, subscriptions, test override), display ids, and the
// full-screen / display API of PlatformWindow through WindowController,
// against a fake window. Real windows: tests/platform/test_displays.mm.

#include <gtest/gtest.h>
#include <campello_widgets/ui/displays.hpp>
#include <campello_widgets/ui/view.hpp>
#include <campello_widgets/widgets/window.hpp>

namespace cw = systems::leal::campello_widgets;

namespace
{
    cw::DisplayInfo display(std::string id, bool primary = false)
    {
        cw::DisplayInfo d;
        d.id      = std::move(id);
        d.name    = "Test " + d.id;
        d.bounds  = {0.0f, 0.0f, 1920.0f, 1080.0f};
        d.primary = primary;
        return d;
    }

    struct TestDisplays
    {
        explicit TestDisplays(std::vector<cw::DisplayInfo> list) { cw::Displays::setForTesting(std::move(list)); }
        ~TestDisplays() { cw::Displays::setForTesting(std::nullopt); }
    };
}

TEST(Displays, TestingOverrideIsWhatAllAndFindSee)
{
    TestDisplays displays({display("mac:a-b-1", true), display("mac:a-b-2")});
    ASSERT_EQ(cw::Displays::all().size(), 2u);
    EXPECT_TRUE(cw::Displays::all()[0].primary);
    ASSERT_TRUE(cw::Displays::find("mac:a-b-2").has_value());
    EXPECT_EQ(cw::Displays::find("mac:a-b-2")->name, "Test mac:a-b-2");
    EXPECT_FALSE(cw::Displays::find("mac:a-b-3").has_value());
    EXPECT_FALSE(cw::Displays::find("").has_value());
}

TEST(Displays, SubscribersHearChangesUntilTheyUnsubscribe)
{
    int calls = 0;
    const auto id = cw::Displays::subscribe([&] { ++calls; });
    {
        TestDisplays displays({display("x:1", true)});
        EXPECT_EQ(calls, 1);
        cw::Displays::setForTesting(std::vector<cw::DisplayInfo>{display("x:1", true), display("x:2")});
        EXPECT_EQ(calls, 2);
    }
    EXPECT_EQ(calls, 3);  // back to the platform's: also a change
    cw::Displays::unsubscribe(id);
    cw::Displays::notifyChanged();
    EXPECT_EQ(calls, 3);
}

TEST(Displays, ASubscriberMayUnsubscribeAnotherWhileNotified)
{
    int second_calls = 0;
    uint64_t second = 0;
    const auto first = cw::Displays::subscribe([&] { cw::Displays::unsubscribe(second); });
    second = cw::Displays::subscribe([&] { ++second_calls; });
    cw::Displays::notifyChanged();
    EXPECT_EQ(second_calls, 0);
    cw::Displays::unsubscribe(first);
}

TEST(Displays, HardwareIdsUseTheSerialElseTheUnit)
{
    EXPECT_EQ(cw::detail::hardwareDisplayId("mac", 0x10ac, 0xa0c4, 0x4c4b3032, 2), "mac:10ac-a0c4-4c4b3032");
    EXPECT_EQ(cw::detail::hardwareDisplayId("mac", 0x10ac, 0xa0c4, 0, 2), "mac:10ac-a0c4-u2");
    EXPECT_NE(cw::detail::hardwareDisplayId("mac", 1, 2, 0, 0), cw::detail::hardwareDisplayId("mac", 1, 2, 0, 1));
}

TEST(Displays, WindowOptionsDefaultToTheOldBehaviour)
{
    const cw::WindowOptions options;
    EXPECT_TRUE(options.display.empty());
    EXPECT_FALSE(options.full_screen);
    EXPECT_FALSE(options.keep_display_awake);
}

namespace
{
    class FullScreenFakeWindow : public cw::PlatformWindow
    {
    public:
        cw::View& view() override { return view_; }
        void setRootRenderBox(std::shared_ptr<cw::RenderBox>) override {}
        void setTitle(const std::string&) override {}
        void setSize(cw::Size) override {}
        cw::WindowMetrics metrics() const override { return {}; }
        void show() override {}
        void requestClose() override {}

        void setFullScreen(bool full_screen, const std::string& display) override
        {
            full_screen_ = full_screen;
            if (!display.empty()) display_ = display;
        }
        bool        isFullScreen() const override { return full_screen_; }
        std::string displayId() const override { return display_; }

        void moveTo(std::string display)
        {
            display_ = std::move(display);
            auto callback = on_display_changed;
            if (callback) callback();
        }

    private:
        cw::View    view_;
        bool        full_screen_ = false;
        std::string display_     = "x:1";
    };
}

TEST(Displays, WindowControllerForwardsFullScreenAndDisplayChanges)
{
    auto window = std::make_unique<FullScreenFakeWindow>();
    auto* fake  = window.get();
    auto controller = cw::WindowController::adopt(std::move(window));
    ASSERT_NE(controller, nullptr);

    EXPECT_FALSE(controller->isFullScreen());
    EXPECT_EQ(controller->displayId(), "x:1");
    controller->setFullScreen(true, "x:2");
    EXPECT_TRUE(controller->isFullScreen());
    EXPECT_EQ(controller->displayId(), "x:2");

    std::string seen;
    controller->on_display_changed = [&](cw::WindowController& c) { seen = c.displayId(); };
    fake->moveTo("x:3");
    EXPECT_EQ(seen, "x:3");

    controller->setFullScreen(false);
    EXPECT_FALSE(controller->isFullScreen());
}

TEST(Displays, ThePlatformWindowDefaultsIgnoreFullScreen)
{
    class Plain : public cw::PlatformWindow
    {
    public:
        cw::View& view() override { return view_; }
        void setRootRenderBox(std::shared_ptr<cw::RenderBox>) override {}
        void setTitle(const std::string&) override {}
        void setSize(cw::Size) override {}
        cw::WindowMetrics metrics() const override { return {}; }
        void show() override {}
        void requestClose() override {}
        cw::View view_;
    } plain;
    plain.setFullScreen(true, "anything");
    EXPECT_FALSE(plain.isFullScreen());
    EXPECT_TRUE(plain.displayId().empty());
}
