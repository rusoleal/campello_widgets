#pragma once

#include <algorithm>
#include <cmath>

namespace systems::leal::campello_widgets
{
    /// A pen's lean as PointerEvent has it, from the angles tablets report:
    /// how far it leans to the right and towards the hand (down the screen),
    /// in radians, each on its own.
    struct PenLean
    {
        float tilt        = 0.0f;   ///< 0 upright, pi/2 flat
        float orientation = 0.0f;   ///< where it leans, clockwise from x (y down), -pi..pi

        static PenLean fromAxes(double right, double down)
        {
            if (right == 0.0 && down == 0.0) return {};
            constexpr double kFlat = 1.55;   // short of pi/2, where the tangent runs away
            const double x = std::tan(std::clamp(right, -kFlat, kFlat));
            const double y = std::tan(std::clamp(down, -kFlat, kFlat));
            return {static_cast<float>(std::atan(std::hypot(x, y))), static_cast<float>(std::atan2(y, x))};
        }
    };
} // namespace systems::leal::campello_widgets
