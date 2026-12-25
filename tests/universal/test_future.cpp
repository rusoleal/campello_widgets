#include <gtest/gtest.h>

#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/testing/widget_tester.hpp>
#include <campello_widgets/ui/future.hpp>
#include <campello_widgets/ui/microtask.hpp>

#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace cw = systems::leal::campello_widgets;
using cw::Completer;
using cw::Future;
using cw::Microtasks;

// Emscripten's default build can't catch exceptions: a throw aborts. The
// error paths need one, so their tests only run where exceptions are caught.
#if defined(__EMSCRIPTEN__) && !defined(__USING_EMSCRIPTEN_EXCEPTIONS__) && \
    !defined(__USING_WASM_EXCEPTIONS__) && !defined(__WASM_EXCEPTIONS__)
#define NEEDS_EXCEPTIONS() GTEST_SKIP() << "this build can't catch exceptions"
#else
#define NEEDS_EXCEPTIONS() (void)0
#endif

namespace
{
    std::exception_ptr failure(const char* what)
    {
        return std::make_exception_ptr(std::runtime_error(what));
    }

    std::string messageOf(const std::exception_ptr& e)
    {
        try { std::rethrow_exception(e); }
        catch (const std::exception& ex) { return ex.what(); }
        catch (...) { return "?"; }
    }

    /// Each test starts and ends with no microtask left.
    class FutureTest : public ::testing::Test
    {
    protected:
        void SetUp() override    { Microtasks::drain(); }
        void TearDown() override { Microtasks::drain(); }
    };
} // namespace

TEST_F(FutureTest, ThenRunsAsAMicrotaskNotInsideComplete)
{
    Completer<int> c;
    int seen = 0;
    c.future().then([&](int v) { seen = v; });

    c.complete(7);
    EXPECT_EQ(seen, 0) << "Dart never runs a callback inside complete()";
    EXPECT_TRUE(Microtasks::hasPending());

    Microtasks::drain();
    EXPECT_EQ(seen, 7);
}

TEST_F(FutureTest, ThenOnACompletedFutureStillWaitsForTheMicrotask)
{
    auto f = Future<int>::value(3);
    Microtasks::drain();

    int seen = 0;
    f.then([&](int v) { seen = v; });
    EXPECT_EQ(seen, 0);
    Microtasks::drain();
    EXPECT_EQ(seen, 3);
}

TEST_F(FutureTest, EveryHandleSeesTheOutcomeInTheOrderTheyListened)
{
    Completer<int> c;
    auto a = c.future();
    auto b = a;  // a copy shares the outcome
    std::vector<std::string> order;
    a.then([&](int) { order.push_back("a"); });
    b.then([&](int) { order.push_back("b"); });
    a.then([&](int) { order.push_back("a2"); });

    c.complete(1);
    Microtasks::drain();
    EXPECT_EQ(order, (std::vector<std::string>{"a", "b", "a2"}));
}

TEST_F(FutureTest, ThenChainsValuesAndWaitsForAReturnedFuture)
{
    Completer<int>         first;
    Completer<std::string> inner;
    std::string            result;

    first.future()
        .then([](int v) { return v * 2; })
        .then([&](int v) {
            EXPECT_EQ(v, 10);
            return inner.future();  // flattened, as Dart does
        })
        .then([&](const std::string& s) { result = s; });

    first.complete(5);
    Microtasks::drain();
    EXPECT_EQ(result, "") << "waits for the future the callback returned";

    inner.complete("done");
    Microtasks::drain();
    EXPECT_EQ(result, "done");
}

TEST_F(FutureTest, AnErrorSkipsThenAndReachesCatchError)
{
    NEEDS_EXCEPTIONS();
    Completer<int> c;
    bool        then_ran = false;
    std::string caught;

    c.future()
        .then([&](int v) { then_ran = true; return v; })
        .catchError([&](std::exception_ptr e) { caught = messageOf(e); return -1; })
        .then([&](int v) { EXPECT_EQ(v, -1); });

    c.completeError(failure("broken"));
    Microtasks::drain();
    EXPECT_FALSE(then_ran);
    EXPECT_EQ(caught, "broken");
}

TEST_F(FutureTest, AnExceptionACallbackThrowsBecomesTheNextFuturesError)
{
    NEEDS_EXCEPTIONS();
    std::string caught;
    Future<int>::value(1)
        .then([](int) -> int { throw std::runtime_error("thrown in then"); })
        .catchError([&](std::exception_ptr e) { caught = messageOf(e); return 0; });

    Microtasks::drain();
    EXPECT_EQ(caught, "thrown in then");
}

TEST_F(FutureTest, CatchErrorPassesAValueThroughAndCanRethrow)
{
    NEEDS_EXCEPTIONS();
    int value = 0;
    Future<int>::value(4)
        .catchError([](std::exception_ptr) { return -1; })
        .then([&](int v) { value = v; });

    std::string caught;
    Future<int>::error(failure("first"))
        .catchError([](std::exception_ptr e) -> int { std::rethrow_exception(e); })
        .catchError([&](std::exception_ptr e) { caught = messageOf(e); return 0; });

    Microtasks::drain();
    EXPECT_EQ(value, 4);
    EXPECT_EQ(caught, "first");
}

TEST_F(FutureTest, ThenWithOnErrorTakesEitherOutcome)
{
    NEEDS_EXCEPTIONS();
    std::string seen;
    auto describe = [&](Future<int> f) {
        f.then([](int v) { return "value " + std::to_string(v); },
               [](std::exception_ptr e) { return "error " + messageOf(e); })
            .then([&](const std::string& s) { seen += s + ";"; });
    };
    describe(Future<int>::value(2));
    describe(Future<int>::error(failure("bad")));

    Microtasks::drain();
    EXPECT_EQ(seen, "value 2;error bad;");
}

TEST_F(FutureTest, WhenCompleteRunsOnEitherOutcomeAndKeepsIt)
{
    NEEDS_EXCEPTIONS();
    int  runs  = 0;
    int  value = 0;
    bool error = false;

    Future<int>::value(9)
        .whenComplete([&] { ++runs; })
        .then([&](int v) { value = v; });
    Future<int>::error(failure("kept"))
        .whenComplete([&] { ++runs; })
        .catchError([&](std::exception_ptr e) { error = messageOf(e) == "kept"; return 0; });

    Microtasks::drain();
    EXPECT_EQ(runs, 2);
    EXPECT_EQ(value, 9);
    EXPECT_TRUE(error);
}

TEST_F(FutureTest, WhenCompleteWaitsForTheFutureItsActionReturns)
{
    Completer<void> cleanup;
    int             value = 0;

    Future<int>::value(5)
        .whenComplete([&] { return cleanup.future(); })
        .then([&](int v) { value = v; });

    Microtasks::drain();
    EXPECT_EQ(value, 0);
    cleanup.complete();
    Microtasks::drain();
    EXPECT_EQ(value, 5);
}

TEST_F(FutureTest, FutureVoidCompletesWithNothing)
{
    Completer<void> c;
    bool done = false;
    c.future().then([&] { done = true; });
    c.complete();
    Microtasks::drain();
    EXPECT_TRUE(done);

    bool also = false;
    Future<void>::value().then([&] { also = true; });
    Microtasks::drain();
    EXPECT_TRUE(also);
}

TEST_F(FutureTest, CompletingTwiceThrowsAsDartsStateError)
{
    NEEDS_EXCEPTIONS();
    Completer<int> c;
    EXPECT_FALSE(c.isCompleted());
    c.complete(1);
    EXPECT_TRUE(c.isCompleted());
    EXPECT_THROW(c.complete(2), std::logic_error);
    EXPECT_THROW(c.completeError(failure("late")), std::logic_error);

    // Completing with a future counts at once, though the outcome comes later.
    Completer<int> pending;
    Completer<int> chained;
    chained.complete(pending.future());
    EXPECT_TRUE(chained.isCompleted());
    EXPECT_THROW(chained.complete(3), std::logic_error);

    int seen = 0;
    chained.future().then([&](int v) { seen = v; });
    pending.complete(8);
    Microtasks::drain();
    EXPECT_EQ(seen, 8);
}

TEST_F(FutureTest, MicrotasksAMicrotaskSchedulesRunInTheSameDrain)
{
    std::vector<int> order;
    cw::scheduleMicrotask([&] {
        order.push_back(1);
        cw::scheduleMicrotask([&] { order.push_back(3); });
    });
    cw::scheduleMicrotask([&] { order.push_back(2); });

    Microtasks::drain();
    EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
    EXPECT_FALSE(Microtasks::hasPending());
}

TEST_F(FutureTest, AMicrotaskThatThrowsDoesNotStopTheOthers)
{
    NEEDS_EXCEPTIONS();
    bool ran = false;
    ::testing::internal::CaptureStderr();
    cw::scheduleMicrotask([] { throw std::runtime_error("boom"); });
    cw::scheduleMicrotask([&] { ran = true; });
    Microtasks::drain();
    const std::string err = ::testing::internal::GetCapturedStderr();
    EXPECT_TRUE(ran);
    EXPECT_NE(err.find("boom"), std::string::npos);
}

TEST_F(FutureTest, FutureMicrotaskCompletesWithWhatItsComputationReturns)
{
    int value = 0;
    auto f = Future<int>::microtask([] { return 6; });
    f.then([&](int v) { value = v; });
    EXPECT_EQ(value, 0);
    Microtasks::drain();
    EXPECT_EQ(value, 6);
}

TEST_F(FutureTest, AnErrorNothingListenedForIsReported)
{
    NEEDS_EXCEPTIONS();
    ::testing::internal::CaptureStderr();
    {
        Completer<int> c;
        c.completeError(failure("nobody listened"));
    }
    Microtasks::drain();
    const std::string err = ::testing::internal::GetCapturedStderr();
    EXPECT_NE(err.find("nobody listened"), std::string::npos);

    // One that a callback took is not.
    ::testing::internal::CaptureStderr();
    Future<int>::error(failure("handled")).catchError([](std::exception_ptr) { return 0; });
    Microtasks::drain();
    EXPECT_EQ(::testing::internal::GetCapturedStderr().find("handled"), std::string::npos);
}

TEST_F(FutureTest, AFutureThatNeverCompletesIsFreedWithItsLastHandle)
{
    auto sentinel = std::make_shared<int>(0);
    std::weak_ptr<int> watch = sentinel;
    {
        Completer<int> c;
        c.future().then([s = std::move(sentinel)](int) {});
    }
    EXPECT_TRUE(watch.expired()) << "a listener must not keep its own future alive";
}

TEST_F(FutureTest, ToSharedFutureIsReadyOnceTheOutcomeIsDelivered)
{
    Completer<int> c;
    auto shared = c.future().toSharedFuture();
    c.complete(11);
    EXPECT_NE(shared.wait_for(std::chrono::seconds(0)), std::future_status::ready);
    Microtasks::drain();
    ASSERT_EQ(shared.wait_for(std::chrono::seconds(0)), std::future_status::ready);
    EXPECT_EQ(shared.get(), 11);
}

TEST_F(FutureTest, ATapThatCompletesAFutureRunsItsCallbacksBeforeTheTapReturns)
{
    cw::testing::WidgetTester tester({200.0f, 200.0f});
    Completer<int> c;
    int seen = 0;
    c.future().then([&](int v) { seen = v; });

    auto detector    = std::make_shared<cw::GestureDetector>();
    detector->on_tap = [&] { c.complete(42); };
    detector->child  = std::make_shared<cw::SizedBox>(200.0f, 200.0f);
    tester.pumpWidget(detector);

    tester.tap({100.0f, 100.0f});
    EXPECT_EQ(seen, 42) << "microtasks drain once the pointer event is handled";
}
