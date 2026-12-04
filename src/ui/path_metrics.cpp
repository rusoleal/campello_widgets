#include <campello_widgets/ui/path_metrics.hpp>

#include <algorithm>
#include <cmath>

namespace systems::leal::campello_widgets
{
    namespace
    {
        Offset lerp(Offset a, Offset b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }
        float distance(Offset a, Offset b) { return std::hypot(b.x - a.x, b.y - a.y); }
        bool same(Offset a, Offset b) { return std::fabs(a.x - b.x) < 1e-6f && std::fabs(a.y - b.y) < 1e-6f; }

        struct Segment
        {
            enum class Kind { line, quad, cubic, arc };
            Kind   kind = Kind::line;
            Offset p[4];  ///< line: 0-1; quad: 0, control 1, end 2; cubic: 0-3
            Rect   oval;  ///< arc
            float  start = 0.0f, sweep = 0.0f;
            float  begin = 0.0f;       ///< distance along the contour where it starts
            std::vector<float> table;  ///< cumulative length at t = i / (size - 1)

            float length() const { return table.back(); }

            Offset at(float t) const
            {
                switch (kind)
                {
                    case Kind::line: return lerp(p[0], p[1], t);
                    case Kind::quad:
                    {
                        const float u = 1.0f - t;
                        return {u * u * p[0].x + 2 * u * t * p[1].x + t * t * p[2].x,
                                u * u * p[0].y + 2 * u * t * p[1].y + t * t * p[2].y};
                    }
                    case Kind::cubic:
                    {
                        const float u = 1.0f - t;
                        const float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
                        return {a * p[0].x + b * p[1].x + c * p[2].x + d * p[3].x,
                                a * p[0].y + b * p[1].y + c * p[2].y + d * p[3].y};
                    }
                    case Kind::arc:
                    {
                        const float angle = start + sweep * t;
                        const float rx = oval.width * 0.5f, ry = oval.height * 0.5f;
                        return {oval.x + rx + rx * std::cos(angle), oval.y + ry + ry * std::sin(angle)};
                    }
                }
                return p[0];
            }

            Offset derivative(float t) const
            {
                switch (kind)
                {
                    case Kind::line: return {p[1].x - p[0].x, p[1].y - p[0].y};
                    case Kind::quad:
                    {
                        const float u = 1.0f - t;
                        return {2 * u * (p[1].x - p[0].x) + 2 * t * (p[2].x - p[1].x),
                                2 * u * (p[1].y - p[0].y) + 2 * t * (p[2].y - p[1].y)};
                    }
                    case Kind::cubic:
                    {
                        const float u = 1.0f - t;
                        return {3 * u * u * (p[1].x - p[0].x) + 6 * u * t * (p[2].x - p[1].x) + 3 * t * t * (p[3].x - p[2].x),
                                3 * u * u * (p[1].y - p[0].y) + 6 * u * t * (p[2].y - p[1].y) + 3 * t * t * (p[3].y - p[2].y)};
                    }
                    case Kind::arc:
                    {
                        const float angle = start + sweep * t;
                        const float rx = oval.width * 0.5f, ry = oval.height * 0.5f;
                        return {-rx * std::sin(angle) * sweep, ry * std::cos(angle) * sweep};
                    }
                }
                return {1.0f, 0.0f};
            }

            /// Fills `table`. Lines are exact; curves are sampled finely
            /// enough that lengths are within a small fraction of a pixel.
            void measure()
            {
                if (kind == Kind::line)
                {
                    table = {0.0f, distance(p[0], p[1])};
                    return;
                }
                float rough = 0.0f;
                if (kind == Kind::arc)
                    rough = std::max(oval.width, oval.height) * 0.5f * std::fabs(sweep);
                else
                    for (int i = 0; i + 1 < (kind == Kind::quad ? 3 : 4); ++i) rough += distance(p[i], p[i + 1]);
                const int steps = std::clamp(static_cast<int>(std::ceil(rough * 2.0f)), 16, 4096);
                table.resize(static_cast<std::size_t>(steps) + 1);
                table[0] = 0.0f;
                // Simpson's rule on each step: |B'(t)| integrated.
                const float h = 1.0f / static_cast<float>(steps);
                auto speed = [this](float t) {
                    const Offset d = derivative(t);
                    return std::hypot(d.x, d.y);
                };
                double total = 0.0;
                for (int i = 0; i < steps; ++i)
                {
                    const float t0 = static_cast<float>(i) * h;
                    total += h / 6.0 * (speed(t0) + 4.0f * speed(t0 + h * 0.5f) + speed(t0 + h));
                    table[static_cast<std::size_t>(i) + 1] = static_cast<float>(total);
                }
            }

            /// The curve parameter `d` along the segment.
            float tAt(float d) const
            {
                if (d <= 0.0f) return 0.0f;
                if (d >= length()) return 1.0f;
                const auto it = std::upper_bound(table.begin(), table.end(), d);
                const std::size_t i = static_cast<std::size_t>(it - table.begin()) - 1;
                const float span = table[i + 1] - table[i];
                const float frac = span > 0.0f ? (d - table[i]) / span : 0.0f;
                return (static_cast<float>(i) + frac) / static_cast<float>(table.size() - 1);
            }

            /// Appends the part between t0 and t1 (the path is already at at(t0)).
            void append(Path& out, float t0, float t1) const
            {
                switch (kind)
                {
                    case Kind::line:
                    {
                        const Offset e = at(t1);
                        out.lineTo(e.x, e.y);
                        break;
                    }
                    case Kind::quad:
                    {
                        // The piece of a Bézier between t0 and t1 is a Bézier of
                        // the same degree: its control points come from the
                        // derivative at its ends (exact, de Casteljau's result).
                        const float span = t1 - t0;
                        const Offset a = at(t0), d0 = derivative(t0), e = at(t1);
                        out.quadTo(a.x + d0.x * span * 0.5f, a.y + d0.y * span * 0.5f, e.x, e.y);
                        break;
                    }
                    case Kind::cubic:
                    {
                        const float span = t1 - t0;
                        const Offset a = at(t0), d0 = derivative(t0), e = at(t1), d1 = derivative(t1);
                        out.cubicTo(a.x + d0.x * span / 3.0f, a.y + d0.y * span / 3.0f,
                                    e.x - d1.x * span / 3.0f, e.y - d1.y * span / 3.0f, e.x, e.y);
                        break;
                    }
                    case Kind::arc:
                        out.arcTo(oval, start + sweep * t0, sweep * (t1 - t0), false);
                        break;
                }
            }
        };
    }

    struct PathMetric::Data
    {
        std::vector<Segment> segments;
        float length = 0.0f;
        bool  closed = false;
        int   index = 0;

        const Segment& segmentAt(float d) const
        {
            for (const auto& s : segments)
                if (d < s.begin + s.length()) return s;
            return segments.back();
        }
    };

    float Tangent::angle() const { return -std::atan2(vector.y, vector.x); }

    float PathMetric::length() const noexcept { return data_ ? data_->length : 0.0f; }
    bool  PathMetric::isClosed() const noexcept { return data_ && data_->closed; }
    int   PathMetric::contourIndex() const noexcept { return data_ ? data_->index : 0; }

    std::optional<Tangent> PathMetric::getTangentForOffset(float d) const
    {
        if (!data_ || data_->length <= 0.0f) return std::nullopt;
        d = std::clamp(d, 0.0f, data_->length);
        const Segment& s = data_->segmentAt(d);
        const float t = s.tAt(d - s.begin);
        Offset v = s.derivative(t);
        float n = std::hypot(v.x, v.y);
        if (n <= 1e-12f)
        {
            // A cusp or a control point on an end: look a little further in.
            v = s.derivative(std::clamp(t < 0.5f ? t + 1e-3f : t - 1e-3f, 0.0f, 1.0f));
            n = std::hypot(v.x, v.y);
        }
        Tangent tangent;
        tangent.position = s.at(t);
        tangent.vector = n > 0.0f ? Offset{v.x / n, v.y / n} : Offset{1.0f, 0.0f};
        return tangent;
    }

    Path PathMetric::extractPath(float start, float end, bool start_with_move_to) const
    {
        Path out;
        if (!data_) return out;
        start = std::clamp(start, 0.0f, data_->length);
        end = std::clamp(end, 0.0f, data_->length);
        if (!(start < end)) return out;
        bool begun = false;
        for (const auto& s : data_->segments)
        {
            const float a = std::max(start, s.begin), b = std::min(end, s.begin + s.length());
            if (a > b || (a == b && begun)) continue;
            if (s.length() <= 0.0f) continue;
            const float t0 = s.tAt(a - s.begin), t1 = s.tAt(b - s.begin);
            if (!begun)
            {
                const Offset p = s.at(t0);
                if (start_with_move_to) out.moveTo(p.x, p.y);
                else out.lineTo(p.x, p.y);
                begun = true;
            }
            if (t1 > t0) s.append(out, t0, t1);
            if (b >= end) break;
        }
        return out;
    }

    std::vector<PathMetric> computeMetrics(const Path& path, bool force_closed)
    {
        std::vector<PathMetric> metrics;
        std::vector<Segment> segments;
        Offset current{0.0f, 0.0f}, contour_start{0.0f, 0.0f};
        bool closed = false;

        auto finish = [&] {
            if (force_closed && !segments.empty() && !closed && !same(current, contour_start))
            {
                Segment line;
                line.p[0] = current;
                line.p[1] = contour_start;
                line.measure();
                segments.push_back(line);
            }
            float begin = 0.0f;
            for (auto& s : segments)
            {
                s.begin = begin;
                begin += s.length();
            }
            if (!segments.empty() && begin > 0.0f)
            {
                auto data = std::make_shared<PathMetric::Data>();
                data->segments = std::move(segments);
                data->length = begin;
                data->closed = closed || force_closed;
                data->index = static_cast<int>(metrics.size());
                PathMetric metric;
                metric.data_ = std::move(data);
                metrics.push_back(std::move(metric));
            }
            segments.clear();
            closed = false;
        };
        auto add = [&](Segment s) {
            s.measure();
            segments.push_back(std::move(s));
        };
        auto line = [&](Offset from, Offset to) {
            Segment s;
            s.p[0] = from;
            s.p[1] = to;
            add(s);
        };

        for (const auto& cmd : path.commands())
        {
            switch (cmd.type)
            {
                case Path::PathCommandType::moveTo:
                    finish();
                    current = contour_start = cmd.p1;
                    break;
                case Path::PathCommandType::lineTo:
                    line(current, cmd.p1);
                    current = cmd.p1;
                    break;
                case Path::PathCommandType::quadTo:
                {
                    Segment s;
                    s.kind = Segment::Kind::quad;
                    s.p[0] = current;
                    s.p[1] = cmd.cp1;
                    s.p[2] = cmd.p1;
                    add(s);
                    current = cmd.p1;
                    break;
                }
                case Path::PathCommandType::cubicTo:
                {
                    Segment s;
                    s.kind = Segment::Kind::cubic;
                    s.p[0] = current;
                    s.p[1] = cmd.cp1;
                    s.p[2] = cmd.cp2;
                    s.p[3] = cmd.p1;
                    add(s);
                    current = cmd.p1;
                    break;
                }
                case Path::PathCommandType::arcTo:
                {
                    Segment s;
                    s.kind = Segment::Kind::arc;
                    s.oval = Rect{cmd.p1.x, cmd.p1.y, cmd.cp1.x, cmd.cp1.y};
                    s.start = cmd.start_angle;
                    s.sweep = cmd.sweep_angle;
                    // As drawn: a straight line to where the arc starts.
                    const Offset arc_start = s.at(0.0f);
                    if (!same(current, arc_start)) line(current, arc_start);
                    add(s);
                    current = s.at(1.0f);
                    break;
                }
                case Path::PathCommandType::close:
                    if (!segments.empty())
                    {
                        if (!same(current, contour_start)) line(current, contour_start);
                        closed = true;
                        finish();
                    }
                    // Drawing on after close() starts a new contour there.
                    current = contour_start;
                    break;
            }
        }
        finish();
        return metrics;
    }

    Path dashPath(const Path& path, const std::vector<float>& intervals, float phase)
    {
        float period = 0.0f;
        for (float i : intervals) period += std::max(0.0f, i);
        if (intervals.size() < 2 || !(period > 0.0f)) return path.copy();

        Path out;
        for (const auto& metric : computeMetrics(path))
        {
            // Where the pattern is at the contour's start.
            float offset = std::fmod(phase, period);
            if (offset < 0.0f) offset += period;
            std::size_t i = 0;
            while (offset >= std::max(0.0f, intervals[i]))
            {
                offset -= std::max(0.0f, intervals[i]);
                i = (i + 1) % intervals.size();
            }
            float d = 0.0f;
            float remaining = std::max(0.0f, intervals[i]) - offset;
            while (d < metric.length())
            {
                const float next = std::min(metric.length(), d + remaining);
                if (i % 2 == 0 && next > d)
                {
                    const Path dash = metric.extractPath(d, next);
                    for (const auto& cmd : dash.commands())
                    {
                        switch (cmd.type)
                        {
                            case Path::PathCommandType::moveTo: out.moveTo(cmd.p1.x, cmd.p1.y); break;
                            case Path::PathCommandType::lineTo: out.lineTo(cmd.p1.x, cmd.p1.y); break;
                            case Path::PathCommandType::quadTo: out.quadTo(cmd.cp1.x, cmd.cp1.y, cmd.p1.x, cmd.p1.y); break;
                            case Path::PathCommandType::cubicTo:
                                out.cubicTo(cmd.cp1.x, cmd.cp1.y, cmd.cp2.x, cmd.cp2.y, cmd.p1.x, cmd.p1.y);
                                break;
                            case Path::PathCommandType::arcTo:
                                out.arcTo(Rect{cmd.p1.x, cmd.p1.y, cmd.cp1.x, cmd.cp1.y}, cmd.start_angle,
                                          cmd.sweep_angle, false);
                                break;
                            case Path::PathCommandType::close: out.close(); break;
                        }
                    }
                }
                d = next;
                i = (i + 1) % intervals.size();
                remaining = std::max(0.0f, intervals[i]);
            }
        }
        return out;
    }
}
