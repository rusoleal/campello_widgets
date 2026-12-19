#include <campello_widgets/ui/canvas.hpp>
#include <campello_widgets/ui/paragraph.hpp>
#include <campello_widgets/ui/pixel_image.hpp>
#include <campello_gpu/texture.hpp>
#include <vector_math/vector4.hpp>

#include "ui/nine_patch_geometry.hpp"
#include "ui/blend_colors.hpp"
#include "ui/vertices_geometry.hpp"

#include <algorithm>
#include <optional>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <type_traits>

namespace systems::leal::campello_widgets
{
    namespace vm = systems::leal::vector_math;

    // Helper for rotation matrix
    static Matrix4 rotationMatrix(float radians)
    {
        float c = std::cos(radians);
        float s = std::sin(radians);
        // Row-major (vector_math): x' = c x - s y, y' = s x + c y. Positive
        // angles turn clockwise on screen (y down), as Flutter's
        // Canvas.rotate and RenderTransform::rotation().
        Matrix4 m = Matrix4::identity();
        m.data[0] = c;  m.data[1] = -s;
        m.data[4] = s;  m.data[5] = c;
        return m;
    }

    // Builds the affine matrix an RSTransform represents (see its own doc
    // comment for the formula) -- used by drawAtlas() only. Kept separate
    // from rotationMatrix() above: this is RSTransform's own fixed
    // mathematical definition (matching Flutter's), not a decomposition
    // into a rotation-then-scale pair, so it doesn't reuse that helper.
    static Matrix4 rsTransformMatrix(const RSTransform& t)
    {
        Matrix4 m = Matrix4::identity();
        m.data[0] = t.scos; m.data[1] = -t.ssin; m.data[3] = t.tx;
        m.data[4] = t.ssin; m.data[5] =  t.scos; m.data[7] = t.ty;
        return m;
    }

    // Helper for scale matrix
    static Matrix4 scaleMatrix(float sx, float sy)
    {
        Matrix4 m = Matrix4::identity();
        m.data[0] = sx;
        m.data[5] = sy;
        return m;
    }

    // Helper for skew matrix
    // Matches Flutter/Skia: x' = x + sx*y, y' = y + sy*x.
    // Matrix4 is row-major with column-vector convention, so row 0 affects x'
    // and row 1 affects y'.
    static Matrix4 skewMatrix(float sx, float sy)
    {
        Matrix4 m = Matrix4::identity();
        m.data[1] = sx;  // Horizontal skew (x' += sx * y)
        m.data[4] = sy;  // Vertical skew (y' += sy * x)
        return m;
    }

    // Resolves `invert_colors` (color -> 1-color), `color_filter`, and
    // per-canvas opacity into `p.color` once, on the CPU, when a draw
    // command is recorded. Correct for these solid-color fills/strokes:
    // both operations commute with rasterization the same way inverting a
    // flat color does, so this needs no backend/shader changes at all --
    // see Paint::invert_colors's/Paint::color_filter's doc comments for
    // their (deliberate) scope boundaries: neither applies to
    // drawImage()/drawTintedImage() (per-pixel texture content) or
    // saveLayer()'s Paint (the layer's contents aren't a single color: the
    // renderer maps a matrix filter over them on the GPU).
    static void resolvePaint(Paint& p, float opacity)
    {
        if (p.invert_colors)
        {
            p.color = Color::fromRGBA(1.0f - p.color.r, 1.0f - p.color.g, 1.0f - p.color.b, p.color.a);
            p.invert_colors = false;
        }
        if (p.color_filter)
        {
            p.color = p.color_filter->kind == ColorFilterKind::matrix
                ? p.color_filter->applyMatrix(p.color)
                : blendColors(p.color_filter->color, p.color, p.color_filter->blend_mode);
            p.color_filter.reset();
        }
        if (opacity < 1.0f)
            p.color.a *= opacity;
    }

    // Shifts a Shader's own anchor Offset(s) (LinearGradient's begin/end,
    // RadialGradient/SweepGradient's center) by (dx, dy) -- used below to
    // keep Paint::shader's coordinates anchored to a shape's *unstroked*
    // bounds even when the shader-mask capture region itself is grown to
    // avoid clipping a stroke's outer edge. A no-op copy when both are 0.
    static Shader shiftShaderOrigin(const Shader& shader, float dx, float dy)
    {
        if (dx == 0.0f && dy == 0.0f)
            return shader;
        return std::visit([&](auto s) -> Shader {
            using S = std::decay_t<decltype(s)>;
            if constexpr (std::is_same_v<S, LinearGradient>)
            {
                s.begin.x += dx; s.begin.y += dy;
                s.end.x   += dx; s.end.y   += dy;
            }
            else if constexpr (std::is_same_v<S, std::shared_ptr<FragmentShader>>)
            {
                // Positions are relative to the area drawn; nothing to move.
            }
            else // RadialGradient, SweepGradient -- both have `center`.
            {
                s.center.x += dx; s.center.y += dy;
            }
            return s;
        }, shader);
    }

    // If `paint.shader` is set, wraps `draw_mask_shape` (a call back into
    // one of Canvas's own drawXxx() methods, with a plain white mask Paint)
    // in a beginShaderMask()/endShaderMask() scope so the shape paints with
    // the shader instead of a solid color -- the same "opaque white shape,
    // modulate-blend by the gradient" technique BoxDecoration's own gradient
    // fill/border use (see render_decorated_box.cpp): drawing fully-opaque
    // white and multiplying (`modulate`) by the gradient's own premultiplied
    // output reproduces the gradient's color exactly, masked to the shape's
    // (antialiased) coverage.
    //
    // `bounds` is the shape's own tight/fill bounding box -- see
    // Paint::shader's doc comment for why the shader's coordinates are
    // relative to it. When `paint.style == PaintStyle::stroke`, the actual
    // painted pixels extend `stroke_width / 2` past `bounds`; the capture
    // region is grown by that amount so the stroke's outer half isn't
    // clipped at its edge, with the shader's own coordinates shifted by the
    // same amount so they stay anchored to `bounds`, not the grown capture
    // region (mirroring the *effect* of render_decorated_box.cpp's gradient
    // border inset, but by growing the capture instead of shrinking the
    // geometry, since these coordinates are user-authored here, not
    // auto-resolved from a widget's own size).
    //
    // Returns true if a shader was present and handled -- the caller must
    // not also record its own normal draw command in that case.
    template <typename DrawMaskFn>
    static bool paintWithShaderIfPresent(
        Canvas& canvas, const Rect& bounds, const Paint& paint, DrawMaskFn&& draw_mask_shape)
    {
        if (!paint.shader.has_value())
            return false;

        const float inset = (paint.style == PaintStyle::stroke) ? paint.stroke_width * 0.5f : 0.0f;
        const Rect capture_bounds = Rect::fromLTWH(
            bounds.x - inset, bounds.y - inset,
            bounds.width + 2.0f * inset, bounds.height + 2.0f * inset);
        const Shader shifted = shiftShaderOrigin(*paint.shader, inset, inset);

        Paint mask = paint;
        mask.shader.reset();
        mask.color = Color::fromRGBA(1.0f, 1.0f, 1.0f, paint.color.a);

        canvas.beginShaderMask(capture_bounds, shifted, BlendMode::modulate);
        draw_mask_shape(mask);
        canvas.endShaderMask();
        return true;
    }

    Canvas::Canvas(float viewport_width, float viewport_height)
        : current_transform_(Matrix4::identity())
        , current_clip_(Rect::fromLTWH(0.0f, 0.0f, viewport_width, viewport_height))
    {
    }

    // ------------------------------------------------------------------
    // Draw primitives
    // ------------------------------------------------------------------

    void Canvas::drawRect(const Rect& rect, const Paint& paint)
    {
        if (paintWithShaderIfPresent(*this, rect, paint,
                [&](const Paint& mask) { drawRect(rect, mask); }))
            return;

        Paint p = paint;
        resolvePaint(p, current_opacity_);
        commands_.push_back(DrawRectCmd{rect, p});
    }

    void Canvas::drawParagraph(const Paragraph& paragraph, const Offset& origin)
    {
        paragraph.paint(*this, origin);
    }

    void Canvas::drawText(const TextSpan& span, const Offset& origin)
    {
        // Shadows first, under the text: copies in the shadow's colour,
        // moved and blurred. The recorded spans carry no shadows, so the
        // renderer's text cache shares one texture per look.
        if (!span.style.shadows.empty())
        {
            for (const Shadow& shadow : span.style.shadows)
            {
                TextSpan s = span;
                s.style.shadows.clear();
                s.style.color = shadow.color;
                s.style.color.a *= current_opacity_;
                if (s.style.decoration_color) s.style.decoration_color = s.style.color;
                commands_.push_back(DrawTextCmd{std::move(s),
                                                Offset{origin.x + shadow.offset.x, origin.y + shadow.offset.y},
                                                shadow.blurSigma()});
            }
            TextSpan s = span;
            s.style.shadows.clear();
            s.style.color.a *= current_opacity_;
            commands_.push_back(DrawTextCmd{std::move(s), origin});
            return;
        }
        if (current_opacity_ >= 1.0f)
        {
            commands_.push_back(DrawTextCmd{span, origin});
        }
        else
        {
            TextSpan s = span;
            s.style.color.a *= current_opacity_;
            commands_.push_back(DrawTextCmd{s, origin});
        }
    }

    void Canvas::drawImage(
        std::shared_ptr<campello_gpu::Texture> texture,
        const Rect& src_rect,
        const Rect& dst_rect,
        FilterQuality filter_quality)
    {
        commands_.push_back(DrawImageCmd{std::move(texture), src_rect, dst_rect, current_opacity_, filter_quality});
    }

    void Canvas::drawPixelImage(
        std::shared_ptr<const PixelImage> image,
        const Rect& src_rect,
        const Rect& dst_rect,
        FilterQuality filter_quality)
    {
        if (!image) return;
        DrawImageCmd cmd{nullptr, src_rect, dst_rect, current_opacity_, filter_quality};
        cmd.pixels = std::move(image);
        commands_.push_back(std::move(cmd));
    }

    void Canvas::drawImageNine(
        std::shared_ptr<campello_gpu::Texture> texture,
        const Rect& center,
        const Rect& dst_rect,
        FilterQuality filter_quality)
    {
        if (!texture) return;

        const float img_w = static_cast<float>(texture->getWidth());
        const float img_h = static_cast<float>(texture->getHeight());

        for (const auto& patch : computeNinePatchGeometry(img_w, img_h, center, dst_rect))
            drawImage(texture, patch.src, patch.dst, filter_quality);
    }

    void Canvas::drawAtlas(
        std::shared_ptr<campello_gpu::Texture> atlas,
        const std::vector<RSTransform>& transforms,
        const std::vector<Rect>& rects,
        FilterQuality filter_quality)
    {
        if (!atlas || transforms.size() != rects.size()) return;

        const float img_w = static_cast<float>(atlas->getWidth());
        const float img_h = static_cast<float>(atlas->getHeight());
        if (img_w <= 0.0f || img_h <= 0.0f) return;

        for (size_t i = 0; i < transforms.size(); ++i)
        {
            const Rect& r = rects[i];
            const Rect src = Rect::fromLTWH(
                r.x / img_w, r.y / img_h, r.width / img_w, r.height / img_h);

            save();
            transform(rsTransformMatrix(transforms[i]));
            drawImage(atlas, src, Rect::fromLTWH(0, 0, r.width, r.height), filter_quality);
            restore();
        }
    }

    void Canvas::drawTintedImage(
        std::shared_ptr<campello_gpu::Texture> texture,
        const Rect& src_rect,
        const Rect& dst_rect,
        const Color& tint,
        FilterQuality filter_quality)
    {
        commands_.push_back(DrawTintedImageCmd{std::move(texture), src_rect, dst_rect, tint, current_opacity_, filter_quality});
    }

    // ------------------------------------------------------------------
    // New drawing methods for Flutter Canvas API compatibility
    // ------------------------------------------------------------------

    void Canvas::drawCircle(const Offset& center, float radius, const Paint& paint)
    {
        const Rect bounds{center.x - radius, center.y - radius, radius * 2.0f, radius * 2.0f};
        if (paintWithShaderIfPresent(*this, bounds, paint,
                [&](const Paint& mask) { drawCircle(center, radius, mask); }))
            return;

        Paint p = paint;
        resolvePaint(p, current_opacity_);
        commands_.push_back(DrawCircleCmd{center, radius, p});
    }

    void Canvas::drawOval(const Rect& rect, const Paint& paint)
    {
        if (paintWithShaderIfPresent(*this, rect, paint,
                [&](const Paint& mask) { drawOval(rect, mask); }))
            return;

        Paint p = paint;
        resolvePaint(p, current_opacity_);
        commands_.push_back(DrawOvalCmd{rect, p});
    }

    void Canvas::drawArc(const Rect& rect, float start_angle, float sweep_angle,
                         bool use_center, const Paint& paint)
    {
        if (paintWithShaderIfPresent(*this, rect, paint,
                [&](const Paint& mask) { drawArc(rect, start_angle, sweep_angle, use_center, mask); }))
            return;

        Paint p = paint;
        resolvePaint(p, current_opacity_);
        commands_.push_back(DrawArcCmd{rect, start_angle, sweep_angle, use_center, p});
    }

    void Canvas::drawLine(const Offset& p1, const Offset& p2, const Paint& paint)
    {
        if (paint.shader.has_value())
        {
            // A line is always effectively "stroked" width-wise regardless
            // of paint.style (there's no fill concept for a zero-area
            // segment) -- force the stroke-width capture inset unconditionally
            // by routing through PaintStyle::stroke, rather than relying on
            // paintWithShaderIfPresent()'s paint.style check.
            const Rect bounds = Rect::fromLTRB(
                std::min(p1.x, p2.x), std::min(p1.y, p2.y),
                std::max(p1.x, p2.x), std::max(p1.y, p2.y));
            Paint stroke_paint = paint;
            stroke_paint.style = PaintStyle::stroke;
            if (paintWithShaderIfPresent(*this, bounds, stroke_paint,
                    [&](const Paint& mask) { drawLine(p1, p2, mask); }))
                return;
        }

        Paint p = paint;
        resolvePaint(p, current_opacity_);
        commands_.push_back(DrawLineCmd{p1, p2, p});
    }

    void Canvas::drawRRect(const RRect& rrect, const Paint& paint)
    {
        if (paintWithShaderIfPresent(*this, rrect.rect, paint,
                [&](const Paint& mask) { drawRRect(rrect, mask); }))
            return;

        Paint p = paint;
        resolvePaint(p, current_opacity_);
        commands_.push_back(DrawRRectCmd{rrect, p});
    }

    void Canvas::drawDRRect(const RRect& outer, const RRect& inner, const Paint& paint)
    {
        // The area between the two: one even-odd path, so the middle is a
        // real hole whatever is behind it (Flutter's drawDRRect fills; a
        // stroke paint strokes both outlines).
        Path ring;
        ring.addRRect(outer);
        ring.addRRect(inner);
        ring.setFillType(Path::FillType::evenOdd);
        drawPath(ring, paint);
    }

    void Canvas::drawPath(const Path& path, const Paint& paint)
    {
        if (paintWithShaderIfPresent(*this, path.getBounds(), paint,
                [&](const Paint& mask) { drawPath(path, mask); }))
            return;

        Paint p = paint;
        resolvePaint(p, current_opacity_);
        commands_.push_back(DrawPathCmd{path, p});
    }

    void Canvas::drawPoints(PointMode mode, const std::vector<Offset>& points, const Paint& paint)
    {
        Paint p = paint;
        resolvePaint(p, current_opacity_);
        commands_.push_back(DrawPointsCmd{mode, points, p});
    }

    void Canvas::drawVertices(const Vertices& vertices, BlendMode blend_mode, const Paint& paint)
    {
        if (vertices.positions.empty()) return;

        float min_x = vertices.positions[0].x, max_x = min_x;
        float min_y = vertices.positions[0].y, max_y = min_y;
        for (const auto& p : vertices.positions)
        {
            min_x = std::min(min_x, p.x); max_x = std::max(max_x, p.x);
            min_y = std::min(min_y, p.y); max_y = std::max(max_y, p.y);
        }
        const Rect bounds = Rect::fromLTRB(min_x, min_y, max_x, max_y);

        if (paintWithShaderIfPresent(*this, bounds, paint,
                [&](const Paint& mask) { drawVertices(vertices, blend_mode, mask); }))
            return;

        Paint p = paint;
        resolvePaint(p, current_opacity_);

        auto built = buildTriangleListVertices(vertices, p.color, blend_mode);
        if (built.indices.empty()) return;
        commands_.push_back(DrawVerticesCmd{std::move(built.vertices), std::move(built.indices), p.blend_mode});
    }

    void Canvas::drawShadow(const Path& path, const Color& color, float elevation,
                            bool transparent_occluder)
    {
        commands_.push_back(DrawShadowCmd{path, color, elevation, transparent_occluder});
    }

    void Canvas::drawPaint(const Paint& paint)
    {
        // drawRect() itself resolves opacity/invert_colors -- applying
        // opacity here too would double-count it (color.a *= opacity twice).
        drawRect(current_clip_, paint);
    }

    void Canvas::drawColor(const Color& color, BlendMode blend_mode)
    {
        Paint p;
        p.color = color;
        p.blend_mode = blend_mode;
        drawRect(current_clip_, p);
    }

    // ------------------------------------------------------------------
    // State management
    // ------------------------------------------------------------------

    void Canvas::save()
    {
        save_stack_.push_back({current_transform_, current_clip_, current_opacity_, 0, 0, false});
    }

    void Canvas::saveLayer(const Rect& bounds, const Paint& paint)
    {
        // Start a new compositing layer
        save();

        // Mark the most recent save entry as a layer so restore() emits the
        // matching SaveLayerEndCmd.
        if (!save_stack_.empty()) {
            save_stack_.back().is_layer = true;
        }

        // The bounds are local; the clip is in device pixels. Bring the clip
        // into local space when the transform is a scale and a translation
        // (row-major: translation in [3]/[7]); otherwise keep the bounds.
        const auto& m = current_transform_.data;
        const bool axis_aligned = m[1] == 0.0f && m[4] == 0.0f && m[0] != 0.0f && m[5] != 0.0f &&
                                  m[12] == 0.0f && m[13] == 0.0f && m[14] == 0.0f && m[15] == 1.0f;
        std::optional<Rect> local_clip;
        if (axis_aligned)
        {
            const float x0 = (current_clip_.left()  - m[3]) / m[0];
            const float x1 = (current_clip_.right() - m[3]) / m[0];
            const float y0 = (current_clip_.top()    - m[7]) / m[5];
            const float y1 = (current_clip_.bottom() - m[7]) / m[5];
            local_clip = Rect::fromLTRB(std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1));
        }
        Rect layer_bounds = bounds;
        if (local_clip)
            layer_bounds = bounds.isEmpty() ? *local_clip : bounds.intersection(*local_clip);
        else if (bounds.isEmpty())
            layer_bounds = current_clip_;

        const bool cut = bounds.isEmpty() || !(layer_bounds == bounds);
        commands_.push_back(SaveLayerCmd{layer_bounds, paint, cut});
    }

    void Canvas::saveLayerWarped(const Rect& bounds, const std::array<Offset, 4>& corners, const Paint& paint)
    {
        save();
        if (!save_stack_.empty())
            save_stack_.back().is_layer = true;
        // The content isn't where it lands, so the clip doesn't cut the
        // bounds: the composite is clipped instead, where it's drawn.
        SaveLayerCmd cmd{bounds, paint, false};
        cmd.warp = corners;
        commands_.push_back(std::move(cmd));
    }

    void Canvas::restore()
    {
        assert(!save_stack_.empty() && "restore() without matching save()");

        const SaveEntry& entry = save_stack_.back();

        for (int i = 0; i < entry.pushed_transforms; ++i)
            commands_.push_back(PopTransformCmd{});

        for (int i = 0; i < entry.pushed_clips; ++i)
            commands_.push_back(PopClipRectCmd{});

        current_transform_ = entry.transform;
        current_clip_      = entry.clip;
        current_opacity_   = entry.opacity;

        // Emit the layer end marker after popping the layer's local state so
        // the Renderer composites the offscreen layer on top of the restored
        // content.
        if (entry.is_layer)
            commands_.push_back(SaveLayerEndCmd{});

        save_stack_.pop_back();
    }

    void Canvas::restoreToCount(int count)
    {
        int current = getSaveCount();
        while (current > count && !save_stack_.empty()) {
            restore();
            current--;
        }
    }

    int Canvas::getSaveCount() const
    {
        // Start at 1 for the initial state
        return 1 + static_cast<int>(save_stack_.size());
    }

    void Canvas::setOpacity(float factor) noexcept
    {
        current_opacity_ *= factor;
    }

    // ------------------------------------------------------------------
    // Transform
    // ------------------------------------------------------------------

    void Canvas::translate(float dx, float dy)
    {
        transform(Matrix4::translate({dx, dy, 0.0f}));
    }

    void Canvas::rotate(float radians)
    {
        transform(rotationMatrix(radians));
    }

    void Canvas::scale(float sx, float sy)
    {
        transform(scaleMatrix(sx, sy));
    }

    void Canvas::skew(float sx, float sy)
    {
        transform(skewMatrix(sx, sy));
    }

    void Canvas::transform(const Matrix4& matrix)
    {
        commands_.push_back(PushTransformCmd{matrix});
        current_transform_ = current_transform_ * matrix;

        if (!save_stack_.empty())
            ++save_stack_.back().pushed_transforms;
    }

    // ------------------------------------------------------------------
    // Clip
    // ------------------------------------------------------------------

    namespace
    {
        // Clip rects are specified in the caller's *local* space (the same
        // space as the `offset` it was derived from), but current_clip_ is
        // tracked in absolute space. Ancestors that scroll their content
        // (ListView, SingleChildScrollView, ...) apply that scroll purely
        // via canvas.translate() — current_transform_ — without touching
        // `offset` itself, so any descendant that establishes its own clip
        // from a raw offset-derived rect must transform it through
        // current_transform_ first, or it ends up intersecting a
        // pre-scroll rect against a post-scroll ambient clip. Corners are
        // transformed individually (not just two opposite ones) and
        // min/maxed into an AABB so rotation/skew don't produce an
        // inverted or wrong-sized box.
        Rect transformRectAABB(const Rect& rect, const Matrix4& m)
        {
            const vm::Vector4<float> corners[4] = {
                m * vm::Vector4<float>(rect.left(),  rect.top(),    0.0f, 1.0f),
                m * vm::Vector4<float>(rect.right(), rect.top(),    0.0f, 1.0f),
                m * vm::Vector4<float>(rect.left(),  rect.bottom(), 0.0f, 1.0f),
                m * vm::Vector4<float>(rect.right(), rect.bottom(), 0.0f, 1.0f),
            };
            float minx = corners[0].x(), maxx = corners[0].x();
            float miny = corners[0].y(), maxy = corners[0].y();
            for (int i = 1; i < 4; ++i)
            {
                minx = std::min(minx, corners[i].x());
                maxx = std::max(maxx, corners[i].x());
                miny = std::min(miny, corners[i].y());
                maxy = std::max(maxy, corners[i].y());
            }
            return Rect::fromLTRB(minx, miny, maxx, maxy);
        }
    }

    void Canvas::clipRect(const Rect& rect)
    {
        const Rect asked   = transformRectAABB(rect, current_transform_);
        const Rect clipped = current_clip_.intersection(asked);
        commands_.push_back(PushClipRectCmd{clipped, asked});
        current_clip_ = clipped;

        if (!save_stack_.empty())
            ++save_stack_.back().pushed_clips;
    }

    void Canvas::clipRRect(const RRect& rrect)
    {
        // For now, clip to the bounding rect
        // Full implementation would need GPU stencil buffer or shader-based clipping
        const Rect clipped = current_clip_.intersection(transformRectAABB(rrect.rect, current_transform_));
        commands_.push_back(PushClipRRectCmd{rrect});
        current_clip_ = clipped;

        if (!save_stack_.empty())
            ++save_stack_.back().pushed_clips;
    }

    void Canvas::clipOval(const Rect& rect)
    {
        const Rect clipped = current_clip_.intersection(transformRectAABB(rect, current_transform_));
        commands_.push_back(PushClipOvalCmd{rect});
        current_clip_ = clipped;

        if (!save_stack_.empty())
            ++save_stack_.back().pushed_clips;
    }

    void Canvas::clipPath(const Path& path)
    {
        // For now, clip to the path bounds
        // Full implementation would need GPU stencil buffer
        const Rect bounds = path.getBounds();
        const Rect clipped = current_clip_.intersection(bounds);
        commands_.push_back(PushClipPathCmd{path});
        current_clip_ = clipped;

        if (!save_stack_.empty())
            ++save_stack_.back().pushed_clips;
    }

    Rect Canvas::getLocalClipBounds() const noexcept
    {
        // current_clip_ is tracked in absolute/destination space (see the
        // comment on transformRectAABB above), so mapping it back to the
        // caller's local space is the inverse of the same operation.
        return transformRectAABB(current_clip_, current_transform_.inverted());
    }

    // ------------------------------------------------------------------
    // BackdropFilter scope
    // ------------------------------------------------------------------

    void Canvas::beginBackdropFilter(const Rect& bounds, const ImageFilter& filter)
    {
        commands_.push_back(DrawBackdropFilterBeginCmd{bounds, filter});
    }

    void Canvas::endBackdropFilter()
    {
        commands_.push_back(DrawBackdropFilterEndCmd{});
    }

    // ------------------------------------------------------------------
    // ShaderMask scope
    // ------------------------------------------------------------------

    void Canvas::beginShaderMask(
        const Rect&   bounds,
        const Shader& shader,
        BlendMode     blend_mode)
    {
        commands_.push_back(DrawShaderMaskBeginCmd{bounds, shader, blend_mode});
    }

    void Canvas::endShaderMask()
    {
        commands_.push_back(DrawShaderMaskEndCmd{});
    }

} // namespace systems::leal::campello_widgets
