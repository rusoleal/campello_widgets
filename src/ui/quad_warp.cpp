#include <campello_widgets/ui/quad_warp.hpp>

#include <cmath>

namespace systems::leal::campello_widgets
{
    namespace
    {
        /// A 3x3 projective matrix, row-major: x' = (a x + b y + c) / (g x + h y + i).
        struct H3
        {
            double m[9];

            Offset apply(Offset p) const
            {
                const double x = p.x;
                const double y = p.y;
                const double w = m[6] * x + m[7] * y + m[8];
                return {static_cast<float>((m[0] * x + m[1] * y + m[2]) / w),
                        static_cast<float>((m[3] * x + m[4] * y + m[5]) / w)};
            }
        };

        double cross(Offset o, Offset a, Offset b)
        {
            return (static_cast<double>(a.x) - o.x) * (static_cast<double>(b.y) - o.y) -
                   (static_cast<double>(a.y) - o.y) * (static_cast<double>(b.x) - o.x);
        }

        /// Convex, every corner turning the same way, none on a line.
        bool convex(const std::array<Offset, 4>& q)
        {
            int sign = 0;
            for (int i = 0; i < 4; ++i)
            {
                const double c = cross(q[i], q[(i + 1) % 4], q[(i + 2) % 4]);
                if (!std::isfinite(c) || std::fabs(c) < 1e-6) return false;
                const int s = c > 0.0 ? 1 : -1;
                if (sign != 0 && s != sign) return false;
                sign = s;
            }
            return true;
        }

        /// The unit square onto `q` (Heckbert's square-to-quad).
        H3 squareToQuad(const std::array<Offset, 4>& q)
        {
            const double x0 = q[0].x, y0 = q[0].y, x1 = q[1].x, y1 = q[1].y;
            const double x2 = q[2].x, y2 = q[2].y, x3 = q[3].x, y3 = q[3].y;
            const double sx = x0 - x1 + x2 - x3;
            const double sy = y0 - y1 + y2 - y3;
            if (std::fabs(sx) < 1e-9 && std::fabs(sy) < 1e-9)  // a parallelogram: affine
                return H3{{x1 - x0, x3 - x0, x0, y1 - y0, y3 - y0, y0, 0.0, 0.0, 1.0}};
            const double dx1 = x1 - x2, dx2 = x3 - x2, dy1 = y1 - y2, dy2 = y3 - y2;
            const double det = dx1 * dy2 - dx2 * dy1;
            const double g = (sx * dy2 - dx2 * sy) / det;
            const double h = (dx1 * sy - sx * dy1) / det;
            return H3{{x1 - x0 + g * x1, x3 - x0 + h * x3, x0, y1 - y0 + g * y1, y3 - y0 + h * y3, y0, g, h, 1.0}};
        }

        std::optional<H3> warp(const Rect& from, const std::array<Offset, 4>& to)
        {
            if (!(from.width > 0.0f) || !(from.height > 0.0f) || !convex(to)) return std::nullopt;
            const H3 s = squareToQuad(to);
            // from -> unit square: u = (x - left) / width, v = (y - top) / height.
            const double iw = 1.0 / from.width, ih = 1.0 / from.height;
            const double tx = -static_cast<double>(from.x) * iw, ty = -static_cast<double>(from.y) * ih;
            H3 out{};
            // out = s * [iw 0 tx; 0 ih ty; 0 0 1]
            for (int r = 0; r < 3; ++r)
            {
                const double a = s.m[r * 3 + 0], b = s.m[r * 3 + 1], c = s.m[r * 3 + 2];
                out.m[r * 3 + 0] = a * iw;
                out.m[r * 3 + 1] = b * ih;
                out.m[r * 3 + 2] = a * tx + b * ty + c;
            }
            return out;
        }

        std::optional<H3> inverse(const H3& h)
        {
            const double* m = h.m;
            const double a = m[4] * m[8] - m[5] * m[7];
            const double b = m[5] * m[6] - m[3] * m[8];
            const double c = m[3] * m[7] - m[4] * m[6];
            const double det = m[0] * a + m[1] * b + m[2] * c;
            if (!std::isfinite(det) || std::fabs(det) < 1e-12) return std::nullopt;
            const double k = 1.0 / det;
            return H3{{a * k, (m[2] * m[7] - m[1] * m[8]) * k, (m[1] * m[5] - m[2] * m[4]) * k,
                       b * k, (m[0] * m[8] - m[2] * m[6]) * k, (m[2] * m[3] - m[0] * m[5]) * k,
                       c * k, (m[1] * m[6] - m[0] * m[7]) * k, (m[0] * m[4] - m[1] * m[3]) * k}};
        }
    }

    std::optional<vector_math::Matrix4<float>> quadWarp(const Rect& from, const std::array<Offset, 4>& to)
    {
        const auto h = warp(from, to);
        if (!h) return std::nullopt;
        // Row-major 4x4, column vectors: z passes through, w = g x + h y + i.
        vector_math::Matrix4<float> m(0.0f);
        const auto f = [](double v) { return static_cast<float>(v); };
        m.data[0] = f(h->m[0]);  m.data[1] = f(h->m[1]);  m.data[3] = f(h->m[2]);
        m.data[4] = f(h->m[3]);  m.data[5] = f(h->m[4]);  m.data[7] = f(h->m[5]);
        m.data[10] = 1.0f;
        m.data[12] = f(h->m[6]); m.data[13] = f(h->m[7]); m.data[15] = f(h->m[8]);
        return m;
    }

    std::optional<Offset> warpPoint(const Rect& from, const std::array<Offset, 4>& to, Offset point)
    {
        const auto h = warp(from, to);
        if (!h) return std::nullopt;
        return h->apply(point);
    }

    std::optional<Offset> unwarpPoint(const Rect& from, const std::array<Offset, 4>& to, Offset point)
    {
        const auto h = warp(from, to);
        if (!h) return std::nullopt;
        const auto inv = inverse(*h);
        if (!inv) return std::nullopt;
        return inv->apply(point);
    }

} // namespace systems::leal::campello_widgets
