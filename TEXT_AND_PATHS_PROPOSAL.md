# Proposal: paragraphs on the canvas, path metrics, blur on every draw

Status: **accepted** (2026-12-04), in progress. Decisions from review:

1. **Flutter's API and names** (`ParagraphBuilder`, `Paragraph`,
   `drawParagraph`, `computeMetrics`).
2. **A `TextSystem` split out of the draw backends**;
   `IDrawBackend::measureText()` stays as a forwarder.
3. **`RenderParagraph` moves onto `Paragraph` in this work.**
4. **Order 1, 2, 3**, macOS first, each released when done.

**Implemented: item 1 on macOS and iOS** (v0.24.0); **item 2** (v0.25.0); **item 3** (v0.26.0): blur on every shape and text shadows; a blurred text without shadows, and shader with blur, remain open.
`Paragraph`, `ParagraphBuilder`, `Canvas::drawParagraph`, `TextSystem`
(CoreText), the new `TextStyle` fields (decorations drawn by `Paragraph`;
letter and word spacing and font features rasterized by CoreText), and
`RenderParagraph` on `Paragraph`. Also fixed on the way: text was drawn with
the font of its physical size (San Francisco's narrower display cut on 2×
screens) though measured at its logical size; `TextSpan::raster_scale` now
keeps the logical size's font, scaled. Other platforms: `TODO.md`.
Shadows wait for item 3. `RenderText` still measures on its own.

Requested by campello_fui (fantasy user interfaces for film and TV), whose
screens are drawn with `Canvas` alone, not widgets: a headless core turns
each frame into a display list that the preview, the set outputs, Syphon
and offline renders all paint the same way. Compared with Flutter's
`dart:ui` canvas, three things are missing. Each is general: any
`CustomPainter`, chart, game HUD or editor needs them.

| # | Item | Flutter | Size |
|---|------|---------|------|
| 1 | `Paragraph`: text laid out, measured and drawn on the canvas, without widgets | `ParagraphBuilder`, `Paragraph`, `Canvas.drawParagraph`, `TextPainter` | L |
| 2 | Path metrics: length, sub-paths, position and tangent along a path | `Path.computeMetrics()`, `PathMetric` | S |
| 3 | Blur on every draw (paths, lines, arcs, points, text) and text shadows | `Paint.maskFilter`, `TextStyle.shadows` | M |

1 is the largest and most needed; it builds on what each platform already
does for text. 2 is independent and small. 3 reuses the existing offscreen
blur pass. Platform order as in earlier proposals: **macOS** (Metal +
CoreText) verified first; **Linux** (FreeType + HarfBuzz) and the **web**
(Canvas2D) built here; **Windows** (GDI) and **Android** (JNI) on those
machines.

---

## 1. `Paragraph`

### Today

- `Canvas::drawText(span, origin)` draws one `TextSpan` (one style) with its
  top-left at `origin`. No width, no alignment, no wrapping, no metrics.
- Measuring lives in the draw backends: `IDrawBackend::measureText(span)`
  (CoreText on Metal, GDI on Direct3D, `ITextRasterizer::measure` —
  FreeType + HarfBuzz or Android's Canvas — on Vulkan, Canvas2D
  `measureText` on the web). Outside a backend it is a guess
  (`0.6 × font_size` per byte). It is reached through
  `RenderObject::activeBackend()`, a global set only while a `Renderer`
  lays out, so nothing outside widget layout can measure text reliably.
- `RenderParagraph` (RichText) collects styled runs, breaks lines word by
  word with that measuring, and supports `TextAlign` left / right / centre
  (justify is "not yet implemented"), `max_lines` and soft wrap. Its line
  breaking is private; `RenderText` and `RenderTextField` each measure on
  their own.
- `TextStyle` has colour, size, family, weight, italic (and
  `tight_vertical_bounds`): no letter or word spacing, line height,
  shadows, decorations or font features.

### Proposal

Flutter's model and names, so the API is familiar and can be checked
against Flutter in the fidelity tests:

```cpp
// inc/campello_widgets/ui/paragraph.hpp
struct ParagraphStyle
{
    TextAlign                  text_align = TextAlign::start;
    TextDirection              text_direction = TextDirection::ltr;
    std::optional<std::size_t> max_lines;
    std::string                ellipsis;       ///< e.g. "…"; with max_lines or a single line
    std::optional<float>       height;         ///< line height, multiple of font size
    TextStyle                  default_style;  ///< for text added without pushStyle()
};

class ParagraphBuilder
{
public:
    explicit ParagraphBuilder(ParagraphStyle style);
    void pushStyle(const TextStyle& style);
    void pop();
    void addText(std::string_view utf8);
    Paragraph build();
};

struct LineMetrics
{
    std::size_t start = 0, end = 0;  ///< byte range in the paragraph's text
    bool  hard_break = false;
    float ascent = 0, descent = 0, height = 0, width = 0, left = 0, baseline = 0;
};

class Paragraph
{
public:
    /// Breaks lines to `width` (infinity: no wrapping) and positions them.
    /// Needs no renderer, window or GPU.
    void layout(float width);

    float width() const;               ///< the width laid out to
    float height() const;
    float longestLine() const;
    float minIntrinsicWidth() const;   ///< the widest word
    float maxIntrinsicWidth() const;   ///< no wrapping
    float alphabeticBaseline() const;
    bool  didExceedMaxLines() const;
    std::vector<LineMetrics> computeLineMetrics() const;

    /// Boxes covering a range (selection, highlight, picking).
    std::vector<Rect> getBoxesForRange(std::size_t start, std::size_t end) const;
    /// The byte offset nearest a point (caret placement).
    std::size_t getPositionForOffset(Offset point) const;
};

// Canvas
void drawParagraph(const Paragraph& paragraph, Offset origin);
```

`TextStyle` gains the fields FUIs and dashboards use most:

```cpp
float letter_spacing = 0.0f;            // logical px between glyphs
float word_spacing   = 0.0f;
std::optional<float> height;            // line height multiple
std::vector<FontFeature> font_features; // {"tnum", 1}: tabular figures, ...
std::vector<Shadow> shadows;            // item 3
TextDecoration decoration = none;       // underline / overline / line-through
Color decoration_color; float decoration_thickness = 1.0f;
```

`TextDirection`, `FontFeature`, `Shadow` and `TextDecoration` are new
types (Flutter's names). `TextDirection::rtl` only mirrors alignment
(`start` / `end`) for now; bidirectional text is out of scope.

### How

- **A text system that doesn't need a renderer.** Split measuring out of
  the draw backends into one per-platform object,
  `TextSystem::instance()`, available from startup (and in tests). It
  shapes one styled run and returns its advance width, ascent, descent and
  the advance of each grapheme (for line breaking, boxes and positions):
  CoreText `CTLine` on Apple, GDI `GetTextExtentExPointW` on Windows,
  HarfBuzz on Linux, `Paint.getTextWidths` on Android, Canvas2D
  `measureText` on the web. The existing `ITextRasterizer::measure` and
  `measureText()` overrides move there; the backends keep rasterizing.
  `IDrawBackend::measureText()` stays, forwarding, so nothing else breaks.
- **Layout is shared C++.** `Paragraph::layout()` breaks lines at spaces
  and explicit newlines (UAX #14 line breaking later; very long words break
  between graphemes), applies alignment, line height, `max_lines` and the
  ellipsis, all from the text system's run measurements. One
  implementation for every platform, tested universally with a fake text
  system.
- **Drawing reuses what exists.** `drawParagraph` records one `drawText`
  per run at its laid-out position: the rasterizers, text-texture cache and
  canvas-scale handling stay as they are. New style fields reach the
  rasterizers through `TextSpan`: letter spacing (`kCTKernAttributeName`;
  HarfBuzz advances; `Paint.setLetterSpacing`; Canvas2D `letterSpacing`;
  GDI `SetTextCharacterExtra`) and font features (`kCTFontFeatureSettingsAttribute`;
  HarfBuzz features; `Paint.setFontFeatureSettings`; CSS
  `font-feature-settings`; GDI has none: ignored there, documented).
- **`RenderParagraph` and `RenderText` move onto `Paragraph`** in a second
  step, as in Flutter: one line breaker for the widgets and the canvas,
  and `TextAlign::justify` done once.

### Determinism

Measurements come from the platform's font system, so the same text can
lay out differently on two operating systems or font versions (as in
Flutter). Within one machine, layout is a pure function of text, style
and width: same inputs, same lines. Apps that need identical output across
machines (renders made on a farm) ship their fonts; registering font files
with the text system is a later item (Flutter's `FontLoader`).

---

## 2. Path metrics

```cpp
// inc/campello_widgets/ui/path_metrics.hpp
struct Tangent { Offset position; Offset vector; float angle; };

class PathMetric
{
public:
    float length() const;
    bool  isClosed() const;
    int   contourIndex() const;
    /// The part of this contour between two distances along it.
    Path  extractPath(float start, float end, bool start_with_move_to = true) const;
    std::optional<Tangent> getTangentForOffset(float distance) const;
};

/// One metric per contour (Flutter: path.computeMetrics()).
std::vector<PathMetric> computeMetrics(const Path& path, bool force_closed = false);
```

Built on the existing flattening (`src/gpu/path_tessellation`), at a
tolerance fine enough that lengths match Flutter's to well under a pixel
for ordinary sizes. Cubic and quadratic segments are kept as curves in
`extractPath` (split with de Casteljau), not returned as polylines.
*As built (v0.25.0):* segments are measured analytically (Simpson's rule
on each curve's derivative) rather than through the tessellator, so lengths
don't depend on a flattening tolerance; `Tangent::angle()` is a method; and
`dashPath()` was added. Building it found two bugs, fixed in the same
release: `Canvas::rotate()` turned the wrong way and `Path::transform()`
dropped translations.

What it enables: strokes that draw themselves on, dashed and dotted lines
(as Flutter apps do, with `extractPath` in a loop), markers that travel
along a route, text or ticks placed along an arc.

---

## 3. Blur on every draw, text shadows

`Paint::mask_blur_sigma` (Flutter's `MaskFilter.blur(normal, sigma)`)
works on `drawRect`, `drawCircle`, `drawOval` and `drawRRect` only. It
uses an offscreen capture of the shape and the existing Gaussian blur
pass. Proposal: the same for `drawPath`, `drawLine`, `drawArc`,
`drawPoints`, `drawDRRect` and text (`drawText` / `drawParagraph`, with the
paint's blur, or per `TextStyle::shadows` entry:
`Shadow{color, offset, blur_sigma}` drawn under the text, as Flutter
does). Glow, the signature FUI look, is a blurred copy under a sharp one.
Combining `shader` and blur on one draw is also defined (blur after
shading), where today it is undefined.

Cost is one capture-and-blur pass per blurred draw, as today; caching a
blurred text texture with the text-texture cache keeps static glowing
labels cheap.

---

## What campello_fui does with it

- Its core stays headless (no campello_widgets): it gets a small text
  layout interface, implemented in the app with `Paragraph` and in core
  tests with a deterministic stand-in. Text layers gain alignment, a box
  width (wrapping), max lines with ellipsis, letter spacing, line height,
  tabular figures and glow; the editor's hit testing and selection use the
  laid-out boxes.
- Path metrics: line and path layers that draw on (trim start/end),
  dashes, and things moving along paths.
- Blur: glow on any layer.

## Tests

- **Universal, no GPU:** `Paragraph` layout with a fake text system
  (fixed advances): wrapping, alignment, `max_lines` and ellipsis, line
  height, hard breaks, very long words, boxes and positions, intrinsic
  widths. Path metrics: lengths of lines, rectangles, circles (2πr), cubic
  curves against a fine reference; `extractPath` pieces add up to the
  whole; tangents.
- **Integration (real fonts):** the macOS text system's widths match
  `CTLine`'s; a laid-out paragraph drawn and read back
  (`WidgetTester::renderToImage`) has its lines where `computeLineMetrics`
  says; letter spacing and tabular figures change widths as expected;
  blurred paths and text spread beyond their sharp edges.
- **Flutter fidelity:** the existing goldens framework renders the same
  paragraphs and paths in Flutter; line breaks and metrics are compared.

## Out of scope (later)

- Font registration from files (`FontLoader`), variable fonts.
- Bidirectional text, UAX #14 line breaking, hyphenation.
- `TextAlign::justify` on the canvas before `RenderParagraph` moves onto
  `Paragraph`.
- Inline placeholders (widgets inside a paragraph).
- `ImageShader` (texture fills).

## Questions for review

1. **Flutter's API and names** (`ParagraphBuilder`, `Paragraph`,
   `drawParagraph`, `computeMetrics`), rather than a design of our own?
   Recommended.
2. **A `TextSystem` split out of the draw backends**, so text can be
   measured with no renderer (tests, headless tools, before the first
   frame)? Recommended; `IDrawBackend::measureText()` stays as a forwarder.
3. **`RenderParagraph` / `RenderText` move onto `Paragraph`** as a second
   step in this work (one line breaker), or later?
4. **Order:** 1 (macOS first), then 2, then 3; each released when done
   (minor versions), as with displays?
