#include <campello_widgets/ui/render_paragraph.hpp>
#include <campello_widgets/ui/paint_context.hpp>

#include <cmath>
#include <limits>

namespace systems::leal::campello_widgets
{
    void RenderParagraph::setText(std::shared_ptr<InlineSpan> text)
    {
        if (text_ != text)
        {
            text_ = std::move(text);
            needs_build_ = true;
            markNeedsLayout();
        }
    }

    void RenderParagraph::setDefaultStyle(const TextStyle& style) noexcept
    {
        if (!(default_style_ == style))
        {
            default_style_ = style;
            needs_build_ = true;
            markNeedsLayout();
        }
    }

    void RenderParagraph::setTextAlign(TextAlign align) noexcept
    {
        if (text_align_ != align)
        {
            text_align_ = align;
            needs_build_ = true;
            markNeedsLayout();
        }
    }

    void RenderParagraph::setMaxLines(size_t lines) noexcept
    {
        if (max_lines_ != lines)
        {
            max_lines_ = lines;
            needs_build_ = true;
            markNeedsLayout();
        }
    }

    void RenderParagraph::setSoftWrap(bool wrap) noexcept
    {
        if (soft_wrap_ != wrap)
        {
            soft_wrap_ = wrap;
            markNeedsLayout();
        }
    }

    void RenderParagraph::setEllipsis(std::string ellipsis)
    {
        if (ellipsis_ != ellipsis)
        {
            ellipsis_ = std::move(ellipsis);
            needs_build_ = true;
            markNeedsLayout();
        }
    }

    void RenderParagraph::rebuild()
    {
        ParagraphStyle style;
        style.text_align = text_align_;
        style.text_direction = text_direction_;
        if (max_lines_ > 0) style.max_lines = max_lines_;
        style.ellipsis = ellipsis_;
        style.default_style = default_style_;

        ParagraphBuilder builder(style);
        std::vector<InlineSpan::TextRun> runs;
        if (text_) text_->collectTextRuns(runs);
        for (const auto& run : runs)
        {
            // Runs carry their whole style (RichText applied the default).
            builder.pushStyle(run.style);
            builder.addText(run.text);
            builder.pop();
        }
        paragraph_ = builder.build();
        needs_build_ = false;
    }

    void RenderParagraph::performLayout()
    {
        if (needs_build_) rebuild();

        const float max_width = constraints_.max_width;
        const bool wrap = soft_wrap_ && std::isfinite(max_width);
        paragraph_.layout(wrap ? max_width : std::numeric_limits<float>::infinity());

        // As Flutter's TextPainter: as wide as the text within the
        // constraints, then laid out again at that width so alignment is
        // relative to the box actually taken. Without wrapping it never
        // narrows (that would wrap); the box clips instead.
        const float upper = wrap ? max_width : std::numeric_limits<float>::infinity();
        const float width = std::min(std::max(paragraph_.maxIntrinsicWidth(), constraints_.min_width), upper);
        if (width != paragraph_.width()) paragraph_.layout(width);

        size_ = constraints_.constrain(Size{width, paragraph_.height()});
    }

    std::optional<float> RenderParagraph::computeDistanceToActualBaseline(TextBaseline) const
    {
        return paragraph_.alphabeticBaseline();
    }

    void RenderParagraph::performPaint(PaintContext& context, const Offset& offset)
    {
        context.canvas().drawParagraph(paragraph_, offset);
    }
}
