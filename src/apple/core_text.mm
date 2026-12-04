// CoreText: the text system on macOS and iOS (TextSystem::instance()), and
// the styled strings the Metal backend rasterizes.

#import "core_text.hpp"

#include "../ui/text_system_platform.hpp"

#import <CoreGraphics/CoreGraphics.h>

#include <map>
#include <string>

namespace systems::leal::campello_widgets::detail
{
    namespace
    {
        CTFontRef createFont(const TextStyle& style, CGFloat size)
        {
            CTFontRef base = nullptr;
            if (!style.font_family.empty())
            {
                NSString* family = [NSString stringWithUTF8String:style.font_family.c_str()];
                if (family) base = CTFontCreateWithName((__bridge CFStringRef)family, size, nullptr);
            }
            // No family: the OS UI font (San Francisco), as UIFont.systemFont does.
            if (!base) base = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, size, nullptr);
            if (!base) return nullptr;

            CTFontSymbolicTraits traits = 0;
            if (style.font_weight == FontWeight::bold) traits |= kCTFontBoldTrait;
            if (style.italic) traits |= kCTFontItalicTrait;
            if (traits != 0)
            {
                // A family with no bold/italic face keeps its regular one.
                if (CTFontRef styled = CTFontCreateCopyWithSymbolicTraits(base, size, nullptr, traits, traits))
                {
                    CFRelease(base);
                    base = styled;
                }
            }

            if (!style.font_features.empty())
            {
                NSMutableArray* settings = [NSMutableArray array];
                for (const auto& f : style.font_features)
                {
                    if (f.tag.size() != 4) continue;
                    [settings addObject:@{
                        (__bridge NSString*)kCTFontOpenTypeFeatureTag: [NSString stringWithUTF8String:f.tag.c_str()],
                        (__bridge NSString*)kCTFontOpenTypeFeatureValue: @(f.value),
                    }];
                }
                NSDictionary* attributes = @{(__bridge NSString*)kCTFontFeatureSettingsAttribute: settings};
                CTFontDescriptorRef descriptor =
                    CTFontDescriptorCreateWithAttributes((__bridge CFDictionaryRef)attributes);
                if (CTFontRef featured = CTFontCreateCopyWithAttributes(base, size, nullptr, descriptor))
                {
                    CFRelease(base);
                    base = featured;
                }
                CFRelease(descriptor);
            }
            return base;
        }

        std::string fontKey(const TextStyle& style, CGFloat size, CGFloat scale)
        {
            std::string key = style.font_family;
            key += '|' + std::to_string(size) + 'x' + std::to_string(scale) + '|' + std::to_string(static_cast<int>(style.font_weight)) +
                   (style.italic ? "i" : "");
            for (const auto& f : style.font_features) key += '|' + f.tag + '=' + std::to_string(f.value);
            return key;
        }

        bool isSpace(unichar c) { return c == ' ' || c == 0x00A0 || c == 0x3000; }

        class CoreTextSystem final : public TextSystem
        {
        public:
            TextMetrics measure(const TextSpan& span) override
            {
                if (span.text.empty()) return fontMetrics(span.style);
                @autoreleasepool
                {
                    NSAttributedString* string = coreTextString(span, false);
                    if (!string) return fontMetrics(span.style);
                    CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)string);
                    CGFloat ascent = 0, descent = 0, leading = 0;
                    // CTLine, not a framesetter: trailing spaces count.
                    const double width = CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
                    CFRelease(line);
                    return {static_cast<float>(width), static_cast<float>(ascent), static_cast<float>(descent),
                            static_cast<float>(leading)};
                }
            }

            TextMetrics fontMetrics(const TextStyle& style) override
            {
                CTFontRef font = coreTextFont(style, style.font_size > 0 ? style.font_size : 14.0f);
                if (!font) return {};
                return {0.0f, static_cast<float>(CTFontGetAscent(font)), static_cast<float>(CTFontGetDescent(font)),
                        static_cast<float>(CTFontGetLeading(font))};
            }
        };
    }

    CTFontRef coreTextFont(const TextStyle& style, CGFloat size, CGFloat scale)
    {
        static std::map<std::string, CTFontRef> cache;
        const std::string key = fontKey(style, size, scale);
        if (auto it = cache.find(key); it != cache.end()) return it->second;
        if (cache.size() > 512)
        {
            for (auto& [k, font] : cache)
                if (font) CFRelease(font);
            cache.clear();
        }
        CTFontRef font = createFont(style, size);
        if (font && scale != 1.0)
        {
            const CGAffineTransform matrix = CGAffineTransformMakeScale(scale, scale);
            CTFontRef scaled = CTFontCreateCopyWithAttributes(font, size, &matrix, nullptr);
            CFRelease(font);
            font = scaled;
        }
        cache[key] = font;
        return font;
    }

    NSAttributedString* coreTextString(const TextSpan& span, bool with_color)
    {
        NSString* text = [NSString stringWithUTF8String:span.text.c_str()];
        if (!text || text.length == 0) return nil;
        const CGFloat scale = span.raster_scale > 0 ? span.raster_scale : 1.0;
        const CGFloat size = (span.style.font_size > 0 ? span.style.font_size : 14.0f) / scale;
        CTFontRef font = coreTextFont(span.style, size, scale);
        if (!font) return nil;

        NSMutableDictionary* attributes = [NSMutableDictionary dictionary];
        attributes[(__bridge NSString*)kCTFontAttributeName] = (__bridge id)font;
        if (with_color)
        {
            const Color& c = span.style.color;
            CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
            const CGFloat components[] = {c.r, c.g, c.b, c.a};
            CGColorRef color = CGColorCreate(rgb, components);
            CGColorSpaceRelease(rgb);
            attributes[(__bridge NSString*)kCTForegroundColorAttributeName] = (__bridge id)color;
            CGColorRelease(color);
        }
        // Spacing is in the span's (already scaled) units, not the font's.
        const CGFloat letter = span.style.letter_spacing;
        if (letter != 0) attributes[(__bridge NSString*)kCTKernAttributeName] = @(letter);

        NSMutableAttributedString* string = [[NSMutableAttributedString alloc] initWithString:text
                                                                                   attributes:attributes];
        const CGFloat word = span.style.word_spacing;
        if (word != 0)
        {
            NSNumber* kern = @(letter + word);
            for (NSUInteger i = 0; i < text.length; ++i)
                if (isSpace([text characterAtIndex:i]))
                    [string addAttribute:(__bridge NSString*)kCTKernAttributeName value:kern range:NSMakeRange(i, 1)];
        }
        return string;
    }

    TextSystem& platformTextSystem()
    {
        static CoreTextSystem system;
        return system;
    }
}
