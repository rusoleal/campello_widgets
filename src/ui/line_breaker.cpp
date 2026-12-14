#include <campello_widgets/ui/line_breaker.hpp>

#include <cmath>

namespace systems::leal::campello_widgets
{
    namespace line_breaking
    {
        namespace
        {
            bool in(char32_t c, char32_t lo, char32_t hi) noexcept { return c >= lo && c <= hi; }
        }

        bool isIdeographic(char32_t c) noexcept
        {
            return in(c, 0x2E80, 0x2FDF)     // CJK radicals, Kangxi
                || in(c, 0x3000, 0x303F)     // CJK symbols and punctuation
                || in(c, 0x3040, 0x30FF)     // hiragana, katakana
                || in(c, 0x3100, 0x312F)     // bopomofo
                || in(c, 0x3190, 0x31FF)     // kanbun ... katakana extensions
                || in(c, 0x3400, 0x4DBF)     // extension A
                || in(c, 0x4E00, 0x9FFF)     // unified ideographs
                || in(c, 0xF900, 0xFAFF)     // compatibility ideographs
                || in(c, 0xFF00, 0xFFEF)     // half- and fullwidth forms
                || in(c, 0x20000, 0x3FFFF);  // extensions B and on
        }

        bool noBreakBefore(char32_t c) noexcept
        {
            switch (c)
            {
                case U'、': case U'。': case U'，': case U'．': case U'・': case U'：': case U'；':
                case U'？': case U'！': case U'ー': case U'」': case U'』': case U'）': case U'］':
                case U'｝': case U'〕': case U'〉': case U'》': case U'】': case U'〙': case U'〗':
                case U'〟': case U'’': case U'”': case U'ゝ': case U'ゞ': case U'ヽ': case U'ヾ':
                case U'々': case U'ぁ': case U'ぃ': case U'ぅ': case U'ぇ': case U'ぉ': case U'っ':
                case U'ゃ': case U'ゅ': case U'ょ': case U'ゎ': case U'ァ': case U'ィ': case U'ゥ':
                case U'ェ': case U'ォ': case U'ッ': case U'ャ': case U'ュ': case U'ョ': case U'ヮ':
                case U'ヵ': case U'ヶ': case U'…': case U'‥':
                case U')': case U']': case U'}': case U',': case U'.': case U'!': case U'?':
                case U':': case U';': case U'%':
                    return true;
                default:
                    return joinsPrevious(c);
            }
        }

        bool noBreakAfter(char32_t c) noexcept
        {
            switch (c)
            {
                case U'「': case U'『': case U'（': case U'［': case U'｛': case U'〔': case U'〈':
                case U'《': case U'【': case U'〘': case U'〖': case U'〝': case U'‘': case U'“':
                case U'(': case U'[': case U'{':
                    return true;
                default:
                    return joinsNext(c);
            }
        }

        bool joinsPrevious(char32_t c) noexcept
        {
            return in(c, 0x0300, 0x036F)     // combining diacritics
                || in(c, 0x0483, 0x0489)     // Cyrillic
                || in(c, 0x0591, 0x05BD) || c == 0x05BF || in(c, 0x05C1, 0x05C2) || in(c, 0x05C4, 0x05C7)   // Hebrew
                || in(c, 0x0610, 0x061A) || in(c, 0x064B, 0x065F) || c == 0x0670
                || in(c, 0x06D6, 0x06DC) || in(c, 0x06DF, 0x06E4) || in(c, 0x06E7, 0x06E8) || in(c, 0x06EA, 0x06ED)  // Arabic
                || in(c, 0x0900, 0x0903) || in(c, 0x093A, 0x094F) || in(c, 0x0951, 0x0957) || in(c, 0x0962, 0x0963)  // Devanagari
                || in(c, 0x0981, 0x0983) || c == 0x09BC || in(c, 0x09BE, 0x09CD) || c == 0x09D7 || in(c, 0x09E2, 0x09E3)  // Bengali
                || in(c, 0x0A01, 0x0A03) || in(c, 0x0A3C, 0x0A51) || in(c, 0x0A70, 0x0A71) || c == 0x0A75   // Gurmukhi
                || in(c, 0x0A81, 0x0A83) || in(c, 0x0ABC, 0x0ACD) || in(c, 0x0AE2, 0x0AE3)                  // Gujarati
                || in(c, 0x0B01, 0x0B03) || in(c, 0x0B3C, 0x0B57) || in(c, 0x0B62, 0x0B63)                  // Oriya
                || c == 0x0B82 || in(c, 0x0BBE, 0x0BCD) || c == 0x0BD7                                      // Tamil
                || in(c, 0x0C00, 0x0C04) || in(c, 0x0C3E, 0x0C56) || in(c, 0x0C62, 0x0C63)                  // Telugu
                || in(c, 0x0C81, 0x0C83) || in(c, 0x0CBC, 0x0CD6) || in(c, 0x0CE2, 0x0CE3)                  // Kannada
                || in(c, 0x0D00, 0x0D03) || in(c, 0x0D3B, 0x0D57) || in(c, 0x0D62, 0x0D63)                  // Malayalam
                || in(c, 0x0D81, 0x0D83) || in(c, 0x0DCA, 0x0DDF) || in(c, 0x0DF2, 0x0DF3)                  // Sinhala
                || c == 0x0E31 || in(c, 0x0E34, 0x0E3A) || in(c, 0x0E47, 0x0E4E)                            // Thai
                || c == 0x0EB1 || in(c, 0x0EB4, 0x0EBC) || in(c, 0x0EC8, 0x0ECE)                            // Lao
                || in(c, 0x0F18, 0x0F19) || in(c, 0x0F71, 0x0F84) || in(c, 0x0F8D, 0x0FBC)                  // Tibetan
                || in(c, 0x102B, 0x103E) || in(c, 0x1056, 0x1059)                                           // Myanmar
                || in(c, 0x1160, 0x11FF)                                                                    // Hangul jamo vowels and finals
                || in(c, 0x17B4, 0x17D3) || c == 0x17DD                                                     // Khmer
                || in(c, 0x1AB0, 0x1AFF) || in(c, 0x1DC0, 0x1DFF)                                           // combining extensions
                || c == 0x200C || c == 0x200D                                                               // ZWNJ, ZWJ
                || in(c, 0x20D0, 0x20FF)                                                                    // combining for symbols
                || in(c, 0x302A, 0x302F) || in(c, 0x3099, 0x309A)                                           // ideographic tone, kana voicing
                || in(c, 0xFE00, 0xFE0F) || in(c, 0xFE20, 0xFE2F)                                           // variation selectors, half marks
                || in(c, 0x1F3FB, 0x1F3FF)                                                                  // emoji skin tones
                || in(c, 0xE0020, 0xE007F)                                                                  // tag characters (flags)
                || in(c, 0xE0100, 0xE01EF);                                                                 // variation selectors supplement
        }

        bool joinsNext(char32_t c) noexcept
        {
            switch (c)
            {
                case 0x094D: case 0x09CD: case 0x0A4D: case 0x0ACD: case 0x0B4D: case 0x0BCD:
                case 0x0C4D: case 0x0CCD: case 0x0D4D: case 0x0DCA: case 0x1039: case 0x17D2:   // viramas
                case 0x200D:                                                                     // zero-width joiner
                    return true;
                default:
                    return in(c, 0x0E40, 0x0E44) || in(c, 0x0EC0, 0x0EC4);   // Thai and Lao leading vowels
            }
        }
    } // namespace line_breaking

    namespace
    {
        using namespace line_breaking;

        struct CodePoint
        {
            char32_t    c;
            std::size_t at;    // byte offset
            std::size_t len;   // bytes
        };

        std::vector<CodePoint> decode(std::string_view s)
        {
            std::vector<CodePoint> out;
            out.reserve(s.size());
            std::size_t i = 0;
            while (i < s.size())
            {
                const auto b = static_cast<unsigned char>(s[i]);
                std::size_t n = b < 0x80 ? 1 : (b >> 5) == 0x6 ? 2 : (b >> 4) == 0xE ? 3 : (b >> 3) == 0x1E ? 4 : 1;
                if (i + n > s.size()) n = 1;
                char32_t c = n == 1 ? b : n == 2 ? (b & 0x1F) : n == 3 ? (b & 0x0F) : (b & 0x07);
                for (std::size_t k = 1; k < n; ++k)
                {
                    const auto cb = static_cast<unsigned char>(s[i + k]);
                    if ((cb & 0xC0) != 0x80) { n = 1; c = b; break; }
                    c = (c << 6) | (cb & 0x3F);
                }
                out.push_back({c, i, n});
                i += n;
            }
            return out;
        }

        bool isSpace(char32_t c) noexcept
        {
            // Not the no-break space (U+00A0): it holds words together.
            return c == U' ' || c == U'\t' || c == U'\r' || c == 0x3000;
        }

        /// Cuts a piece that fits no line into lines, where it fills them.
        void cutLong(std::string_view piece, float max_width,
                     const std::function<float(std::string_view)>& measure, std::vector<std::string>& lines,
                     std::string& tail)
        {
            const auto cps = decode(piece);
            std::size_t start = 0;   // byte offset of the current line's start
            std::size_t last_ok = 0; // the latest allowed cut (byte offset) past start
            for (std::size_t k = 0; k < cps.size(); ++k)
            {
                const std::size_t end = cps[k].at + cps[k].len;
                const bool cut_after = k + 1 == cps.size() ||
                                       (!joinsPrevious(cps[k + 1].c) && !joinsNext(cps[k].c));
                if (!cut_after) continue;
                if (measure(piece.substr(start, end - start)) <= max_width || last_ok == start)
                {
                    last_ok = end;   // fits (or nothing smaller can stand alone)
                    continue;
                }
                lines.emplace_back(piece.substr(start, last_ok - start));
                start   = last_ok;
                last_ok = end;   // a cluster wider than the line still takes one alone
            }
            tail = std::string(piece.substr(start));
        }

        void breakParagraph(std::string_view text, float max_width,
                            const std::function<float(std::string_view)>& measure, std::vector<std::string>& lines)
        {
            const auto cps = decode(text);

            // Pieces between break opportunities; `spaced`: a space came before it.
            struct Piece { std::string_view text; bool spaced; };
            std::vector<Piece> pieces;
            std::size_t k = 0;
            while (k < cps.size())
            {
                bool spaced = false;
                while (k < cps.size() && isSpace(cps[k].c)) { spaced = true; ++k; }
                if (k >= cps.size()) break;
                const std::size_t from = cps[k].at;
                std::size_t j = k + 1;
                for (; j < cps.size(); ++j)
                {
                    if (isSpace(cps[j].c)) break;
                    const char32_t a = cps[j - 1].c, b = cps[j].c;
                    if ((isIdeographic(a) || isIdeographic(b)) && !noBreakBefore(b) && !noBreakAfter(a)) break;
                }
                const std::size_t to = j < cps.size() ? cps[j].at : text.size();
                pieces.push_back({text.substr(from, to - from), spaced});
                k = j;
            }

            std::string line;
            for (const auto& p : pieces)
            {
                if (line.empty())
                {
                    if (measure(p.text) <= max_width) { line = std::string(p.text); continue; }
                    cutLong(p.text, max_width, measure, lines, line);
                    continue;
                }
                std::string candidate = line;
                if (p.spaced) candidate += ' ';
                candidate += p.text;
                if (measure(candidate) <= max_width) { line = std::move(candidate); continue; }
                lines.push_back(std::move(line));
                line.clear();
                if (measure(p.text) <= max_width) line = std::string(p.text);
                else cutLong(p.text, max_width, measure, lines, line);
            }
            lines.push_back(std::move(line));
        }
    } // namespace

    std::vector<std::string> breakLines(std::string_view text, float max_width,
                                        const std::function<float(std::string_view)>& measure)
    {
        std::vector<std::string> lines;
        const bool wrap = std::isfinite(max_width) && max_width > 0.0f;
        std::size_t start = 0;
        while (true)
        {
            const std::size_t nl = text.find('\n', start);
            const std::string_view para = text.substr(start, nl == std::string_view::npos ? std::string_view::npos : nl - start);
            if (wrap) breakParagraph(para, max_width, measure, lines);
            else      lines.emplace_back(para);
            if (nl == std::string_view::npos) break;
            start = nl + 1;
        }
        if (lines.empty()) lines.emplace_back();
        return lines;
    }

} // namespace systems::leal::campello_widgets
