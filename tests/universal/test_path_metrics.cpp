#include <gtest/gtest.h>
#include <campello_widgets/ui/canvas.hpp>
#include <campello_widgets/ui/path_metrics.hpp>

#include <cmath>
#include <numbers>

namespace cw = systems::leal::campello_widgets;

namespace
{
    constexpr float kPi = std::numbers::pi_v<float>;

    cw::Offset endOf(const cw::Path& p) { return p.currentPoint(); }

    float totalLength(const cw::Path& p)
    {
        float total = 0.0f;
        for (const auto& m : cw::computeMetrics(p)) total += m.length();
        return total;
    }
}

TEST(PathMetrics, LineLengthAndTangent)
{
    cw::Path p;
    p.moveTo(10, 10);
    p.lineTo(40, 50);  // 3-4-5: length 50
    const auto metrics = cw::computeMetrics(p);
    ASSERT_EQ(metrics.size(), 1u);
    EXPECT_FLOAT_EQ(metrics[0].length(), 50.0f);
    EXPECT_FALSE(metrics[0].isClosed());

    const auto t = metrics[0].getTangentForOffset(25.0f);
    ASSERT_TRUE(t.has_value());
    EXPECT_NEAR(t->position.x, 25.0f, 1e-4f);
    EXPECT_NEAR(t->position.y, 30.0f, 1e-4f);
    EXPECT_NEAR(t->vector.x, 0.6f, 1e-5f);
    EXPECT_NEAR(t->vector.y, 0.8f, 1e-5f);
    // Flutter: counter-clockwise on screen; going down-right is negative.
    EXPECT_NEAR(t->angle(), -std::atan2(0.8f, 0.6f), 1e-5f);

    // Clamped.
    EXPECT_NEAR(metrics[0].getTangentForOffset(-5.0f)->position.x, 10.0f, 1e-5f);
    EXPECT_NEAR(metrics[0].getTangentForOffset(500.0f)->position.y, 50.0f, 1e-5f);
}

TEST(PathMetrics, RectangleIsOneClosedContour)
{
    cw::Path p;
    p.addRect(cw::Rect::fromLTWH(0, 0, 100, 50));
    const auto metrics = cw::computeMetrics(p);
    ASSERT_EQ(metrics.size(), 1u);
    EXPECT_NEAR(metrics[0].length(), 300.0f, 1e-3f);
    EXPECT_TRUE(metrics[0].isClosed());
    // Halfway round: the opposite corner.
    const auto t = metrics[0].getTangentForOffset(150.0f);
    EXPECT_NEAR(t->position.x, 100.0f, 1e-3f);
    EXPECT_NEAR(t->position.y, 50.0f, 1e-3f);
}

TEST(PathMetrics, CircleLengthIsTwoPiR)
{
    cw::Path oval;
    oval.addOval(cw::Rect::fromLTWH(0, 0, 200, 200));  // four cubics
    EXPECT_NEAR(cw::computeMetrics(oval).at(0).length(), 2.0f * kPi * 100.0f, 0.1f);  // cubic circle: ~0.03%

    cw::Path arc;
    arc.addArc(cw::Rect::fromLTWH(0, 0, 200, 200), 0.0f, 2.0f * kPi);
    EXPECT_NEAR(cw::computeMetrics(arc).at(0).length(), 2.0f * kPi * 100.0f, 0.01f);

    cw::Path quarter;
    quarter.addArc(cw::Rect::fromLTWH(0, 0, 200, 200), 0.0f, kPi / 2.0f);
    const auto m = cw::computeMetrics(quarter).at(0);
    EXPECT_NEAR(m.length(), kPi * 50.0f, 0.01f);
    const auto mid = m.getTangentForOffset(m.length() / 2.0f);
    EXPECT_NEAR(mid->position.x, 100.0f + 100.0f * std::cos(kPi / 4.0f), 0.01f);
    EXPECT_NEAR(mid->position.y, 100.0f + 100.0f * std::sin(kPi / 4.0f), 0.01f);
    // Clockwise on screen (y down) from the right: heading down-left.
    EXPECT_LT(mid->vector.x, 0.0f);
    EXPECT_GT(mid->vector.y, 0.0f);
}

TEST(PathMetrics, CubicLengthMatchesAFineReference)
{
    cw::Path p;
    p.moveTo(0, 0);
    p.cubicTo(50, 200, 150, -200, 200, 0);
    // Reference: the polyline through 100000 points.
    double reference = 0.0;
    cw::Offset prev{0, 0};
    for (int i = 1; i <= 100000; ++i)
    {
        const double t = i / 100000.0, u = 1.0 - t;
        const cw::Offset q{static_cast<float>(3 * u * u * t * 50 + 3 * u * t * t * 150 + t * t * t * 200),
                           static_cast<float>(3 * u * u * t * 200 + 3 * u * t * t * -200)};
        reference += std::hypot(q.x - prev.x, q.y - prev.y);
        prev = q;
    }
    EXPECT_NEAR(cw::computeMetrics(p).at(0).length(), reference, 0.05);
}

TEST(PathMetrics, ExtractedPiecesAddUpAndKeepCurves)
{
    cw::Path p;
    p.moveTo(0, 0);
    p.lineTo(100, 0);
    p.quadTo(150, 0, 150, 50);
    p.cubicTo(150, 100, 100, 150, 50, 150);
    p.arcTo(cw::Rect::fromLTWH(0, 100, 100, 100), kPi / 2.0f, kPi / 2.0f, false);
    const auto m = cw::computeMetrics(p).at(0);

    float pieces = 0.0f;
    for (float d = 0.0f; d < m.length(); d += 37.0f)
        pieces += totalLength(m.extractPath(d, std::min(d + 37.0f, m.length())));
    EXPECT_NEAR(pieces, m.length(), 0.05f);

    // A piece inside the cubic is one cubic, starting and ending on the curve.
    const float cubicStart = 100.0f + cw::computeMetrics([] {
        cw::Path q; q.moveTo(100, 0); q.quadTo(150, 0, 150, 50); return q; }()).at(0).length();
    const cw::Path piece = m.extractPath(cubicStart + 10.0f, cubicStart + 40.0f);
    ASSERT_EQ(piece.commands().size(), 2u);
    EXPECT_EQ(piece.commands()[0].type, cw::Path::PathCommandType::moveTo);
    EXPECT_EQ(piece.commands()[1].type, cw::Path::PathCommandType::cubicTo);
    const auto a = m.getTangentForOffset(cubicStart + 10.0f)->position;
    const auto b = m.getTangentForOffset(cubicStart + 40.0f)->position;
    EXPECT_NEAR(piece.commands()[0].p1.x, a.x, 1e-3f);
    EXPECT_NEAR(endOf(piece).x, b.x, 1e-3f);
    EXPECT_NEAR(endOf(piece).y, b.y, 1e-3f);
    EXPECT_NEAR(totalLength(piece), 30.0f, 0.02f);

    // Inside the arc: an arc.
    const cw::Path tail = m.extractPath(m.length() - 20.0f, m.length());
    EXPECT_EQ(tail.commands().back().type, cw::Path::PathCommandType::arcTo);
    EXPECT_NEAR(totalLength(tail), 20.0f, 0.01f);

    // Nothing for an empty range.
    EXPECT_TRUE(m.extractPath(10, 10).commands().empty());
    EXPECT_TRUE(m.extractPath(20, 10).commands().empty());
}

TEST(PathMetrics, ContoursAndForceClosed)
{
    cw::Path p;
    p.moveTo(0, 0);
    p.lineTo(10, 0);
    p.moveTo(50, 50);  // a lone moveTo: no contour
    p.moveTo(0, 100);
    p.lineTo(30, 100);
    p.lineTo(30, 140);
    auto metrics = cw::computeMetrics(p);
    ASSERT_EQ(metrics.size(), 2u);
    EXPECT_EQ(metrics[0].contourIndex(), 0);
    EXPECT_EQ(metrics[1].contourIndex(), 1);
    EXPECT_FLOAT_EQ(metrics[1].length(), 70.0f);

    metrics = cw::computeMetrics(p, true);
    EXPECT_TRUE(metrics[1].isClosed());
    EXPECT_FLOAT_EQ(metrics[1].length(), 120.0f);  // + the 50 back to the start
    EXPECT_FLOAT_EQ(metrics[0].length(), 20.0f);

    // After close(), drawing on starts a new contour at the old start.
    cw::Path q;
    q.moveTo(0, 0);
    q.lineTo(10, 0);
    q.close();
    q.lineTo(0, 10);
    metrics = cw::computeMetrics(q);
    ASSERT_EQ(metrics.size(), 2u);
    EXPECT_FLOAT_EQ(metrics[0].length(), 20.0f);
    EXPECT_FLOAT_EQ(metrics[1].length(), 10.0f);

    EXPECT_TRUE(cw::computeMetrics(cw::Path{}).empty());
    EXPECT_FALSE(cw::PathMetric{}.getTangentForOffset(0).has_value());
}

TEST(PathMetrics, DashPath)
{
    cw::Path p;
    p.moveTo(0, 0);
    p.lineTo(100, 0);
    const cw::Path dashed = cw::dashPath(p, {10, 5});
    const auto dashes = cw::computeMetrics(dashed);
    ASSERT_EQ(dashes.size(), 7u);  // at 0, 15, 30, 45, 60, 75, 90
    EXPECT_FLOAT_EQ(dashes[0].length(), 10.0f);
    EXPECT_FLOAT_EQ(dashes[6].length(), 10.0f);
    EXPECT_FLOAT_EQ(dashes[6].getTangentForOffset(0)->position.x, 90.0f);

    // Phase moves the pattern along: 4 into it, the first dash is 6 long.
    const auto shifted = cw::computeMetrics(cw::dashPath(p, {10, 5}, 4.0f));
    EXPECT_FLOAT_EQ(shifted[0].length(), 6.0f);
    EXPECT_FLOAT_EQ(shifted[1].getTangentForOffset(0)->position.x, 11.0f);

    // Nothing to dash with: unchanged.
    EXPECT_EQ(cw::dashPath(p, {}).commands().size(), p.commands().size());
    EXPECT_EQ(cw::dashPath(p, {0, 0}).commands().size(), p.commands().size());
}

TEST(PathTransform, TranslatesAndRotatesClockwise)
{
    cw::Path p;
    p.moveTo(10, 0);
    p.lineTo(20, 0);
    p.transform(cw::Matrix4::translate({100.0f, 50.0f, 0.0f}));
    EXPECT_FLOAT_EQ(p.commands()[0].p1.x, 110.0f);
    EXPECT_FLOAT_EQ(p.commands()[0].p1.y, 50.0f);
    EXPECT_FLOAT_EQ(p.currentPoint().x, 120.0f);

    // A canvas rotation of +90 degrees takes screen-right to screen-down.
    cw::Canvas canvas(100, 100);
    canvas.rotate(kPi / 2.0f);
    cw::Path q;
    q.moveTo(10, 0);
    q.transform(canvas.getTransform());
    EXPECT_NEAR(q.commands()[0].p1.x, 0.0f, 1e-5f);
    EXPECT_NEAR(q.commands()[0].p1.y, 10.0f, 1e-5f);
}

TEST(PathMetrics, RoundedRectHasRoundCorners)
{
    cw::Path p;
    p.addRRect(cw::RRect::fromRectAndRadius(cw::Rect::fromLTWH(0, 0, 100, 60), 10.0f));
    ASSERT_TRUE(p.simpleRRectShape().has_value());
    EXPECT_FLOAT_EQ(p.simpleRRectShape()->radius_x, 10.0f);
    const auto metrics = cw::computeMetrics(p);
    ASSERT_EQ(metrics.size(), 1u);
    EXPECT_TRUE(metrics[0].isClosed());
    // Straight sides of 80 and 40, and a full circle of radius 10.
    EXPECT_NEAR(metrics[0].length(), 2 * 80.0f + 2 * 40.0f + 2.0f * kPi * 10.0f, 0.01f);
    // It starts at the top edge, after the top-left corner, going right.
    const auto start = metrics[0].getTangentForOffset(0);
    EXPECT_NEAR(start->position.x, 10.0f, 1e-4f);
    EXPECT_NEAR(start->position.y, 0.0f, 1e-4f);
    EXPECT_NEAR(start->vector.x, 1.0f, 1e-4f);
    // Halfway round the top-right corner: on the circle, 45 degrees.
    const auto corner = metrics[0].getTangentForOffset(80.0f + kPi * 10.0f / 4.0f);
    EXPECT_NEAR(corner->position.x, 90.0f + 10.0f * std::cos(kPi / 4.0f), 1e-3f);
    EXPECT_NEAR(corner->position.y, 10.0f - 10.0f * std::sin(kPi / 4.0f), 1e-3f);
}

#include "gpu/path_tessellation.hpp"

TEST(PathFlattening, CurvesStayWithinATenthOfAPixel)
{
    // A strong S curve: every flattened chord's midpoint lies within the
    // tolerance (0.1 logical px) of the true curve, measured with metrics.
    cw::Path p;
    p.moveTo(30, 220);
    p.cubicTo(120, 150, 220, 290, 330, 220);
    p.quadTo(400, 100, 470, 220);
    const auto contours = cw::buildPathContours(p);
    ASSERT_EQ(contours.size(), 1u);
    const auto& pts = contours[0];
    ASSERT_GT(pts.size(), 30u);

    // Distance from a point to the curve: dense samples along the metric.
    const auto metric = cw::computeMetrics(p).at(0);
    std::vector<cw::Offset> dense;
    for (float d = 0.0f; d <= metric.length(); d += 0.05f) dense.push_back(metric.getTangentForOffset(d)->position);
    float worst = 0.0f;
    for (std::size_t i = 0; i + 1 < pts.size(); ++i)
    {
        const cw::Offset mid{(pts[i].x + pts[i + 1].x) * 0.5f, (pts[i].y + pts[i + 1].y) * 0.5f};
        float best = 1e9f;
        for (const auto& q : dense) best = std::min(best, std::hypot(q.x - mid.x, q.y - mid.y));
        worst = std::max(worst, best);
    }
    EXPECT_LT(worst, 0.12f);
}

namespace {

float triangleArea(const std::vector<cw::PathTessVertex>& t)
{
    float area = 0.0f;
    for (std::size_t i = 0; i + 2 < t.size(); i += 3)
        area += std::fabs((t[i + 1].x - t[i].x) * (t[i + 2].y - t[i].y) - (t[i + 1].y - t[i].y) * (t[i + 2].x - t[i].x)) * 0.5f;
    return area;
}

float contourArea(const cw::PathContour& c)
{
    float twice = 0.0f;
    for (std::size_t i = 0; i < c.size(); ++i)
        twice += c[i].x * c[(i + 1) % c.size()].y - c[(i + 1) % c.size()].x * c[i].y;
    return std::fabs(twice) * 0.5f;
}

} // namespace

TEST(PathTriangulation, AContourTouchingItselfIsFilledExactly)
{
    // A room outline from Campello BIM that hung the ear clipper: a thin
    // spike into a wall junction, its base vertex visited twice.
    const cw::PathContour room = {{53.993f, 505.315f}, {93.092f, 502.895f}, {93.092f, 484.233f}, {53.993f, 484.233f},
                                  {53.993f, 481.897f}, {53.326f, 482.564f}, {53.993f, 484.233f}};
    std::vector<cw::PathTessVertex> triangles;
    cw::triangulateContour(room, triangles);
    EXPECT_EQ(triangles.size() % 3, 0u);
    EXPECT_NEAR(triangleArea(triangles), contourArea(room), 0.01f);
}

TEST(PathTriangulation, AContourCrossingItselfStillEnds)
{
    // No ear is ever free of other vertices here; the call must return.
    const cw::PathContour bowtie = {{0, 0}, {10, 10}, {10, 0}, {0, 10}};
    const cw::PathContour star = {{50, 0}, {79, 90}, {2, 35}, {98, 35}, {21, 90}, {50, 0}, {79, 90}, {2, 35}};
    for (const auto& contour : {bowtie, star})
    {
        std::vector<cw::PathTessVertex> triangles;
        cw::triangulateContour(contour, triangles);
        EXPECT_EQ(triangles.size() % 3, 0u);
        EXPECT_LE(triangles.size(), 3 * contour.size());
    }
}

TEST(PathTriangulation, RepeatedPointsChangeNothing)
{
    const cw::PathContour square = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    const cw::PathContour doubled = {{0, 0}, {0, 0}, {10, 0}, {10, 10}, {10, 10}, {0, 10}, {0, 0}};
    std::vector<cw::PathTessVertex> a, b;
    cw::triangulateContour(square, a);
    cw::triangulateContour(doubled, b);
    EXPECT_EQ(a.size(), 6u);
    EXPECT_EQ(b.size(), 6u);
    EXPECT_NEAR(triangleArea(b), 100.0f, 1e-3f);
}
