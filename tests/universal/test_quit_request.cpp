// WindowController::setQuitRequestHandler(): the app may cancel a quit the
// user asked for (to save first). The platform layers ask confirmQuit().

#include <gtest/gtest.h>
#include <campello_widgets/widgets/window.hpp>

namespace cw = systems::leal::campello_widgets;

namespace
{
    struct ClearHandler
    {
        ~ClearHandler() { cw::WindowController::setQuitRequestHandler(nullptr); }
    };
} // namespace

TEST(QuitRequest, WithoutAHandlerTheAppQuits)
{
    ClearHandler clear;
    cw::WindowController::setQuitRequestHandler(nullptr);
    EXPECT_TRUE(cw::WindowController::confirmQuit());
}

TEST(QuitRequest, TheHandlerDecides)
{
    ClearHandler clear;
    int asked = 0;
    bool answer = false;
    cw::WindowController::setQuitRequestHandler([&] { ++asked; return answer; });
    EXPECT_FALSE(cw::WindowController::confirmQuit());
    answer = true;
    EXPECT_TRUE(cw::WindowController::confirmQuit());
    EXPECT_EQ(asked, 2);
}

TEST(QuitRequest, ASecondRequestWhileDecidingIsRefused)
{
    // ⌘Q again while the "Save changes?" dialog is up.
    ClearHandler clear;
    int asked = 0;
    bool inner = true;
    cw::WindowController::setQuitRequestHandler([&] {
        ++asked;
        inner = cw::WindowController::confirmQuit();
        return true;
    });
    EXPECT_TRUE(cw::WindowController::confirmQuit());
    EXPECT_FALSE(inner);
    EXPECT_EQ(asked, 1);
    // And once it decided, it is asked again next time.
    EXPECT_TRUE(cw::WindowController::confirmQuit());
    EXPECT_EQ(asked, 2);
}

TEST(QuitRequest, AHandlerThatThrowsDoesNotBlockLaterRequests)
{
#ifdef __EMSCRIPTEN__
    GTEST_SKIP() << "the web build doesn't catch C++ exceptions";
#endif
    ClearHandler clear;
    cw::WindowController::setQuitRequestHandler([]() -> bool { throw 1; });
    EXPECT_THROW(cw::WindowController::confirmQuit(), int);
    cw::WindowController::setQuitRequestHandler([] { return true; });
    EXPECT_TRUE(cw::WindowController::confirmQuit());
}

TEST(QuitRequest, TheHandlerMayReplaceItself)
{
    ClearHandler clear;
    cw::WindowController::setQuitRequestHandler([] {
        cw::WindowController::setQuitRequestHandler([] { return false; });
        return true;
    });
    EXPECT_TRUE(cw::WindowController::confirmQuit());
    EXPECT_FALSE(cw::WindowController::confirmQuit());
}
