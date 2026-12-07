// CoreText: the text system on macOS and iOS (TextSystem::instance()), and
// the styled strings the Metal backend rasterizes.

#import "core_text.hpp"

#include "../ui/font_registry_internal.hpp"
#include "../ui/text_system_platform.hpp"

#import <CoreGraphics/CoreGraphics.h>

#include <map>
#include <mutex>
#include <string>

namespace systems::leal::campello_widgets::detail
{
    namespace
    {
        // A registered face's font descriptor, made once per face.
        CTFontDescriptorRef registeredDescriptor(const FontFace& face)
        {
            static std::mutex mutex;
            static std::map<std::uint64_t, CTFontDescriptorRef> descriptors;
            std::lock_guard<std::mutex> lock(mutex);
            if (auto it = descriptors.find(face.id); it != descriptors.end()) return it->second;
            CTFontDescriptorRef descriptor = nullptr;
            CFDataRef data = CFDataCreate(nullptr, face.data->data(), static_cast<CFIndex>(face.data->size()));
            if (data)
            {
                if (CFArrayRef all = CTFontManagerCreateFontDescriptorsFromData(data))
                {
                    if (static_cast<CFIndex>(face.index) < CFArrayGetCount(all))
                    {
                        descriptor = static_cast<CTFontDescriptorRef>(CFArrayGetValueAtIndex(all, face.index));
                        CFRetain(descriptor);
                    }
                    CFRelease(all);
                }
                CFRelease(data);
            }
            descriptors[face.id] = descriptor;
            return descriptor;
        }

        CTFontRef createFont(const TextStyle& style, CGFloat size)
        {
            CTFontRef base = nullptr;
            // A registered family: its face for the weight and slant (bold
            // without a bold face is synthesized when drawn: coreTextString).
            const auto registered = matchRegisteredFace(style);
            if (registered)
            {
                if (CTFontDescriptorRef descriptor = registeredDescriptor(*registered->face))
                    base = CTFontCreateWithFontDescriptor(descriptor, size, nullptr);
            }
            if (!base && !style.font_family.empty())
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
            if (traits != 0 && !registered)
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
            // The registered face too: a family registered after its first
            // use isn't stuck with the installed (or default) font.
            const auto registered = matchRegisteredFace(style);
            std::string key = registered ? "#" + std::to_string(registered->face->id) + '|' : std::string();
            key += style.font_family;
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
                    registeredLineMetrics(span.style, span.style.font_size, ascent, descent, leading);
                    return {static_cast<float>(width), static_cast<float>(ascent), static_cast<float>(descent),
                            static_cast<float>(leading)};
                }
            }

            TextMetrics fontMetrics(const TextStyle& style) override
            {
                const CGFloat size = style.font_size > 0 ? style.font_size : 14.0f;
                CGFloat ascent = 0, descent = 0, leading = 0;
                if (registeredLineMetrics(style, size, ascent, descent, leading))
                    return {0.0f, static_cast<float>(ascent), static_cast<float>(descent), static_cast<float>(leading)};
                CTFontRef font = coreTextFont(style, size);
                if (!font) return {};
                return {0.0f, static_cast<float>(CTFontGetAscent(font)), static_cast<float>(CTFontGetDescent(font)),
                        static_cast<float>(CTFontGetLeading(font))};
            }
        };
    }

    bool registeredLineMetrics(const TextStyle& style, CGFloat size, CGFloat& ascent, CGFloat& descent,
                               CGFloat& leading)
    {
        const auto registered = matchRegisteredFace(style);
        if (!registered) return false;
        const float s = static_cast<float>(size > 0 ? size : 14.0);
        ascent  = registered->face->ascent(s);
        descent = registered->face->descent(s);
        leading = registered->face->leading(s);
        return true;
    }

    CTFontRef coreTextFont(const TextStyle& style, CGFloat size, CGFloat scale)
    {
        static std::mutex mutex;
        std::lock_guard<std::mutex> lock(mutex);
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
        // Synthetic bold (a registered family without a bold face): stroke
        // and fill, the stroke syntheticBoldWidth() wide. CoreText's stroke
        // width is a percentage of the point size; negative fills too.
        if (const auto registered = matchRegisteredFace(span.style); registered && registered->synthetic_bold)
        {
            const CGFloat percent = syntheticBoldWidth(1.0f) * 100.0;
            attributes[(__bridge NSString*)kCTStrokeWidthAttributeName] = @(-percent);
            if (with_color)
                attributes[(__bridge NSString*)kCTStrokeColorAttributeName] =
                    attributes[(__bridge NSString*)kCTForegroundColorAttributeName];
        }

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
