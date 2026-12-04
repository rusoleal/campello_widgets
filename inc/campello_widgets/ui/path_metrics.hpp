#pragma once

#include <campello_widgets/ui/offset.hpp>
#include <campello_widgets/ui/path.hpp>

#include <memory>
#include <optional>
#include <vector>

namespace systems::leal::campello_widgets
{
    /**
     * @brief A point on a path and the direction there (Flutter's `Tangent`).
     */
    struct Tangent
    {
        Offset position;
        /** @brief Unit vector along the path. */
        Offset vector;

        /**
         * @brief The direction in radians, as Flutter: 0 points right and
         * angles grow counter-clockwise on screen (y down), so
         * `angle = -atan2(vector.y, vector.x)`. To rotate something along
         * the path with `Canvas::rotate()` (clockwise), use `-angle`.
         */
        float angle() const;
    };

    /**
     * @brief Measures one contour of a Path: its length, the point and
     * direction at any distance along it, and the piece between two
     * distances (Flutter's `PathMetric`).
     *
     * Curves stay curves: lines, quadratic and cubic Béziers and arcs are
     * measured with a fine table and evaluated exactly, and extractPath()
     * returns pieces of the same curves (exact sub-curves of the same degree; arcs as
     * shorter arcs), not polylines.
     *
     * @code
     * // A line that draws itself on: the first `progress` of each contour.
     * for (const auto& metric : computeMetrics(path))
     *     canvas.drawPath(metric.extractPath(0, metric.length() * progress), stroke);
     * @endcode
     */
    class PathMetric
    {
    public:
        /** @brief The contour's length in logical pixels. */
        float length() const noexcept;
        /** @brief Whether the contour was closed (`Path::close()`, or force_closed). */
        bool isClosed() const noexcept;
        /** @brief Which contour of the path this is, from 0 (empty ones skipped). */
        int contourIndex() const noexcept;

        /**
         * @brief The contour between two distances along it (clamped to
         * [0, length()]). Empty if start >= end. With `start_with_move_to`
         * false it starts with a lineTo, as Flutter's, but a Path turns a
         * first lineTo into a moveTo: it only matters when the commands are
         * copied onto the end of another path.
         */
        Path extractPath(float start, float end, bool start_with_move_to = true) const;

        /** @brief The point and direction at `distance` (clamped); none if the length is 0. */
        std::optional<Tangent> getTangentForOffset(float distance) const;

        struct Data;  // the contour's segments and length table

    private:
        friend std::vector<PathMetric> computeMetrics(const Path& path, bool force_closed);
        std::shared_ptr<const Data> data_;
    };

    /**
     * @brief One PathMetric per contour of `path` with a length (Flutter's
     * `Path.computeMetrics()`). With `force_closed`, every contour is
     * measured as if closed.
     */
    std::vector<PathMetric> computeMetrics(const Path& path, bool force_closed = false);

    /**
     * @brief The pieces of `path` that a dash pattern keeps: `intervals`
     * alternate on and off lengths (at least one pair), starting `phase`
     * into the pattern. Each contour restarts the pattern. Empty intervals
     * or a non-positive total give the path back unchanged.
     */
    Path dashPath(const Path& path, const std::vector<float>& intervals, float phase = 0.0f);
}
