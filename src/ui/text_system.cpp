#include "font_registry_internal.hpp"
#include <campello_widgets/ui/text_system.hpp>
#include <campello_widgets/ui/draw_backend.hpp>
#include <campello_widgets/ui/render_object.hpp>

#include "text_system_platform.hpp"

namespace systems::leal::campello_widgets
{
    namespace
    {
        std::shared_ptr<TextSystem>& testing()
        {
            static std::shared_ptr<TextSystem> t;
            return t;
        }
    }

    TextMetrics TextSystem::fontMetrics(const TextStyle& style)
    {
        TextMetrics m = measure(TextSpan{" ", style});
        m.width = 0.0f;
        return m;
    }

    TextSystem& TextSystem::instance()
    {
        if (auto& t = testing()) return *t;
        return detail::platformTextSystem();
    }

    void TextSystem::setForTesting(std::shared_ptr<TextSystem> text_system)
    {
        testing() = std::move(text_system);
    }

    TextMetrics FixedTextSystem::measure(const TextSpan& span)
    {
        ++calls;
        const float size = span.style.font_size;
        float width = 0.0f;
        for (unsigned char c : span.text)
        {
            if ((c & 0xC0) == 0x80) continue;  // UTF-8 continuation byte
            width += advance_ * size + span.style.letter_spacing;
            if (c == ' ') width += span.style.word_spacing;
        }
        return {width, ascent_ * size, descent_ * size, 0.0f};
    }

    namespace detail
    {
        /// Until a platform has its own: the active draw backend while a
        /// renderer lays out, an estimate otherwise.
        class BackendTextSystem final : public TextSystem
        {
        public:
            TextMetrics measure(const TextSpan& span) override
            {
                const float size = span.style.font_size;
                if (IDrawBackend* backend = RenderObject::activeBackend())
                {
                    const Size s = backend->measureText(span);
                    float extra = 0.0f;
                    for (unsigned char c : span.text)
                    {
                        if ((c & 0xC0) == 0x80) continue;
                        extra += span.style.letter_spacing + (c == ' ' ? span.style.word_spacing : 0.0f);
                    }
                    // A registered font: its own line metrics, as every
                    // platform's rasterizer places its baseline.
                    if (const auto registered = matchRegisteredFace(span.style))
                    {
                        const auto& f = *registered->face;
                        return {s.width + extra, f.ascent(size), f.descent(size), f.leading(size)};
                    }
                    const float h = s.height > 0.0f ? s.height : size * 1.2f;
                    return {s.width + extra, h * 0.8f, h * 0.2f, 0.0f};
                }
                FixedTextSystem estimate(0.6f, 0.96f, 0.24f);
                return estimate.measure(span);
            }
        };

#if !defined(__APPLE__)
        TextSystem& platformTextSystem()
        {
            static BackendTextSystem system;
            return system;
        }
#endif
    }
}
