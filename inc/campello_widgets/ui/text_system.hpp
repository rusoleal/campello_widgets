#pragma once

#include <campello_widgets/ui/text_span.hpp>

#include <memory>

namespace systems::leal::campello_widgets
{
    /**
     * @brief How big a run of text is, as `Canvas::drawText()` draws it.
     *
     * Logical pixels. `drawText(span, origin)` puts the baseline at
     * `origin.y + baseline()`.
     */
    struct TextMetrics
    {
        float width   = 0.0f;  ///< advance width, trailing spaces and letter spacing included
        float ascent  = 0.0f;  ///< above the baseline
        float descent = 0.0f;  ///< below the baseline (positive)
        float leading = 0.0f;  ///< the font's line gap, above the ascent

        float baseline() const noexcept { return ascent + leading; }
        float height() const noexcept { return ascent + descent + leading; }

        bool operator==(const TextMetrics&) const noexcept = default;
    };

    /**
     * @brief The platform's font system: measures runs of text without a
     * renderer, window or GPU.
     *
     * Paragraph lays text out with it; the draw backends' `measureText()`
     * agree with it. One instance per process, `TextSystem::instance()`:
     * CoreText on macOS and iOS. Elsewhere, until done there, it asks the
     * active draw backend while one is laying out and estimates otherwise.
     */
    class TextSystem
    {
    public:
        virtual ~TextSystem() = default;

        /** @brief Measures one run of text in one style. */
        virtual TextMetrics measure(const TextSpan& span) = 0;

        /** @brief The style's font metrics, with zero width (an empty line's). */
        virtual TextMetrics fontMetrics(const TextStyle& style);

        /** @brief The platform's text system (or the one set for testing). */
        static TextSystem& instance();

        /** @brief Replaces instance() (tests); nullptr restores the platform's. */
        static void setForTesting(std::shared_ptr<TextSystem> text_system);
    };

    /**
     * @brief A deterministic text system for tests: every code point
     * advances `advance × font_size` (plus letter and word spacing), ascent
     * is `ascent × font_size`, descent `descent × font_size`, no leading.
     */
    class FixedTextSystem : public TextSystem
    {
    public:
        explicit FixedTextSystem(float advance = 0.5f, float ascent = 0.9f, float descent = 0.3f)
            : advance_(advance), ascent_(ascent), descent_(descent) {}

        TextMetrics measure(const TextSpan& span) override;

        int calls = 0;  ///< measure() calls, to check caching

    private:
        float advance_, ascent_, descent_;
    };
}
