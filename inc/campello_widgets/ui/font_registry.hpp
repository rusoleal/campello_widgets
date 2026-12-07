#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace systems::leal::campello_widgets
{
    /** @brief One face of a registered font file. */
    struct RegisteredFont
    {
        std::string family;      ///< the name `TextStyle::font_family` uses
        int         weight = 400; ///< from the file (OS/2 usWeightClass): 400 regular, 700 bold
        bool        italic = false;

        bool operator==(const RegisteredFont&) const = default;
    };

    /** @brief What registerFont() added, or why it added nothing. */
    struct FontRegistration
    {
        std::vector<RegisteredFont> faces;  ///< every face added (a collection has several)
        std::string                 error;  ///< empty when it worked

        bool ok() const noexcept { return error.empty(); }
    };

    /**
     * @brief Adds a font file's faces, so text can use them on every platform.
     *
     * `data` is a TrueType or OpenType font (.ttf, .otf) or a collection
     * (.ttc, every face of it). Its faces are known by `family`, or by the
     * file's own family name when `family` is empty. Several files can share a
     * family (Regular, Bold, Italic...); `TextStyle::font_weight` and `italic`
     * pick among them. A registered family wins over an installed font of the
     * same name. The bytes are copied.
     *
     * Registered fonts draw alike everywhere: the same glyphs, advances and
     * line metrics (the font's `hhea` ascender, descender and line gap) on
     * every backend. When a family has no bold face, bold is synthesized the
     * same way on every platform: the outlines grow by `font_size / 48` on
     * each side, advances unchanged.
     *
     * Process-wide, for the life of the process; any thread. Register before
     * the text that uses a font is laid out: text measured before stays as
     * measured until it is laid out again.
     */
    FontRegistration registerFont(std::span<const std::uint8_t> data, const std::string& family = {});

    /** @brief registerFont() with a file's contents. */
    FontRegistration registerFontFile(const std::filesystem::path& file, const std::string& family = {});

    /** @brief The registered families, in registration order (for a font picker). */
    std::vector<std::string> registeredFontFamilies();
}
