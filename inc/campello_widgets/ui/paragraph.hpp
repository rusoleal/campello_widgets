#pragma once

#include <campello_widgets/ui/offset.hpp>
#include <campello_widgets/ui/rect.hpp>
#include <campello_widgets/ui/text_style.hpp>
#include <campello_widgets/ui/text_system.hpp>

#include <cstddef>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace systems::leal::campello_widgets
{
    class Canvas;

    /**
     * @brief How a Paragraph is laid out as a whole (Flutter's
     * `ParagraphStyle`).
     */
    struct ParagraphStyle
    {
        TextAlign                  text_align     = TextAlign::start;
        TextDirection              text_direction = TextDirection::ltr;
        /** @brief At most this many lines; the rest is dropped. */
        std::optional<std::size_t> max_lines;
        /**
         * @brief Put at the end of the last line when text is dropped
         * (`max_lines`) or a line is too wide, e.g. "…". Empty: none. As in
         * Flutter, it needs `max_lines`.
         */
        std::string                ellipsis;
        /** @brief Line height multiple for every line (a style's own `height` wins). */
        std::optional<float>       height;
        /** @brief The style of text added before any pushStyle(), and of empty lines. */
        TextStyle                  default_style;
    };

    /** @brief One laid-out line (Flutter's `LineMetrics`). Paragraph coordinates. */
    struct LineMetrics
    {
        std::size_t start      = 0;      ///< first byte of the line
        std::size_t end        = 0;      ///< past its last byte (trailing spaces, not the newline)
        bool        hard_break = false;  ///< ends with a newline
        float       ascent     = 0.0f;   ///< baseline to the top of the line
        float       descent    = 0.0f;   ///< baseline to the bottom of the line
        float       height     = 0.0f;   ///< ascent + descent
        float       width      = 0.0f;   ///< drawn width, trailing spaces excluded
        float       left       = 0.0f;   ///< where the line starts (alignment)
        float       baseline   = 0.0f;   ///< from the paragraph's top
        std::size_t line_number = 0;
    };

    /**
     * @brief Styled text laid out into lines, measured and drawn on any
     * Canvas, with no widgets (Flutter's `dart:ui` `Paragraph`).
     *
     * Make one with ParagraphBuilder, call layout(width), read its size and
     * metrics, draw it with `Canvas::drawParagraph()`. Lines break at spaces
     * and newlines; a word wider than the line breaks between code points.
     * Measuring uses `TextSystem::instance()`, so the same text, styles and
     * width always give the same lines on one machine.
     *
     * Offsets into the text are UTF-8 byte offsets, on code point
     * boundaries.
     */
    class Paragraph
    {
    public:
        Paragraph() = default;

        /**
         * @brief Breaks lines to `width` and positions them. Infinity: only
         * newlines break; alignment is then relative to the longest line.
         */
        void layout(float width);

        float width() const noexcept { return width_; }
        float height() const noexcept { return height_; }
        float longestLine() const noexcept { return longest_line_; }
        /** @brief The widest word: no narrower width avoids breaking words. */
        float minIntrinsicWidth() const noexcept { return min_intrinsic_; }
        /** @brief The width with no wrapping (only newlines break). */
        float maxIntrinsicWidth() const noexcept { return max_intrinsic_; }
        /** @brief The first line's baseline, from the top. */
        float alphabeticBaseline() const noexcept;
        /** @brief Whether `max_lines` dropped text. */
        bool didExceedMaxLines() const noexcept { return exceeded_; }

        std::vector<LineMetrics> computeLineMetrics() const;

        /** @brief Boxes covering the bytes [start, end), one per run per line. */
        std::vector<Rect> getBoxesForRange(std::size_t start, std::size_t end) const;
        /** @brief The text offset nearest a point (where a caret goes). */
        std::size_t getPositionForOffset(Offset point) const;

        const std::string& text() const noexcept { return text_; }
        const ParagraphStyle& style() const noexcept { return style_; }

        /** @brief Draws it, top-left at `origin`. Use `Canvas::drawParagraph()`. */
        void paint(Canvas& canvas, Offset origin) const;

    private:
        friend class ParagraphBuilder;

        struct StyleRun
        {
            std::size_t start = 0, end = 0;
            TextStyle   style;
        };

        /// A piece of one line in one style, drawn with one drawText().
        struct Run
        {
            std::size_t start = 0, end = 0;  ///< bytes (the ellipsis: empty, at the line end)
            std::size_t style = 0;           ///< index in styles_
            bool        ellipsis = false;
            bool        rtl = false;         ///< laid right to left (positions in it count from its right)
            float       x = 0.0f;            ///< from the paragraph's left (where it's drawn: visual order)
            float       width = 0.0f;
            TextMetrics metrics;
        };

        struct Line
        {
            std::size_t      start = 0, end = 0, visible_end = 0;
            bool             hard_break = false;
            float            top = 0.0f, ascent = 0.0f, descent = 0.0f;
            float            width = 0.0f, left = 0.0f;
            std::vector<Run> runs;
        };

        std::size_t styleAt(std::size_t offset) const;
        TextMetrics measure(std::size_t start, std::size_t end) const;   // one style
        float       widthOf(std::size_t start, std::size_t end) const;   // any styles
        float       lineHeightFactor(const TextStyle& style) const;
        /// Right to left: places the runs from the right, keeping
        /// left-to-right stretches in their order (bidi at run level).
        void        orderRunsRightToLeft(Line& line) const;
        /// Where position `i` of `run` is, from the paragraph's left.
        float       xOf(const Run& run, std::size_t i) const;
        /// The text as drawn: led by a direction mark under right to left.
        std::string drawnText(const Run& run, std::string text) const;
        Line        makeLine(std::size_t start, std::size_t end, bool hard_break, bool last_of_paragraph,
                             float width) const;
        void        addEllipsis(Line& line, float width) const;
        void        finishLine(Line& line) const;
        std::size_t nextCodePoint(std::size_t i) const;
        std::size_t previousCodePoint(std::size_t i) const;
        TextAlign   resolvedAlign() const;

        std::string           text_;
        std::vector<StyleRun> styles_;
        ParagraphStyle        style_;

        std::vector<Line> lines_;
        float width_ = 0.0f, height_ = 0.0f, longest_line_ = 0.0f;
        float min_intrinsic_ = 0.0f, max_intrinsic_ = 0.0f;
        bool  exceeded_ = false;

        mutable std::map<std::pair<std::size_t, std::size_t>, TextMetrics> cache_;
        mutable TextSystem* cache_system_ = nullptr;
    };

    /**
     * @brief Builds a Paragraph from styled text (Flutter's
     * `ParagraphBuilder`).
     *
     * @code
     * ParagraphBuilder b(ParagraphStyle{.text_align = TextAlign::center});
     * b.pushStyle(TextStyle{}.withFontSize(24));
     * b.addText("ALERT ");
     * b.pushStyle(TextStyle{}.withColor(Color::red()));
     * b.addText("REACTOR");
     * Paragraph p = b.build();
     * p.layout(300);
     * canvas.drawParagraph(p, {20, 20});
     * @endcode
     */
    class ParagraphBuilder
    {
    public:
        explicit ParagraphBuilder(ParagraphStyle style = {});

        /** @brief Styles the text added next: `style` merged over the current one. */
        void pushStyle(const TextStyle& style);
        /** @brief Back to the style before the last pushStyle(). */
        void pop();
        void addText(std::string_view utf8);

        /** @brief The paragraph, not laid out yet. The builder is then empty. */
        Paragraph build();

    private:
        Paragraph              paragraph_;
        std::vector<TextStyle> stack_;
    };
}
