#pragma once

#include <campello_widgets/ui/picture_layer.hpp>
#include <campello_widgets/ui/offset.hpp>
#include <campello_widgets/ui/size.hpp>
#include <campello_widgets/ui/paint_context.hpp>
#include <atomic>
#include <cstdint>
#include <functional>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Positions a cached `PictureLayer`, replaying it when clean.
     *
     * Successor to `PaintCache`: a strict, provably-safe superset. Every
     * path `PaintCache` handled is unchanged (dirty/no-cache/constraints
     * change forces a full re-record; identity replay skips straight to
     * `appendRecorded()`) — the one new path is a *cheap reposition*: when
     * only the on-screen offset changed and the cached picture contains no
     * absolute-baked geometry (`PictureLayer::hasUnsafeGeometry()`), the
     * cached commands are replayed under an additional delta
     * `Canvas::translate()` instead of being re-recorded from scratch. This
     * is safe because ordinary draw-command geometry is transform-deferred —
     * `Renderer::flushDrawList()` composes `PushTransformCmd`s
     * multiplicatively into the ambient transform before applying it to
     * vertices — so wrapping unchanged, transform-safe content in one more
     * translate reproduces exactly what a fresh recording at the new offset
     * would have produced. When the picture contains unsafe geometry (a
     * clip, backdrop filter, or shader mask — all of which bake absolute,
     * non-transform-deferred bounds/rects), this falls back to a full
     * re-record at the new offset, identical to `PaintCache`'s behavior.
     *
     * The clip around the content can change too: what was recorded partly
     * outside it (sliding in from the screen's edge, say) was cut by it. So
     * a replay at another offset, or under another clip, cuts each plain
     * clip rect again from the rect asked for (`PushClipRectCmd::asked`); a
     * picture with a compositing layer that was cut records afresh.
     *
     * The opacity around the content is baked into its commands as they
     * are recorded (`Canvas::setOpacity()`), so under another opacity the
     * content records afresh, wherever it is.
     *
     * A picture containing a backdrop filter is never replayed at all —
     * not even an identity replay at an unchanged offset — see
     * `PictureLayer::hasBackdropFilter()`'s doc comment for why: its
     * `noteBackdropFilter()` side effect must fire every frame this
     * content is visible, or the Renderer's backdrop-capture pass silently
     * stops updating and the blur goes stale.
     */
    class OffsetLayer
    {
    public:
        /**
         * @brief Evicts any GPU replay-cache entries keyed by this layer's
         * own address — see `Renderer::evictReplayCacheEntries()`'s doc for
         * why this matters (stale-address-reuse cache collisions when a
         * virtualized list/grid recycles same-sized cells during scroll).
         */
        ~OffsetLayer();

        /**
         * @brief Attempts to replay the cache. Returns true if it did (the
         * caller must not record anything else this frame); false if the
         * cache is missing, dirty, or the offset changed and the picture
         * contains unsafe geometry — the caller must call `record()`.
         *
         * `size` is the caller's own on-screen size, used only to report
         * dirty regions (via `Renderer::noteDirtyRegion()`) when the cheap
         * delta-translate reposition path fires: content visibly changed
         * at both the old and new screen position even though nothing was
         * marked `needs_paint_` — see `Renderer::noteDirtyRegion()`'s doc.
         *
         * `own_dirty` and `descendant_dirty` are deliberately separate, not
         * OR'd by the caller into one flag, even though both force the same
         * real-record fallback: only `own_dirty` — this object's *own*
         * `needs_paint_` — means *this* boundary's own footprint might have
         * genuinely different pixels, so only it triggers a `noteDirty()`
         * report of `offset`/`size`. `descendant_dirty` (from
         * `needsDescendantPaint()`) means a *nested* boundary further down
         * needs a real repaint; that nested boundary (or, if it's an
         * ordinary non-boundary node, `RenderObject::paint()`'s own
         * `was_dirty` check) already reports its own precise bounds
         * separately once the re-record reaches it. Folding
         * `descendant_dirty` into the same `noteDirty()` report as
         * `own_dirty` would additionally mark *this entire boundary's*
         * bounds dirty on every such frame — found in practice with a
         * `SingleChildScrollView` whose only actually-changing content was
         * one small animating child: the whole scroll viewport registered
         * as dirty every frame, which spuriously defeated `BackdropFilter`'s
         * dirty-region capture-skip gating (see `anyRegionDirty()`'s doc)
         * for any unrelated `BackdropFilter` sharing that viewport, forcing
         * its full capture-and-blur pass every frame regardless of how far
         * away on screen the two actually were.
         */
        bool maybeReplay(PaintContext& context, const Offset& offset,
                         const Size& size, bool own_dirty, bool descendant_dirty = false);

        /**
         * @brief Records fresh content at `offset` by invoking
         * `paintContent`, then remembers the offset it was recorded at.
         */
        void record(PaintContext& context, const Offset& offset,
                    const std::function<void()>& paintContent);

        /**
         * @brief This OffsetLayer instance's own construction-order counter
         * — unique for the lifetime of the process, never reused even if a
         * later, unrelated OffsetLayer is allocated at the same address
         * (e.g. a virtualized `ListView` unmounting a scrolled-out item's
         * RenderObject and mounting a new one that happens to land in the
         * same freed memory). Carried on `CacheReplayBeginCmd` alongside
         * `this` so `Renderer`'s clip-shape/shader-mask/shadow GPU caches
         * — keyed by this pair, not the raw address alone — can never
         * mistake a fresh occupant of a reused address for the previous
         * one and replay its stale cached content.
         */
        uint64_t incarnationId() const noexcept { return incarnation_id_; }

    private:
        PictureLayer picture_;
        Offset       recorded_offset_{};
        Rect         recorded_clip_{};   ///< the clip around it as it was recorded
        float        recorded_opacity_ = 1.0f;   ///< the opacity around it as it was recorded
        bool         has_recorded_ = false;

        static inline std::atomic<uint64_t> next_incarnation_id_{1};
        uint64_t incarnation_id_ = next_incarnation_id_.fetch_add(1, std::memory_order_relaxed);
    };

} // namespace systems::leal::campello_widgets
