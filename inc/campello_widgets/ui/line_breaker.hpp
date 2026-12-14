#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace systems::leal::campello_widgets
{
    /**
     * @brief Splits text into lines that fit `max_width` (what `Text` uses).
     *
     * - A newline always ends a line.
     * - Lines break at spaces (dropped at the break), and between Chinese and
     *   Japanese characters, which have no spaces, except where that would
     *   start a line with closing punctuation or a small kana (、。」ー っ) or
     *   end one with an opening bracket (「（).
     * - Text with no break opportunity wider than the line (a long word, or
     *   Thai, Lao, Khmer or Burmese, which have no spaces and need a
     *   dictionary to break properly) is cut where it fills the line, but
     *   never before a combining mark (accents, vowel signs, Arabic marks,
     *   variation selectors, emoji modifiers), after a virama or a
     *   zero-width joiner, or after a Thai or Lao leading vowel.
     *
     * With an infinite or non-positive `max_width` only newlines break.
     * `measure` returns a piece of text's width. Never returns an empty list.
     */
    std::vector<std::string> breakLines(std::string_view                                text,
                                        float                                           max_width,
                                        const std::function<float(std::string_view)>&   measure);

    namespace line_breaking
    {
        /** @brief Chinese and Japanese: a line may break before or after these (except as below). */
        bool isIdeographic(char32_t c) noexcept;
        /** @brief Closing punctuation and small kana: never at a line's start. */
        bool noBreakBefore(char32_t c) noexcept;
        /** @brief Opening brackets and quotes: never at a line's end. */
        bool noBreakAfter(char32_t c) noexcept;
        /** @brief Marks that join the character before them: never cut before them. */
        bool joinsPrevious(char32_t c) noexcept;
        /** @brief Viramas, the zero-width joiner and Thai/Lao leading vowels: never cut after them. */
        bool joinsNext(char32_t c) noexcept;
    } // namespace line_breaking

} // namespace systems::leal::campello_widgets
