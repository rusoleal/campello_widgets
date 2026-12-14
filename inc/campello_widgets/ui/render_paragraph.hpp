#pragma once

#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/inline_span.hpp>
#include <campello_widgets/ui/paragraph.hpp>
#include <campello_widgets/ui/text_style.hpp>
#include <memory>
#include <string>
#include <vector>

namespace systems::leal::campello_widgets
{

    /**
     * @brief RenderBox that lays out and paints multi-style text (RichText).
     *
     * RenderParagraph takes an InlineSpan tree, flattens it into styled text
     * runs and lays them out with a Paragraph (as Flutter's RenderParagraph
     * uses a TextPainter): wrapping, alignment, max lines, line metrics.
     */
    class RenderParagraph : public RenderBox
    {
    public:
        RenderParagraph() = default;

        void setText(std::shared_ptr<InlineSpan> text);
        void setDefaultStyle(const TextStyle& style) noexcept;
        void setTextAlign(TextAlign align) noexcept;
        void setMaxLines(size_t lines) noexcept;
        void setSoftWrap(bool wrap) noexcept;

        void performLayout() override;
        void performPaint(PaintContext& context, const Offset& offset) override;
        std::optional<float> computeDistanceToActualBaseline(TextBaseline baseline) const override;

        /** @brief Put at the end of the last line when max_lines drops text, e.g. "…". */
        void setEllipsis(std::string ellipsis);

        /** @brief The laid-out text (valid after layout). */
        const Paragraph& paragraph() const noexcept { return paragraph_; }

    protected:
        /// A new direction rebuilds the paragraph (alignment, run order).
        void textDirectionChanged() override
        {
            needs_build_ = true;
            markNeedsLayout();
        }

    private:
        void rebuild();

        std::shared_ptr<InlineSpan> text_;
        TextStyle                   default_style_;
        TextAlign                   text_align_ = TextAlign::start;
        size_t                      max_lines_ = 0;  // 0 = unlimited
        bool                        soft_wrap_ = true;
        std::string                 ellipsis_;

        Paragraph paragraph_;
        bool      needs_build_ = true;
    };

} // namespace systems::leal::campello_widgets
