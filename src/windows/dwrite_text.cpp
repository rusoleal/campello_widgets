#include "windows/dwrite_text.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwrite_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

using Microsoft::WRL::ComPtr;

namespace systems::leal::campello_widgets::detail
{
    namespace
    {
        /// A registered face as DirectWrite knows it: a collection holding
        /// just that face, and the family name and properties that pick it.
        struct DWriteFace
        {
            ComPtr<IDWriteFontCollection1> collection;
            std::wstring                   family;
            DWRITE_FONT_WEIGHT             weight  = DWRITE_FONT_WEIGHT_NORMAL;
            DWRITE_FONT_STYLE              style   = DWRITE_FONT_STYLE_NORMAL;
            DWRITE_FONT_STRETCH            stretch = DWRITE_FONT_STRETCH_NORMAL;
            bool                           ok      = false;
        };

        class DWrite
        {
        public:
            static DWrite& instance()
            {
                static DWrite d;
                return d;
            }

            std::mutex mutex;

            /// Nullptr if DirectWrite can't use this face (a failure is kept).
            const DWriteFace* face(const FontFace& f)
            {
                auto [it, inserted] = faces_.try_emplace(f.id);
                DWriteFace& out = it->second;
                if (!inserted) return out.ok ? &out : nullptr;
                if (!factory_ || !loader_ || !f.data || f.data->empty()) return nullptr;

                // The bytes are copied (no owner), so the face outlives nothing.
                ComPtr<IDWriteFontFile> file;
                if (FAILED(loader_->CreateInMemoryFontFileReference(
                        factory_.Get(), f.data->data(), static_cast<UINT32>(f.data->size()), nullptr, &file)))
                    return nullptr;
                ComPtr<IDWriteFontFaceReference> ref;
                if (FAILED(factory_->CreateFontFaceReference(file.Get(), f.index, DWRITE_FONT_SIMULATIONS_NONE, &ref)))
                    return nullptr;
                ComPtr<IDWriteFontSetBuilder1> builder;
                ComPtr<IDWriteFontSet>         set;
                if (FAILED(factory_->CreateFontSetBuilder(&builder)) ||
                    FAILED(builder->AddFontFaceReference(ref.Get())) ||
                    FAILED(builder->CreateFontSet(&set)) ||
                    FAILED(factory_->CreateFontCollectionFromFontSet(set.Get(), &out.collection)))
                    return nullptr;

                // Its name and properties as DirectWrite read them, so the
                // text format picks this face and synthesizes nothing.
                ComPtr<IDWriteFontFamily1>     family;
                ComPtr<IDWriteLocalizedStrings> names;
                ComPtr<IDWriteFont>             font;
                UINT32                          length = 0;
                if (out.collection->GetFontFamilyCount() == 0 ||
                    FAILED(out.collection->GetFontFamily(0, &family)) ||
                    FAILED(family->GetFamilyNames(&names)) ||
                    FAILED(names->GetStringLength(0, &length)) ||
                    FAILED(family->GetFont(0, &font)))
                    return nullptr;
                out.family.resize(length + 1);
                if (FAILED(names->GetString(0, out.family.data(), length + 1))) return nullptr;
                out.family.resize(length);
                out.weight  = font->GetWeight();
                out.style   = font->GetStyle();
                out.stretch = font->GetStretch();
                out.ok      = true;
                return &out;
            }

            /// One unwrapped line of `text`, letter spacing after every character.
            ComPtr<IDWriteTextLayout> layout(const DWriteFace& f, const std::wstring& text, float size,
                                             float letter_spacing)
            {
                ComPtr<IDWriteTextFormat> format;
                if (FAILED(factory_->CreateTextFormat(f.family.c_str(), f.collection.Get(), f.weight, f.style,
                                                      f.stretch, size, L"en-us", &format)))
                    return nullptr;
                format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                ComPtr<IDWriteTextLayout> result;
                const auto length = static_cast<UINT32>(text.size());
                if (FAILED(factory_->CreateTextLayout(text.c_str(), length, format.Get(), 1.0e6f, 1.0e6f, &result)))
                    return nullptr;
                if (letter_spacing != 0.0f)
                {
                    // CoreText's kern attribute: added after every character, the last too.
                    ComPtr<IDWriteTextLayout1> spaced;
                    if (SUCCEEDED(result.As(&spaced)))
                        spaced->SetCharacterSpacing(0.0f, letter_spacing, 0.0f, DWRITE_TEXT_RANGE{0, length});
                }
                return result;
            }

            IDWriteFactory5* factory() const noexcept { return factory_.Get(); }

        private:
            DWrite()
            {
                // Isolated: the in-memory loader is this factory's alone.
                if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory5),
                                               reinterpret_cast<IUnknown**>(factory_.GetAddressOf()))))
                    return;
                if (FAILED(factory_->CreateInMemoryFontFileLoader(&loader_)) ||
                    FAILED(factory_->RegisterFontFileLoader(loader_.Get())))
                    loader_.Reset();
            }

            ComPtr<IDWriteFactory5>                 factory_;
            ComPtr<IDWriteInMemoryFontFileLoader>   loader_;
            std::map<std::uint64_t, DWriteFace>     faces_;
        };

        /// Rasterizes each glyph run unhinted, at its exact position, into a
        /// coverage mask. Lives on the stack for one Draw(): no ref counting.
        class MaskRenderer final : public IDWriteTextRenderer
        {
        public:
            MaskRenderer(IDWriteFactory5* factory, std::vector<std::uint8_t>& mask, std::uint32_t width,
                         std::uint32_t height)
                : factory_(factory), mask_(mask), width_(width), height_(height)
            {
            }

            bool failed = false;

            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override
            {
                if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) ||
                    riid == __uuidof(IDWriteTextRenderer))
                {
                    *object = this;
                    return S_OK;
                }
                *object = nullptr;
                return E_NOINTERFACE;
            }
            ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
            ULONG STDMETHODCALLTYPE Release() override { return 1; }

            // Exact positions: no snapping to pixels.
            HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* disabled) override
            {
                *disabled = TRUE;
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) override
            {
                *transform = DWRITE_MATRIX{1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* ppd) override
            {
                *ppd = 1.0f;  // sizes are already physical pixels
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE measuring,
                                                   const DWRITE_GLYPH_RUN* run, const DWRITE_GLYPH_RUN_DESCRIPTION*,
                                                   IUnknown*) override
            {
                // Grayscale antialiasing both ways, no grid fitting: plain
                // coverage of the outlines, as the other platforms draw.
                ComPtr<IDWriteGlyphRunAnalysis> analysis;
                if (FAILED(factory_->CreateGlyphRunAnalysis(run, nullptr, DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC,
                                                            measuring, DWRITE_GRID_FIT_MODE_DISABLED,
                                                            DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, x, y, &analysis)))
                {
                    failed = true;
                    return S_OK;
                }
                // Grayscale analysis gives one byte of coverage a pixel in
                // the "aliased" texture.
                RECT bounds{};
                if (FAILED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds)))
                {
                    failed = true;
                    return S_OK;
                }
                const LONG w = bounds.right - bounds.left;
                const LONG h = bounds.bottom - bounds.top;
                if (w <= 0 || h <= 0) return S_OK;  // spaces
                std::vector<BYTE> coverage(static_cast<size_t>(w) * static_cast<size_t>(h));
                if (FAILED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &bounds, coverage.data(),
                                                        static_cast<UINT32>(coverage.size()))))
                {
                    failed = true;
                    return S_OK;
                }
                for (LONG row = 0; row < h; ++row)
                {
                    const LONG py = bounds.top + row;
                    if (py < 0 || py >= static_cast<LONG>(height_)) continue;
                    for (LONG col = 0; col < w; ++col)
                    {
                        const LONG px = bounds.left + col;
                        if (px < 0 || px >= static_cast<LONG>(width_)) continue;
                        const unsigned src = coverage[static_cast<size_t>(row) * static_cast<size_t>(w) +
                                                      static_cast<size_t>(col)];
                        std::uint8_t& dst = mask_[static_cast<size_t>(py) * width_ + static_cast<size_t>(px)];
                        // "Over": overlapping glyphs (kerned pairs) don't double up.
                        dst = static_cast<std::uint8_t>(src + (dst * (255u - src) + 127u) / 255u);
                    }
                }
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override
            {
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*,
                                                        IUnknown*) override
            {
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL,
                                                       IUnknown*) override
            {
                return S_OK;
            }

        private:
            IDWriteFactory5*            factory_;
            std::vector<std::uint8_t>&  mask_;
            std::uint32_t               width_;
            std::uint32_t               height_;
        };
    } // namespace

    float dwriteTextWidth(const FontFace& face, const std::wstring& text, float size, float letter_spacing)
    {
        DWrite& dw = DWrite::instance();
        std::lock_guard<std::mutex> lock(dw.mutex);
        const DWriteFace* f = dw.face(face);
        if (!f) return -1.0f;
        const auto layout = dw.layout(*f, text, size, letter_spacing);
        DWRITE_TEXT_METRICS metrics{};
        if (!layout || FAILED(layout->GetMetrics(&metrics))) return -1.0f;
        return metrics.widthIncludingTrailingWhitespace;
    }

    bool dwriteDrawText(const FontFace& face, const std::wstring& text, float size, float letter_spacing, float x,
                        float baseline, std::vector<std::uint8_t>& mask, std::uint32_t width, std::uint32_t height)
    {
        DWrite& dw = DWrite::instance();
        std::lock_guard<std::mutex> lock(dw.mutex);
        const DWriteFace* f = dw.face(face);
        if (!f) return false;
        const auto layout = dw.layout(*f, text, size, letter_spacing);
        if (!layout) return false;
        // Draw() takes the layout box's top-left: put its line's baseline
        // where asked.
        DWRITE_LINE_METRICS line{};
        UINT32 lines = 0;
        if (FAILED(layout->GetLineMetrics(&line, 1, &lines)) || lines == 0) return false;
        MaskRenderer renderer(dw.factory(), mask, width, height);
        if (FAILED(layout->Draw(nullptr, &renderer, x, baseline - line.baseline))) return false;
        return !renderer.failed;
    }
} // namespace systems::leal::campello_widgets::detail
