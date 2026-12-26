#pragma once

// Which WM_CHAR messages carry text. Pure logic (no <windows.h>), so the
// universal tests can include it.

namespace systems::leal::campello_widgets::win32
{
    /// False for control characters: Windows also sends WM_CHAR for
    /// Backspace (0x08), Tab, Enter, Escape, Ctrl+Backspace (0x7F) and
    /// Ctrl+letter (0x01 for Ctrl+A), whose WM_KEYDOWN already did what the
    /// key means. The same rule as Flutter's IsPrintable
    /// (keyboard_manager.cc). Takes one UTF-16 unit; surrogates are text.
    constexpr bool isTextCharacter(char32_t unit) noexcept
    {
        return unit >= 0x20 && unit != 0x7F;
    }
} // namespace systems::leal::campello_widgets::win32
