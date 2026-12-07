// The registered fonts (font_registry.hpp), shared by every platform: reads
// a font file's tables (name, OS/2, head, hhea) and picks a face for a style.

#include "font_registry_internal.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
extern "C" {
// src/web/campello_widgets_web.js: adds the face to document.fonts as
// "cw-face-<id>"; returns 1 loaded, 0 loading, -1 failed.
int cw_web_font_add(int id, const std::uint8_t* data, int size);
int cw_web_font_status(int id);
}
#endif

namespace systems::leal::campello_widgets
{
    namespace detail
    {
        namespace
        {
            struct Reader
            {
                const std::vector<std::uint8_t>& d;
                bool has(std::size_t at, std::size_t n) const { return at <= d.size() && n <= d.size() - at; }
                std::uint16_t u16(std::size_t at) const { return has(at, 2) ? std::uint16_t(d[at] << 8 | d[at + 1]) : 0; }
                std::int16_t  s16(std::size_t at) const { return static_cast<std::int16_t>(u16(at)); }
                std::uint32_t u32(std::size_t at) const
                {
                    return has(at, 4) ? (std::uint32_t(d[at]) << 24 | std::uint32_t(d[at + 1]) << 16 |
                                         std::uint32_t(d[at + 2]) << 8 | d[at + 3])
                                      : 0;
                }
            };

            struct Table { std::size_t offset = 0, length = 0; bool found = false; };

            Table findTable(const Reader& r, std::size_t font, const char* tag)
            {
                const std::uint16_t count = r.u16(font + 4);
                const std::uint32_t want = std::uint32_t(tag[0]) << 24 | std::uint32_t(tag[1]) << 16 |
                                           std::uint32_t(tag[2]) << 8 | std::uint32_t(tag[3]);
                for (std::uint16_t i = 0; i < count; ++i)
                {
                    const std::size_t rec = font + 12 + std::size_t(i) * 16;
                    if (!r.has(rec, 16)) break;
                    if (r.u32(rec) != want) continue;
                    Table t{r.u32(rec + 8), r.u32(rec + 12), true};
                    if (!r.has(t.offset, t.length)) return {};
                    return t;
                }
                return {};
            }

            std::string utf16beToUtf8(const Reader& r, std::size_t at, std::size_t bytes)
            {
                std::string out;
                for (std::size_t i = 0; i + 1 < bytes; i += 2)
                {
                    std::uint32_t c = r.u16(at + i);
                    if (c >= 0xD800 && c < 0xDC00 && i + 3 < bytes)
                    {
                        const std::uint32_t lo = r.u16(at + i + 2);
                        c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                        i += 2;
                    }
                    if (c < 0x80) out += char(c);
                    else if (c < 0x800) { out += char(0xC0 | c >> 6); out += char(0x80 | (c & 0x3F)); }
                    else if (c < 0x10000)
                    {
                        out += char(0xE0 | c >> 12); out += char(0x80 | (c >> 6 & 0x3F)); out += char(0x80 | (c & 0x3F));
                    }
                    else
                    {
                        out += char(0xF0 | c >> 18); out += char(0x80 | (c >> 12 & 0x3F));
                        out += char(0x80 | (c >> 6 & 0x3F)); out += char(0x80 | (c & 0x3F));
                    }
                }
                return out;
            }

            // The typographic family (name 16), else the family (name 1):
            // Windows Unicode (3, 1 or 10) first, then Mac Roman (1, 0) as
            // ASCII. `legacy`: name 1 only (what GDI calls the family).
            std::string familyName(const Reader& r, const Table& name, bool legacy = false)
            {
                if (!name.found) return {};
                const std::uint16_t count = r.u16(name.offset + 2);
                const std::size_t strings = name.offset + r.u16(name.offset + 4);
                const std::vector<std::uint16_t> ids = legacy ? std::vector<std::uint16_t>{1}
                                                              : std::vector<std::uint16_t>{16, 1};
                for (const std::uint16_t want : ids)
                {
                    std::string mac;
                    for (std::uint16_t i = 0; i < count; ++i)
                    {
                        const std::size_t rec = name.offset + 6 + std::size_t(i) * 12;
                        const std::uint16_t platform = r.u16(rec), encoding = r.u16(rec + 2), id = r.u16(rec + 6);
                        const std::size_t length = r.u16(rec + 8), at = strings + r.u16(rec + 10);
                        if (id != want || !r.has(at, length)) continue;
                        if (platform == 3 && (encoding == 1 || encoding == 10))
                        {
                            std::string s = utf16beToUtf8(r, at, length);
                            if (!s.empty()) return s;
                        }
                        if (platform == 0)
                        {
                            std::string s = utf16beToUtf8(r, at, length);
                            if (!s.empty()) return s;
                        }
                        if (platform == 1 && encoding == 0 && mac.empty())
                            mac.assign(r.d.begin() + std::ptrdiff_t(at), r.d.begin() + std::ptrdiff_t(at + length));
                    }
                    if (!mac.empty()) return mac;
                }
                return {};
            }

            bool parseFace(const Reader& r, std::size_t font, std::uint32_t index, FontFace& face)
            {
                const std::uint32_t version = r.u32(font);
                if (version != 0x00010000 && version != 0x4F54544F /*OTTO*/ && version != 0x74727565 /*true*/)
                    return false;
                const Table head = findTable(r, font, "head");
                const Table hhea = findTable(r, font, "hhea");
                if (!head.found || head.length < 54 || !hhea.found || hhea.length < 36) return false;
                face.index        = index;
                face.units_per_em = std::max<int>(16, r.u16(head.offset + 18));
                face.ascender     = r.s16(hhea.offset + 4);
                face.descender    = r.s16(hhea.offset + 6);
                face.line_gap     = r.s16(hhea.offset + 8);
                const std::uint16_t mac_style = r.u16(head.offset + 44);
                face.weight = (mac_style & 1) ? 700 : 400;
                face.italic = (mac_style & 2) != 0;
                const Table os2 = findTable(r, font, "OS/2");
                if (os2.found && os2.length >= 64)
                {
                    const std::uint16_t weight = r.u16(os2.offset + 4);
                    if (weight >= 1 && weight <= 1000) face.weight = weight;
                    const std::uint16_t selection = r.u16(os2.offset + 62);
                    face.italic = (selection & 0x0201) != 0;  // ITALIC or OBLIQUE
                }
                face.family        = familyName(r, findTable(r, font, "name"));
                face.native_family = familyName(r, findTable(r, font, "name"), /*legacy=*/true);
                return true;
            }

            std::string lower(std::string_view s)
            {
                std::string out(s);
                for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                return out;
            }

            struct Registry
            {
                std::mutex                                  mutex;
                std::vector<std::shared_ptr<const FontFace>> faces;
                std::vector<std::string>                    families;
                std::uint64_t                               next_id = 1;
            };

            Registry& registry()
            {
                static Registry r;
                return r;
            }
        }

        std::vector<FontFace> parseFontFaces(const std::vector<std::uint8_t>& data, std::string& error)
        {
            const Reader r{data};
            std::vector<FontFace> faces;
            if (r.u32(0) == 0x74746366 /*ttcf*/)
            {
                const std::uint32_t count = std::min<std::uint32_t>(r.u32(8), 256);
                for (std::uint32_t i = 0; i < count; ++i)
                {
                    FontFace face;
                    if (parseFace(r, r.u32(12 + std::size_t(i) * 4), i, face)) faces.push_back(std::move(face));
                }
            }
            else
            {
                FontFace face;
                if (parseFace(r, 0, 0, face)) faces.push_back(std::move(face));
            }
            if (faces.empty()) error = "not a TrueType or OpenType font";
            return faces;
        }

        std::optional<FaceMatch> matchRegisteredFace(const TextStyle& style)
        {
            if (style.font_family.empty()) return std::nullopt;
            const std::string want = lower(style.font_family);
            const int weight = static_cast<int>(style.font_weight);
            Registry& reg = registry();
            std::lock_guard<std::mutex> lock(reg.mutex);
            std::shared_ptr<const FontFace> best;
            auto score = [&](const FontFace& f) {
                // Italic first, then the nearest weight; heavier wins a tie
                // when bold is asked, lighter otherwise (as CSS).
                const int italic = f.italic == style.italic ? 0 : 10000;
                const int distance = std::abs(f.weight - weight) * 2 + ((f.weight > weight) == (weight < 600) ? 1 : 0);
                return italic + distance;
            };
            for (const auto& f : reg.faces)
            {
                if (lower(f->family) != want) continue;
                if (!best || score(*f) < score(*best)) best = f;
            }
            if (!best) return std::nullopt;
            return FaceMatch{best, weight >= 600 && best->weight < 600};
        }
    }

    FontRegistration registerFont(std::span<const std::uint8_t> data, const std::string& family)
    {
        FontRegistration result;
        auto bytes = std::make_shared<const std::vector<std::uint8_t>>(data.begin(), data.end());
        std::vector<detail::FontFace> faces = detail::parseFontFaces(*bytes, result.error);
        if (faces.empty()) return result;
        auto& reg = detail::registry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        for (auto& face : faces)
        {
            if (!family.empty()) face.family = family;
            if (face.family.empty())
            {
                result.faces.clear();
                result.error = "the font has no family name; give one";
                return result;
            }
        }
#if defined(_WIN32)
        // GDI draws text: the file's faces, private to this process, known
        // to GDI by their own family (FontFace::native_family).
        {
            DWORD installed = 0;
            if (!AddFontMemResourceEx(const_cast<std::uint8_t*>(bytes->data()), static_cast<DWORD>(bytes->size()),
                                      nullptr, &installed) || installed == 0)
            {
                result.faces.clear();
                result.error = "Windows can't load this font";
                return result;
            }
        }
#endif
        for (auto& face : faces)
        {
            face.id   = reg.next_id++;
            face.data = bytes;
#if defined(__EMSCRIPTEN__)
            // The browser draws text: give it the face now. Chrome parses
            // the bytes at once; elsewhere it may take a moment (yielding
            // through ASYNCIFY), so text never meets a face still loading.
            if (face.index == 0)
            {
                int status = cw_web_font_add(static_cast<int>(face.id), bytes->data(), static_cast<int>(bytes->size()));
                for (int waited = 0; status == 0 && waited < 2000; waited += 5)
                {
                    emscripten_sleep(5);
                    status = cw_web_font_status(static_cast<int>(face.id));
                }
                if (status < 0)
                {
                    result.faces.clear();
                    result.error = "the browser can't load this font";
                    return result;
                }
            }
#endif
            result.faces.push_back({face.family, face.weight, face.italic});
            if (std::find_if(reg.families.begin(), reg.families.end(), [&](const std::string& f) {
                    return detail::lower(f) == detail::lower(face.family);
                }) == reg.families.end())
                reg.families.push_back(face.family);
            reg.faces.push_back(std::make_shared<const detail::FontFace>(std::move(face)));
        }
        return result;
    }

    FontRegistration registerFontFile(const std::filesystem::path& file, const std::string& family)
    {
        std::ifstream in(file, std::ios::binary);
        if (!in)
        {
            FontRegistration result;
            result.error = "can't read " + file.string();
            return result;
        }
        const std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return registerFont(data, family);
    }

    std::vector<std::string> registeredFontFamilies()
    {
        auto& reg = detail::registry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        return reg.families;
    }
}
