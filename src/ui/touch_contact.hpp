#pragma once

#include <algorithm>

namespace systems::leal::campello_widgets
{
    /// A finger's contact as PointerEvent has it (`contact_major`,
    /// `contact_minor`, `contact_tolerance`): widths across, in logical
    /// pixels, from what the touchscreens report. 0 means "not reported".
    struct TouchContact
    {
        float major     = 0.0f;
        float minor     = 0.0f;
        float tolerance = 0.0f;

        /// iOS: one radius (`UITouch.majorRadius`, points) and how far off
        /// it may be (`majorRadiusTolerance`). A circle: both widths are its
        /// diameter.
        static TouchContact fromRadius(double radius, double tolerance)
        {
            if (!(radius > 0.0)) return {};
            const float d = static_cast<float>(2.0 * radius);
            return {d, d, static_cast<float>(2.0 * std::max(tolerance, 0.0))};
        }

        /// Android: the ellipse's axes (`AMotionEvent_getTouchMajor` and
        /// `_getTouchMinor`), in device pixels, over the device pixels in a
        /// logical one. A screen that reports only the major gives a circle.
        static TouchContact fromAxes(double major_px, double minor_px, double device_per_logical)
        {
            if (!(major_px > 0.0) || !(device_per_logical > 0.0)) return {};
            const double minor = minor_px > 0.0 ? std::min(minor_px, major_px) : major_px;
            return {static_cast<float>(major_px / device_per_logical),
                    static_cast<float>(minor / device_per_logical), 0.0f};
        }
    };
} // namespace systems::leal::campello_widgets
