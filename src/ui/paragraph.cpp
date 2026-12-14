#include <campello_widgets/ui/paragraph.hpp>
#include <campello_widgets/ui/canvas.hpp>
#include <campello_widgets/ui/paint.hpp>

#include <algorithm>
#include <cmath>

namespace systems::leal::campello_widgets
{
    namespace
    {
        constexpr std::size_t npos = static_cast<std::size_t>(-1);
        // Float slack when comparing a width with the line's: laying out
        // again at a paragraph's own longestLine() must give the same lines.
        constexpr float kSlack = 1e-3f;

        bool isSpace(char c) { return c == ' ' || c == '\t'; }
    }

    // ---------------------------------------------------------------------
    // ParagraphBuilder
    // ---------------------------------------------------------------------

    ParagraphBuilder::ParagraphBuilder(ParagraphStyle style)
    {
        paragraph_.style_ = std::move(style);
        stack_.push_back(paragraph_.style_.default_style);
    }

    void ParagraphBuilder::pushStyle(const TextStyle& style)
    {
        stack_.push_back(stack_.back().merge(style));
    }

    void ParagraphBuilder::pop()
    {
        if (stack_.size() > 1) stack_.pop_back();
    }

    void ParagraphBuilder::addText(std::string_view utf8)
    {
        if (utf8.empty()) return;
        auto& p = paragraph_;
        const std::size_t start = p.text_.size();
        p.text_.append(utf8);
        if (!p.styles_.empty() && p.styles_.back().end == start && p.styles_.back().style == stack_.back())
            p.styles_.back().end = p.text_.size();
        else
            p.styles_.push_back({start, p.text_.size(), stack_.back()});
    }

    Paragraph ParagraphBuilder::build()
    {
        Paragraph built = std::move(paragraph_);
        paragraph_ = Paragraph{};
        paragraph_.style_ = built.style_;
        stack_.assign(1, built.style_.default_style);
        return built;
    }

    // ---------------------------------------------------------------------
    // Measuring
    // ---------------------------------------------------------------------

    std::size_t Paragraph::styleAt(std::size_t offset) const
    {
        if (styles_.empty()) return npos;
        for (std::size_t i = 0; i < styles_.size(); ++i)
            if (offset < styles_[i].end) return i;
        return styles_.size() - 1;
    }

    TextMetrics Paragraph::measure(std::size_t start, std::size_t end) const
    {
        TextSystem& system = TextSystem::instance();
        if (cache_system_ != &system)
        {
            cache_.clear();
            cache_system_ = &system;
        }
        const auto key = std::make_pair(start, end);
        if (auto it = cache_.find(key); it != cache_.end()) return it->second;
        const std::size_t s = styleAt(start);
        const TextStyle& style = s == npos ? style_.default_style : styles_[s].style;
        const TextMetrics m = start >= end ? system.fontMetrics(style)
                                           : system.measure(TextSpan{text_.substr(start, end - start), style});
        cache_[key] = m;
        return m;
    }

    float Paragraph::widthOf(std::size_t start, std::size_t end) const
    {
        float width = 0.0f;
        for (const auto& run : styles_)
        {
            const std::size_t a = std::max(start, run.start), b = std::min(end, run.end);
            if (a < b) width += measure(a, b).width;
        }
        return width;
    }

    float Paragraph::lineHeightFactor(const TextStyle& style) const
    {
        if (style.height) return *style.height;
        if (style_.height) return *style_.height;
        return 0.0f;
    }

    std::size_t Paragraph::nextCodePoint(std::size_t i) const
    {
        ++i;
        while (i < text_.size() && (static_cast<unsigned char>(text_[i]) & 0xC0) == 0x80) ++i;
        return std::min(i, text_.size());
    }

    std::size_t Paragraph::previousCodePoint(std::size_t i) const
    {
        if (i == 0) return 0;
        --i;
        while (i > 0 && (static_cast<unsigned char>(text_[i]) & 0xC0) == 0x80) --i;
        return i;
    }

    TextAlign Paragraph::resolvedAlign() const
    {
        const bool rtl = style_.text_direction == TextDirection::rtl;
        switch (style_.text_align)
        {
            case TextAlign::start: return rtl ? TextAlign::right : TextAlign::left;
            case TextAlign::end:   return rtl ? TextAlign::left : TextAlign::right;
            default:               return style_.text_align;
        }
    }

    // ---------------------------------------------------------------------
    // Lines
    // ---------------------------------------------------------------------

    namespace
    {
        /// The first strong character's direction: +1 left to right, -1
        /// right to left, 0 none (digits, spaces, punctuation).
        int strongDirection(std::string_view text)
        {
            std::size_t i = 0;
            while (i < text.size())
            {
                const auto b = static_cast<unsigned char>(text[i]);
                std::size_t n = b < 0x80 ? 1 : (b >> 5) == 0x6 ? 2 : (b >> 4) == 0xE ? 3 : (b >> 3) == 0x1E ? 4 : 1;
                if (i + n > text.size()) n = 1;
                char32_t c = n == 1 ? b : n == 2 ? (b & 0x1F) : n == 3 ? (b & 0x0F) : (b & 0x07);
                for (std::size_t k = 1; k < n; ++k) c = (c << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
                i += n;
                if ((c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF) ||
                    (c >= 0x10800 && c <= 0x10FFF) || (c >= 0x1E800 && c <= 0x1EFFF) || c == 0x200F)
                    return -1;
                if ((c >= U'A' && c <= U'Z') || (c >= U'a' && c <= U'z') || c == 0x200E) return 1;
                if (c >= 0x00C0 && c != 0x00D7 && c != 0x00F7 && !(c >= 0x2000 && c <= 0x2BFF) &&
                    !(c >= 0x3000 && c <= 0x303F) && !(c >= 0xFE00 && c <= 0xFE6F) && !(c >= 0xFF00 && c <= 0xFF20))
                    return 1;   // other letters: Latin, Cyrillic, Greek, Indic, CJK, ...
            }
            return 0;
        }
    }

    void Paragraph::orderRunsRightToLeft(Line& line) const
    {
        // Items in logical order: a stretch of left-to-right runs (with the
        // neutral runs between them) is one item, kept in its order; every
        // other run is an item of its own. The items go from the right.
        const std::size_t n = line.runs.size();
        std::vector<int> dir(n, 0);
        for (std::size_t r = 0; r < n; ++r)
        {
            const Run& run = line.runs[r];
            dir[r] = run.ellipsis ? 0 : strongDirection(std::string_view(text_).substr(run.start, run.end - run.start));
        }
        std::vector<std::pair<std::size_t, std::size_t>> items;   // [first, last] run indices
        std::size_t r = 0;
        while (r < n)
        {
            if (dir[r] == 1)
            {
                std::size_t last = r;
                for (std::size_t k = r + 1; k < n && dir[k] >= 0; ++k)
                    if (dir[k] == 1) last = k;
                items.emplace_back(r, last);
                r = last + 1;
            }
            else
            {
                items.emplace_back(r, r);
                ++r;
            }
        }
        float x = 0.0f;
        for (auto it = items.rbegin(); it != items.rend(); ++it)
            for (std::size_t k = it->first; k <= it->second; ++k)
            {
                Run& run = line.runs[k];
                run.rtl  = dir[it->first] != 1;
                run.x    = x;
                x       += run.width;
            }
    }

    float Paragraph::xOf(const Run& run, std::size_t i) const
    {
        const float along = i <= run.start ? 0.0f : (i >= run.end ? run.width : measure(run.start, i).width);
        return run.rtl ? run.x + run.width - along : run.x + along;
    }

    std::string Paragraph::drawnText(const Run& run, std::string text) const
    {
        if (style_.text_direction != TextDirection::rtl || text.empty()) return text;
        return (run.rtl ? "\u200F" : "\u200E") + text;
    }

    Paragraph::Line Paragraph::makeLine(std::size_t start, std::size_t end, bool hard_break,
                                        bool last_of_paragraph, float width) const
    {
        Line line;
        line.start = start;
        line.end = end;
        line.hard_break = hard_break;
        std::size_t visible = end;
        while (visible > start && isSpace(text_[visible - 1])) --visible;
        line.visible_end = visible;

        const bool justify = resolvedAlign() == TextAlign::justify && !last_of_paragraph && std::isfinite(width);

        // Pieces: one per style; when justifying, also one per word and per gap.
        float x = 0.0f;
        std::size_t gaps = 0;
        for (std::size_t r = 0; r < styles_.size(); ++r)
        {
            std::size_t a = std::max(start, styles_[r].start);
            const std::size_t b = std::min(visible, styles_[r].end);
            while (a < b)
            {
                std::size_t c = b;
                if (justify)
                {
                    const bool space = isSpace(text_[a]);
                    c = a;
                    while (c < b && isSpace(text_[c]) == space) ++c;
                    if (space) ++gaps;
                }
                const TextMetrics m = measure(a, c);
                Run run;
                run.start = a;
                run.end = c;
                run.style = r;
                run.x = x;
                run.width = m.width;
                run.metrics = m;
                line.runs.push_back(run);
                x += m.width;
                a = c;
            }
        }
        line.width = x;

        if (justify && gaps > 0 && width > line.width)
        {
            const float extra = (width - line.width) / static_cast<float>(gaps);
            float shift = 0.0f;
            for (auto& run : line.runs)
            {
                run.x += shift;
                if (isSpace(text_[run.start]))
                {
                    run.width += extra;
                    shift += extra;
                }
            }
            line.width = width;
        }
        if (style_.text_direction == TextDirection::rtl) orderRunsRightToLeft(line);
        finishLine(line);
        return line;
    }

    void Paragraph::finishLine(Line& line) const
    {
        line.ascent = line.descent = 0.0f;
        auto include = [&](const TextMetrics& m, const TextStyle& style) {
            float above = m.baseline(), below = m.descent;
            const float factor = lineHeightFactor(style);
            const float natural = above + below;
            if (factor > 0.0f && natural > 0.0f)
            {
                const float total = factor * style.font_size;
                above = total * above / natural;
                below = total - above;
            }
            line.ascent = std::max(line.ascent, above);
            line.descent = std::max(line.descent, below);
        };
        if (line.runs.empty())
        {
            // An empty line is as tall as its style's font.
            const std::size_t s = styleAt(line.start);
            const TextStyle& style = s == npos ? style_.default_style : styles_[s].style;
            include(TextSystem::instance().fontMetrics(style), style);
            return;
        }
        for (const auto& run : line.runs)
            include(run.metrics, run.style == npos ? style_.default_style : styles_[run.style].style);
    }

    void Paragraph::addEllipsis(Line& line, float width) const
    {
        const std::size_t s = line.runs.empty() ? styleAt(line.start) : line.runs.back().style;
        const TextStyle& style = s == npos ? style_.default_style : styles_[s].style;
        const TextMetrics e = TextSystem::instance().measure(TextSpan{style_.ellipsis, style});

        std::size_t end = line.visible_end;
        if (std::isfinite(width))
        {
            while (end > line.start && widthOf(line.start, end) + e.width > width + kSlack)
            {
                end = previousCodePoint(end);
                while (end > line.start && isSpace(text_[end - 1])) --end;
            }
        }
        line = makeLine(line.start, end, false, true, width);
        Run run;
        run.start = run.end = end;
        run.style = s;
        run.ellipsis = true;
        run.x = line.width;
        run.width = e.width;
        run.metrics = e;
        if (style_.text_direction == TextDirection::rtl)
        {
            // The line ends on the left: the ellipsis goes there.
            for (auto& r : line.runs) r.x += e.width;
            run.x   = 0.0f;
            run.rtl = true;
        }
        line.runs.push_back(run);
        line.width += e.width;
        finishLine(line);
    }

    void Paragraph::layout(float width)
    {
        if (!(width >= 0.0f)) width = 0.0f;  // negative or NaN
        const bool bounded = std::isfinite(width);
        const std::size_t max_lines = style_.max_lines.value_or(npos);

        lines_.clear();
        exceeded_ = false;
        min_intrinsic_ = max_intrinsic_ = longest_line_ = 0.0f;

        // Returns false (and drops the line) when max_lines is reached.
        auto push = [&](std::size_t start, std::size_t end, bool hard, bool last) {
            if (lines_.size() >= max_lines)
            {
                exceeded_ = true;
                return false;
            }
            lines_.push_back(makeLine(start, end, hard, last, width));
            return true;
        };

        // Intrinsic widths, summed word by word as the line breaking below
        // does, so that laying out at maxIntrinsicWidth() breaks no line.
        for (std::size_t i = 0; i <= text_.size();)
        {
            float line = 0.0f;
            while (i < text_.size() && text_[i] != '\n')
            {
                std::size_t word_end = i;
                while (word_end < text_.size() && text_[word_end] != '\n' && !isSpace(text_[word_end])) ++word_end;
                std::size_t gap_end = word_end;
                while (gap_end < text_.size() && isSpace(text_[gap_end])) ++gap_end;
                const float word = widthOf(i, word_end);
                min_intrinsic_ = std::max(min_intrinsic_, word);
                max_intrinsic_ = std::max(max_intrinsic_, line + word);
                line += word + (gap_end > word_end ? widthOf(word_end, gap_end) : 0.0f);
                i = gap_end;
            }
            ++i;  // past the newline (or the end)
        }

        std::size_t paragraph_start = 0;
        bool stopped = false;
        while (!stopped)
        {
            std::size_t paragraph_end = text_.find('\n', paragraph_start);
            const bool hard = paragraph_end != std::string::npos;
            if (!hard) paragraph_end = text_.size();

            std::size_t line_start = paragraph_start;
            float line_width = 0.0f;
            bool has_words = false;
            std::size_t i = paragraph_start;
            while (i < paragraph_end && !stopped)
            {
                std::size_t word_end = i;
                while (word_end < paragraph_end && !isSpace(text_[word_end])) ++word_end;
                std::size_t gap_end = word_end;
                while (gap_end < paragraph_end && isSpace(text_[gap_end])) ++gap_end;

                float word = widthOf(i, word_end);

                if (bounded)
                {
                    if (has_words && line_width + word > width + kSlack)
                    {
                        if (!push(line_start, i, false, false)) { stopped = true; break; }
                        line_start = i;
                        line_width = 0.0f;
                        has_words = false;
                    }
                    if (!has_words && word > width + kSlack)
                    {
                        // Too wide for any line: break it between code points.
                        std::size_t piece = i;
                        while (widthOf(piece, word_end) > width + kSlack)
                        {
                            std::size_t cut = nextCodePoint(piece);  // at least one
                            while (cut < word_end)
                            {
                                const std::size_t next = nextCodePoint(cut);
                                if (widthOf(piece, next) > width + kSlack) break;
                                cut = next;
                            }
                            if (cut >= word_end) break;
                            if (!push(piece, cut, false, false)) { stopped = true; break; }
                            piece = cut;
                        }
                        if (stopped) break;
                        line_start = piece;
                        word = widthOf(piece, word_end);
                    }
                }
                line_width += word + (gap_end > word_end ? widthOf(word_end, gap_end) : 0.0f);
                has_words = true;
                i = gap_end;
            }
            if (stopped) break;
            if (!push(line_start, paragraph_end, hard, true)) break;
            if (!hard) break;
            paragraph_start = paragraph_end + 1;
        }

        if (exceeded_ && !style_.ellipsis.empty() && !lines_.empty())
            addEllipsis(lines_.back(), width);

        for (const auto& line : lines_) longest_line_ = std::max(longest_line_, line.width);
        width_ = bounded ? width : longest_line_;

        const TextAlign align = resolvedAlign();
        float top = 0.0f;
        for (auto& line : lines_)
        {
            line.top = top;
            top += line.ascent + line.descent;
            const float room = width_ - line.width;
            switch (align)
            {
                case TextAlign::right:  line.left = room; break;
                case TextAlign::center: line.left = room * 0.5f; break;
                default:                line.left = 0.0f; break;
            }
        }
        height_ = top;
    }

    float Paragraph::alphabeticBaseline() const noexcept
    {
        return lines_.empty() ? 0.0f : lines_.front().top + lines_.front().ascent;
    }

    std::vector<LineMetrics> Paragraph::computeLineMetrics() const
    {
        std::vector<LineMetrics> out;
        out.reserve(lines_.size());
        for (std::size_t i = 0; i < lines_.size(); ++i)
        {
            const Line& l = lines_[i];
            LineMetrics m;
            m.start = l.start;
            m.end = l.end;
            m.hard_break = l.hard_break;
            m.ascent = l.ascent;
            m.descent = l.descent;
            m.height = l.ascent + l.descent;
            m.width = l.width;
            m.left = l.left;
            m.baseline = l.top + l.ascent;
            m.line_number = i;
            out.push_back(m);
        }
        return out;
    }

    std::vector<Rect> Paragraph::getBoxesForRange(std::size_t start, std::size_t end) const
    {
        std::vector<Rect> boxes;
        for (const auto& line : lines_)
        {
            for (const auto& run : line.runs)
            {
                if (run.ellipsis) continue;
                const std::size_t a = std::max(start, run.start), b = std::min(end, run.end);
                if (a >= b) continue;
                const float xa = xOf(run, a), xb = xOf(run, b);
                const float x0 = std::min(xa, xb), x1 = std::max(xa, xb);
                boxes.push_back(Rect::fromLTWH(line.left + x0, line.top, x1 - x0, line.ascent + line.descent));
            }
        }
        return boxes;
    }

    std::size_t Paragraph::getPositionForOffset(Offset point) const
    {
        if (lines_.empty()) return 0;
        const Line* line = &lines_.back();
        for (const auto& l : lines_)
        {
            if (point.y < l.top + l.ascent + l.descent)
            {
                line = &l;
                break;
            }
        }
        const float x = point.x - line->left;
        const bool rtl = style_.text_direction == TextDirection::rtl;
        if (line->runs.empty() || x <= 0.0f) return rtl ? line->visible_end : line->start;
        for (const auto& run : line->runs)
        {
            if (run.ellipsis || x >= run.x + run.width || x < run.x) continue;
            std::size_t best = run.start;
            float best_distance = std::fabs(x - xOf(run, run.start));
            for (std::size_t i = nextCodePoint(run.start); i <= run.end; i = nextCodePoint(i))
            {
                const float xi = xOf(run, i);
                const float d = std::fabs(x - xi);
                if (d < best_distance)
                {
                    best = i;
                    best_distance = d;
                }
                if (i >= run.end) break;
            }
            return best;
        }
        return rtl ? line->start : line->visible_end;
    }

    // ---------------------------------------------------------------------
    // Drawing
    // ---------------------------------------------------------------------

    void Paragraph::paint(Canvas& canvas, Offset origin) const
    {
        for (const auto& line : lines_)
        {
            const float baseline = origin.y + line.top + line.ascent;
            for (const auto& run : line.runs)
            {
                const TextStyle& style = run.style == npos ? style_.default_style : styles_[run.style].style;
                std::string text = run.ellipsis ? style_.ellipsis : text_.substr(run.start, run.end - run.start);
                const float x = origin.x + line.left + run.x;
                const bool blank = std::all_of(text.begin(), text.end(), [](char c) { return isSpace(c); });
                if (!blank) canvas.drawText(TextSpan{drawnText(run, std::move(text)), style}, Offset{x, baseline - run.metrics.baseline()});

                if (style.decoration == TextDecoration::none) continue;
                const Color color = style.decoration_color.value_or(style.color);
                const float thickness = std::max(0.5f, style.font_size / 14.0f * style.decoration_thickness);
                auto rule = [&](float y) {
                    canvas.drawRect(Rect::fromLTWH(x, y - thickness * 0.5f, run.width, thickness),
                                    Paint::filled(color));
                };
                if (hasDecoration(style.decoration, TextDecoration::underline))
                    rule(baseline + std::max(thickness, run.metrics.descent * 0.4f));
                if (hasDecoration(style.decoration, TextDecoration::overline))
                    rule(baseline - run.metrics.ascent);
                if (hasDecoration(style.decoration, TextDecoration::lineThrough))
                    rule(baseline - run.metrics.ascent * 0.3f);
            }
        }
    }
}
