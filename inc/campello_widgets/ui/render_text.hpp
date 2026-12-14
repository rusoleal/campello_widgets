#pragma once

#include <string>
#include <vector>
#include <campello_widgets/ui/render_box.hpp>
#include <campello_widgets/ui/text_span.hpp>
#include <campello_widgets/ui/rect.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief RenderBox that measures and paints a single TextSpan.
     *
     * Text measurement in `performLayout()` uses a stub estimation
     * (character_width ≈ font_size × 0.6, line_height ≈ font_size × 1.2).
     * Real font metrics will be wired up when the GPU font atlas is
     * implemented in the text rendering phase.
     *
     * Word wrapping is performed during layout: words are broken across lines
     * so that no line exceeds `constraints_.max_width`.
     */
    class RenderText : public RenderBox
    {
    public:
        void setTextSpan(TextSpan span) noexcept;
        const TextSpan& textSpan() const noexcept { return span_; }

        /**
         * @brief How the lines sit in the text's width: `start` (the
         *        default) is the left under left-to-right, the right under
         *        right-to-left; `justify` is drawn as `start`.
         */
        void setTextAlign(TextAlign align) noexcept;
        TextAlign textAlign() const noexcept { return text_align_; }

        void performLayout() override;
        void performPaint(PaintContext& context, const Offset& offset) override;
        void debugPaint(PaintContext& context, const Offset& offset) const override;
        std::optional<float> computeDistanceToActualBaseline(TextBaseline baseline) const override;

    private:
        /** @brief Estimates the bounding size of a single-line span. */
        Size measureText() const noexcept;

        /** @brief Breaks `span_.text` into word-wrapped lines within `max_width`. */
        void computeLines(float max_width);

        TextSpan             span_;
        TextAlign            text_align_ = TextAlign::start;
        std::vector<float>   line_widths_;

        /// The line as drawn and measured: under right-to-left, led by a
        /// right-to-left mark (U+200F) so the platform lays it out with a
        /// right-to-left base direction ("3 لوحات" reads from the right
        /// even though it starts with a digit, a Latin word sits at the
        /// end).
        std::string shaped(const std::string& line) const;

        /// Line i's left edge in the box, by the alignment and direction.
        float lineLeft(std::size_t i) const noexcept;
        std::vector<std::string> lines_;
        float                line_height_ = 0.0f;

        /**
         * @brief Set in performLayout() when span_.style.tight_vertical_bounds
         * is active for this (single-line) paint — the ink's offset from
         * the typographic box's top, and its tight height. Consumed by
         * performPaint() to reposition the (unchanged, typographic-sized)
         * rendered glyph texture so it lands correctly within the tighter
         * size_ this class reports. See TextStyle::tight_vertical_bounds.
         */
        bool  tight_bounds_active_ = false;
        float tight_bounds_top_offset_ = 0.0f;
    };

} // namespace systems::leal::campello_widgets
