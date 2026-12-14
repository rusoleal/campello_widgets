#include <campello_widgets/ui/render_text.hpp>
#include <campello_widgets/ui/render_object.hpp>
#include <campello_widgets/ui/paint_context.hpp>
#include <campello_widgets/ui/debug_flags.hpp>
#include <campello_widgets/ui/paint.hpp>
#include <campello_widgets/ui/line_breaker.hpp>

#include <algorithm>
#include <limits>

namespace systems::leal::campello_widgets
{

    void RenderText::setTextSpan(TextSpan span) noexcept
    {
        if (span_ == span) return;
        span_ = std::move(span);
        markNeedsLayout();
        markNeedsPaint();
    }

    void RenderText::setTextAlign(TextAlign align) noexcept
    {
        if (text_align_ == align) return;
        text_align_ = align;
        markNeedsPaint();
    }

    std::string RenderText::shaped(const std::string& line) const
    {
        if (text_direction_ != TextDirection::rtl || line.empty()) return line;
        return "\u200F" + line;
    }

    Size RenderText::measureText() const noexcept
    {
        if (IDrawBackend* backend = RenderObject::activeBackend())
            return backend->measureText(span_);

        // Fallback stub when no backend is registered yet.
        const float char_width  = span_.style.font_size * 0.6f;
        const float line_height = span_.style.font_size * 1.2f;
        const float text_width  = char_width * static_cast<float>(span_.text.size());
        return Size{text_width, line_height};
    }

    void RenderText::computeLines(float max_width)
    {
        const float char_width = span_.style.font_size * 0.6f;
        IDrawBackend* backend  = RenderObject::activeBackend();
        lines_ = breakLines(span_.text, max_width, [&](std::string_view piece) -> float {
            if (backend) return backend->measureText(TextSpan{shaped(std::string(piece)), span_.style}).width;
            return char_width * static_cast<float>(piece.size());
        });
    }

    void RenderText::performLayout()
    {
        line_height_ = measureText().height;


        computeLines(constraints_.max_width);

        float max_line_width = 0.0f;
        line_widths_.clear();
        for (const auto& line : lines_) {
            float w;
            if (IDrawBackend* backend = RenderObject::activeBackend())
                w = backend->measureText(TextSpan{shaped(line), span_.style}).width;
            else
                w = span_.style.font_size * 0.6f * static_cast<float>(line.size());
            line_widths_.push_back(w);
            if (w > max_line_width)
                max_line_width = w;
        }

        const float total_height = line_height_ * static_cast<float>(lines_.size());

        // Only meaningful (and only implemented) for a single computed
        // line — see TextStyle::tight_vertical_bounds's doc for why this
        // doesn't apply to multi-line text.
        tight_bounds_active_ = span_.style.tight_vertical_bounds && lines_.size() == 1;
        if (tight_bounds_active_)
        {
            IDrawBackend* backend = RenderObject::activeBackend();
            // Query with the same dpr-scaled font_size performPaint() will
            // actually rasterize at, then convert the result back to
            // logical pixels — see measureTextInkBounds()'s doc for why
            // this has to mirror rasterizeText()'s physical-pixel rounding
            // rather than working in logical units throughout.
            const float dpr = activeDevicePixelRatio();
            TextStyle scaled_style = span_.style;
            scaled_style.font_size *= dpr;
            const Rect ink_px = backend
                ? backend->measureTextInkBounds(TextSpan{shaped(lines_[0]), scaled_style, dpr})
                : Rect{0.0f, 0.0f, max_line_width * dpr, line_height_ * dpr};
            tight_bounds_top_offset_ = ink_px.y / dpr;
            size_ = constraints_.constrain(Size{max_line_width, ink_px.height / dpr});
        }
        else
        {
            size_ = constraints_.constrain(Size{max_line_width, total_height});
        }
    }

    void RenderText::performPaint(PaintContext& context, const Offset& offset)
    {
        // Logical font size: the renderer rasterizes at the canvas
        // transform's scale (device pixel ratio included).
        const TextStyle& text_style = span_.style;

        if (tight_bounds_active_)
        {
            // The rendered texture is still the full typographic box
            // (rasterizeText() is unchanged) — shift it up so the ink,
            // not the typographic top, lands at `offset` (this class's
            // own reported size_ now tightly wraps just the ink; see
            // performLayout()).
            const Offset line_offset{offset.x + lineLeft(0), offset.y - tight_bounds_top_offset_};
            context.canvas().drawText(TextSpan{shaped(lines_[0]), text_style}, line_offset);
            return;
        }

        for (std::size_t i = 0; i < lines_.size(); ++i) {
            const Offset line_offset{offset.x + lineLeft(i), offset.y + line_height_ * static_cast<float>(i)};
            context.canvas().drawText(TextSpan{shaped(lines_[i]), text_style}, line_offset);
        }
    }

    float RenderText::lineLeft(std::size_t i) const noexcept
    {
        const float room = i < line_widths_.size() ? std::max(0.0f, size_.width - line_widths_[i]) : 0.0f;
        const bool  rtl  = text_direction_ == TextDirection::rtl;
        switch (text_align_)
        {
            case TextAlign::right:  return room;
            case TextAlign::center: return room * 0.5f;
            case TextAlign::end:    return rtl ? 0.0f : room;
            case TextAlign::left:   return 0.0f;
            default:                return rtl ? room : 0.0f;   // start, justify
        }
    }

    std::optional<float> RenderText::computeDistanceToActualBaseline(TextBaseline) const
    {
        if (lines_.empty()) return std::nullopt;
        // Approximate alphabetic/ideographic baseline: roughly 75% down from
        // the top of the font's em-box -- same approximation debugPaint()
        // already used for its debug baseline lines, now promoted to a real
        // measurement other render objects (e.g. RenderBaseline) can use.
        return span_.style.font_size * 0.75f;
    }

    void RenderText::debugPaint(PaintContext& context, const Offset& offset) const
    {
        if (!DebugFlags::paintBaselinesEnabled) return;

        const float baseline_offset = span_.style.font_size * 0.75f;

        for (std::size_t i = 0; i < lines_.size(); ++i) {
            const float y = offset.y + line_height_ * static_cast<float>(i) + baseline_offset;
            context.canvas().drawLine(
                Offset{offset.x, y},
                Offset{offset.x + size_.width, y},
                Paint::stroked(Color::fromRGB(0.0f, 0.8f, 0.0f), 1.0f));
        }
    }

} // namespace systems::leal::campello_widgets
