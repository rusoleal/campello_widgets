#pragma once

#include <campello_widgets/ui/microtask.hpp>
#include <campello_widgets/diagnostics/debug_assert.hpp>

#include <cstdio>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace systems::leal::campello_widgets
{

    template<typename T> class Future;
    template<typename T> class Completer;

    namespace detail
    {
        template<typename R> struct FutureTraits                 { static constexpr bool is_future = false; using value_type = R; };
        template<typename U> struct FutureTraits<Future<U>>      { static constexpr bool is_future = true;  using value_type = U; };

        /// What a then() callback returns, for a Future<T>: f(value) or, for void, f().
        template<typename T, typename F> struct CallbackResult       { using type = std::invoke_result_t<F&, const T&>; };
        template<typename F>             struct CallbackResult<void, F> { using type = std::invoke_result_t<F&>; };

        /// The shared state one Completer and its Futures point to. UI thread only.
        template<typename T>
        struct FutureState : std::enable_shared_from_this<FutureState<T>>
        {
            using Listener = std::function<void(FutureState&)>;
            using Stored = std::conditional_t<std::is_void_v<T>, std::monostate, T>;

            std::optional<Stored>              value;
            std::exception_ptr                 error;
            bool                               completed = false;
            /// Set by the first complete call; complete(Future) settles later.
            bool                               claimed   = false;
            /// Whether anything listened for the outcome: an error nothing
            /// listened for is reported when the state goes away, as Dart
            /// reports an uncaught async error.
            bool                               listened  = false;
            /// Each gets the state itself, so none holds it: a future that
            /// never completes is freed with its last handle.
            std::vector<Listener>              listeners;

            ~FutureState()
            {
                if (error && !listened) reportUncaught(error);
            }

            /// Runs `listener` once the future completes: always as a
            /// microtask, never inside this call (even when complete).
            void listen(Listener listener)
            {
                listened = true;
                if (completed) deliver(std::move(listener));
                else           listeners.push_back(std::move(listener));
            }

            void settle()
            {
                completed = true;
                auto pending = std::move(listeners);
                listeners.clear();
                for (auto& l : pending) deliver(std::move(l));
            }

            void deliver(Listener listener)
            {
                scheduleMicrotask([self = this->shared_from_this(), l = std::move(listener)]() { l(*self); });
            }

            static void reportUncaught(const std::exception_ptr& e)
            {
                try { std::rethrow_exception(e); }
                catch (const std::exception& ex)
                {
                    std::fprintf(stderr, "campello_widgets: unhandled error in a Future: %s\n", ex.what());
                }
                catch (...)
                {
                    std::fprintf(stderr, "campello_widgets: unhandled error in a Future\n");
                }
            }
        };
    } // namespace detail

    // ==========================================================================
    // Future<T>
    // ==========================================================================

    /**
     * @brief A value, or an error, that becomes available later: Dart's
     * `Future<T>`, as Flutter's APIs return it (`Navigator.push`,
     * `showMenu`, `showDialog`).
     *
     * Register what happens next with then(), catchError() and
     * whenComplete(); each returns a new Future for chaining, as in Dart:
     *
     * @code
     * showMenu<int>(ctx, position, items).then([](std::optional<int> v) {
     *     if (v) apply(*v);
     * });
     * @endcode
     *
     * Callbacks always run later, as microtasks on the UI thread (see
     * scheduleMicrotask()): never inside the call that completes the future,
     * nor inside then() on a future that has already completed. A Future is
     * a handle: copies share one outcome, and every callback registered on
     * any copy sees it. Nothing ever blocks: there is no get(). For
     * std::future-style code (FutureBuilder takes one), convert with
     * toSharedFuture().
     *
     * Errors are std::exception_ptr. An error that nothing registered a
     * callback for is reported on stderr once the last handle to it goes
     * away, as Dart reports an uncaught async error.
     *
     * On a web build that can't catch exceptions (Emscripten's default:
     * no -fwasm-exceptions or -sDISABLE_EXCEPTION_CATCHING=0), any throw
     * aborts, so futures there only ever complete with values.
     *
     * UI thread only.
     */
    template<typename T>
    class Future
    {
    public:
        using value_type = T;

        /// A handle to no future (valid() is false); assign one before use.
        Future() = default;

        /// Dart's `Future.value`: a future already completed with `v`.
        template<typename V = T> requires (!std::is_void_v<V>)
        static Future value(std::type_identity_t<V> v)
        {
            Completer<T> c;
            c.complete(std::move(v));
            return c.future();
        }

        /// Dart's `Future.value()` for Future<void>.
        static Future value() requires std::is_void_v<T>
        {
            Completer<T> c;
            c.complete();
            return c.future();
        }

        /// Dart's `Future.error`: a future already completed with `error`.
        static Future error(std::exception_ptr error)
        {
            Completer<T> c;
            c.completeError(std::move(error));
            return c.future();
        }

        /// Dart's `Future.microtask`: runs `computation` as a microtask and
        /// completes with what it returns (or throws).
        template<typename F>
        static Future microtask(F computation)
        {
            Completer<T> c;
            scheduleMicrotask([c, f = std::move(computation)]() mutable {
                try
                {
                    if constexpr (std::is_void_v<T>) { f(); c.complete(); }
                    else                             c.complete(f());
                }
                catch (...) { c.completeError(std::current_exception()); }
            });
            return c.future();
        }

        /** @brief Whether this handle refers to a future. */
        bool valid() const noexcept { return state_ != nullptr; }

        /**
         * @brief Dart's `then(onValue)`.
         *
         * `on_value` takes the value (`const T&`, or nothing for void) and
         * returns R, void or a Future<R>, which is waited for, as Dart
         * flattens it. Returns a Future of that result. An error passes
         * through to it untouched; an exception `on_value` throws completes
         * it with that error.
         */
        template<typename F>
        auto then(F on_value) const
        {
            using R = typename detail::CallbackResult<T, F>::type;
            using U = typename detail::FutureTraits<R>::value_type;
            CW_ASSERT_MSG(state_, "Future::then on an empty Future");
            Completer<U> next;
            state_->listen([next, f = std::move(on_value)](detail::FutureState<T>& st) mutable {
                if (st.error) { next.completeError(st.error); return; }
                completeWith<R>(next, [&]() -> decltype(auto) { return invokeOn(f, st); });
            });
            return next.future();
        }

        /**
         * @brief Dart's `then(onValue, onError: ...)`: `on_error` takes the
         * std::exception_ptr and returns what `on_value` returns.
         */
        template<typename F, typename E>
        auto then(F on_value, E on_error) const
        {
            using R = typename detail::CallbackResult<T, F>::type;
            using U = typename detail::FutureTraits<R>::value_type;
            static_assert(std::is_same_v<std::invoke_result_t<E&, std::exception_ptr>, R>,
                          "then(): on_error must return what on_value returns");
            CW_ASSERT_MSG(state_, "Future::then on an empty Future");
            Completer<U> next;
            state_->listen([next, f = std::move(on_value), g = std::move(on_error)](detail::FutureState<T>& st) mutable {
                if (st.error)
                    completeWith<R>(next, [&]() -> decltype(auto) { return g(st.error); });
                else
                    completeWith<R>(next, [&]() -> decltype(auto) { return invokeOn(f, st); });
            });
            return next.future();
        }

        /**
         * @brief Dart's `catchError`: `on_error` takes the
         * std::exception_ptr and returns a replacement T (void for
         * Future<void>) or a Future<T>; rethrow in it to pass the error on.
         * A value passes through untouched.
         */
        template<typename E>
        Future<T> catchError(E on_error) const
        {
            using R = std::invoke_result_t<E&, std::exception_ptr>;
            static_assert(std::is_same_v<typename detail::FutureTraits<R>::value_type, T>,
                          "catchError(): on_error must return T or Future<T>");
            CW_ASSERT_MSG(state_, "Future::catchError on an empty Future");
            Completer<T> next;
            state_->listen([next, g = std::move(on_error)](detail::FutureState<T>& st) mutable {
                if (st.error)
                    completeWith<R>(next, [&]() -> decltype(auto) { return g(st.error); });
                else
                    forward(st, next);
            });
            return next.future();
        }

        /**
         * @brief Dart's `whenComplete`: runs `action` (taking nothing,
         * returning void or a Future, which is waited for) on a value and on
         * an error alike, then completes the returned future with this
         * one's outcome, or with the error `action` throws.
         */
        template<typename A>
        Future<T> whenComplete(A action) const
        {
            using R = std::invoke_result_t<A&>;
            CW_ASSERT_MSG(state_, "Future::whenComplete on an empty Future");
            Completer<T> next;
            state_->listen([next, a = std::move(action)](detail::FutureState<T>& st) mutable {
                try
                {
                    if constexpr (detail::FutureTraits<R>::is_future)
                    {
                        auto waited = a();
                        CW_ASSERT_MSG(waited.valid(), "whenComplete: the action returned an empty Future");
                        waited.state_->listen(
                            [outcome = st.shared_from_this(), next](auto& w) mutable {
                                if (w.error) next.completeError(w.error);
                                else         forward(*outcome, next);
                            });
                        return;
                    }
                    else
                    {
                        a();
                    }
                }
                catch (...) { next.completeError(std::current_exception()); return; }
                forward(st, next);
            });
            return next.future();
        }

        /**
         * @brief A std::shared_future that becomes ready with this future's
         * outcome (once the microtask that delivers it has run). For
         * FutureBuilder and other std::future-style code; never wait on it
         * on the UI thread, which is the thread that completes it.
         */
        std::shared_future<T> toSharedFuture() const
        {
            CW_ASSERT_MSG(state_, "Future::toSharedFuture on an empty Future");
            auto promise = std::make_shared<std::promise<T>>();
            std::shared_future<T> shared = promise->get_future().share();
            state_->listen([promise](detail::FutureState<T>& st) {
                if (st.error)                         promise->set_exception(st.error);
                else if constexpr (std::is_void_v<T>) promise->set_value();
                else                                  promise->set_value(*st.value);
            });
            return shared;
        }

    private:
        template<typename> friend class Future;
        template<typename> friend class Completer;

        explicit Future(std::shared_ptr<detail::FutureState<T>> state) : state_(std::move(state)) {}

        template<typename F>
        static decltype(auto) invokeOn(F& f, detail::FutureState<T>& st)
        {
            if constexpr (std::is_void_v<T>) return f();
            else                             return f(static_cast<const T&>(*st.value));
        }

        /// Completes `next` with what `call` gives: a value, nothing, a
        /// future to wait for, or the exception it throws.
        template<typename R, typename U, typename Call>
        static void completeWith(Completer<U>& next, Call&& call)
        {
            try
            {
                if constexpr (detail::FutureTraits<R>::is_future) next.complete(call());
                else if constexpr (std::is_void_v<R>)             { call(); next.complete(); }
                else                                              next.complete(call());
            }
            catch (...) { next.completeError(std::current_exception()); }
        }

        /// Completes `next` with `st`'s own outcome.
        static void forward(detail::FutureState<T>& st, Completer<T>& next)
        {
            if (st.error)                         next.completeError(st.error);
            else if constexpr (std::is_void_v<T>) next.complete();
            else                                  next.complete(*st.value);
        }

        std::shared_ptr<detail::FutureState<T>> state_;
    };

    // ==========================================================================
    // Completer<T>
    // ==========================================================================

    /**
     * @brief Makes a Future and completes it later: Dart's `Completer<T>`.
     *
     * Hand out future(); call complete() or completeError() once. A second
     * completion throws std::logic_error, as Dart's StateError. A Completer
     * is a handle: copies complete the same future.
     */
    template<typename T>
    class Completer
    {
    public:
        Completer() : state_(std::make_shared<detail::FutureState<T>>()) {}

        /** @brief The future this completer completes. */
        Future<T> future() const { return Future<T>(state_); }

        /** @brief Whether complete() or completeError() has been called. */
        bool isCompleted() const noexcept { return state_->claimed; }

        /** @brief Completes the future with `value`. */
        template<typename V = T> requires (!std::is_void_v<V>)
        void complete(std::type_identity_t<V> value)
        {
            claim();
            state_->value.emplace(std::move(value));
            state_->settle();
        }

        /** @brief Completes the Future<void>. */
        void complete() requires std::is_void_v<T>
        {
            claim();
            state_->value.emplace();
            state_->settle();
        }

        /**
         * @brief Completes the future with `other`'s outcome, once it has
         * one (Dart's `complete(future)`). isCompleted() is true from now.
         */
        void complete(Future<T> other)
        {
            CW_ASSERT_MSG(other.valid(), "Completer::complete with an empty Future");
            claim();
            other.state_->listen([st = state_](detail::FutureState<T>& o) {
                if (o.error) st->error = o.error;
                else         st->value = o.value;
                st->settle();
            });
        }

        /** @brief Completes the future with `error`. */
        void completeError(std::exception_ptr error)
        {
            CW_ASSERT_MSG(error, "Completer::completeError with no error");
            claim();
            state_->error = std::move(error);
            state_->settle();
        }

    private:
        void claim()
        {
            if (state_->claimed) throw std::logic_error("Future already completed");
            state_->claimed = true;
        }

        std::shared_ptr<detail::FutureState<T>> state_;
    };

} // namespace systems::leal::campello_widgets
