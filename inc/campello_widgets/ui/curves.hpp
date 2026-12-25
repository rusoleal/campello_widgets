#pragma once

#include <cmath>
#include <numbers>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Collection of easing curve functions.
     *
     * Each function maps a normalised time `t` in [0, 1] to an output value,
     * also nominally in [0, 1] (some curves like `elasticOut` may overshoot).
     *
     * Pass these as the `curve` argument to CurvedAnimation:
     * @code
     * CurvedAnimation anim(controller, Curves::easeInOut);
     * @endcode
     */
    struct Curves
    {
        /** @brief Output equals input — no easing. */
        static double linear(double t) noexcept
        {
            return t;
        }

        /** @brief Slow start, fast end. */
        static double easeIn(double t) noexcept
        {
            return t * t;
        }

        /** @brief Fast start, slow end. */
        static double easeOut(double t) noexcept
        {
            return t * (2.0 - t);
        }

        /**
         * @brief Flutter's `Cubic(a, b, c, d)`: the cubic Bézier from (0, 0)
         * to (1, 1) with control points (a, b) and (c, d), as CSS's
         * cubic-bezier().
         */
        static double cubic(double a, double b, double c, double d, double t) noexcept
        {
            if (t <= 0.0) return 0.0;
            if (t >= 1.0) return 1.0;
            auto at = [](double p1, double p2, double m) {
                return 3.0 * p1 * (1.0 - m) * (1.0 - m) * m + 3.0 * p2 * (1.0 - m) * m * m + m * m * m;
            };
            // Find the parameter whose x is t (x rises monotonically), as Flutter does.
            double lo = 0.0, hi = 1.0;
            for (int i = 0; i < 64; ++i)
            {
                const double mid = (lo + hi) / 2.0;
                const double x   = at(a, c, mid);
                if (x < t) lo = mid; else hi = mid;
                if (hi - lo < 1e-9) break;
            }
            return at(b, d, (lo + hi) / 2.0);
        }

        /** @brief Flutter's `Curves.ease`: `Cubic(0.25, 0.1, 0.25, 1.0)`. */
        static double ease(double t) noexcept
        {
            return cubic(0.25, 0.1, 0.25, 1.0, t);
        }

        /** @brief Slow start and end, fast middle. */
        static double easeInOut(double t) noexcept
        {
            return t < 0.5 ? 2.0 * t * t
                           : -1.0 + (4.0 - 2.0 * t) * t;
        }

        /** @brief Cubic ease-in (stronger acceleration). */
        static double easeInCubic(double t) noexcept
        {
            return t * t * t;
        }

        /** @brief Cubic ease-out (stronger deceleration). */
        static double easeOutCubic(double t) noexcept
        {
            const double u = 1.0 - t;
            return 1.0 - u * u * u;
        }

        /** @brief Bounces at the end. */
        static double bounceOut(double t) noexcept
        {
            if (t < 1.0 / 2.75)
                return 7.5625 * t * t;
            if (t < 2.0 / 2.75)
            {
                const double u = t - 1.5 / 2.75;
                return 7.5625 * u * u + 0.75;
            }
            if (t < 2.5 / 2.75)
            {
                const double u = t - 2.25 / 2.75;
                return 7.5625 * u * u + 0.9375;
            }
            const double u = t - 2.625 / 2.75;
            return 7.5625 * u * u + 0.984375;
        }

        /** @brief Elastic overshoot at the end. */
        static double elasticOut(double t) noexcept
        {
            if (t == 0.0 || t == 1.0) return t;
            constexpr double p = 0.3;
            return std::pow(2.0, -10.0 * t) *
                   std::sin((t - p / 4.0) * (2.0 * std::numbers::pi) / p) + 1.0;
        }
    };

} // namespace systems::leal::campello_widgets
