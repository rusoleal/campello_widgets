#pragma once

#include <array>
#include <optional>

#include <campello_widgets/ui/offset.hpp>
#include <campello_widgets/ui/rect.hpp>
#include <vector_math/matrix4.hpp>

namespace systems::leal::campello_widgets
{
    /**
     * @brief The perspective transform (a homography) that takes `from`'s
     *        corners onto `to`: top-left, top-right, bottom-right and
     *        bottom-left, in that order. Straight lines stay straight; a
     *        rectangle's centre lands where the quad's diagonals cross.
     *
     * As a Matrix4 for Canvas::transform() and the renderer: x and y map
     * through rows 0, 1 and 3 (the perspective divide by w), z is left
     * alone. Nothing if `from` is empty or `to` isn't a convex quad with
     * its corners going round one way (a corner pin turned inside out,
     * or three corners on a line).
     */
    std::optional<vector_math::Matrix4<float>> quadWarp(const Rect& from, const std::array<Offset, 4>& to);

    /**
     * @brief Where `point` (in `from`'s space) lands under quadWarp(from, to);
     *        nothing where quadWarp() gives nothing.
     */
    std::optional<Offset> warpPoint(const Rect& from, const std::array<Offset, 4>& to, Offset point);

    /**
     * @brief The point in `from` that lands on `point` under quadWarp(from,
     *        to) (for hit testing a warped picture); nothing where quadWarp()
     *        gives nothing.
     */
    std::optional<Offset> unwarpPoint(const Rect& from, const std::array<Offset, 4>& to, Offset point);

} // namespace systems::leal::campello_widgets
