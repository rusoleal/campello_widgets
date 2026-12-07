// Private (Objective-C++): CoreText for the text system (core_text.mm) and
// the Metal backend's text rasterizing, so both shape text the same way.
#pragma once

#include <campello_widgets/ui/text_span.hpp>

#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>

namespace systems::leal::campello_widgets::detail
{
    /// The style's font at `size` points (bold, italic, font features),
    /// its glyphs scaled by `scale`: the optical size stays `size`'s.
    /// Cached; the caller does not release it.
    CTFontRef coreTextFont(const TextStyle& style, CGFloat size, CGFloat scale = 1.0);

    /// `span` as CoreText draws it (see TextSpan::raster_scale): font,
    /// letter and word spacing, and its colour when `with_color`.
    NSAttributedString* coreTextString(const TextSpan& span, bool with_color);

    /// A registered font's line metrics (its hhea, at `size`), the same on
    /// every platform; false when the style's family isn't registered.
    bool registeredLineMetrics(const TextStyle& style, CGFloat size, CGFloat& ascent, CGFloat& descent,
                               CGFloat& leading);
}
