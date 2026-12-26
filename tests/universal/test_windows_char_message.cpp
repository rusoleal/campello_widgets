#include <gtest/gtest.h>

#include "windows/char_message.hpp"

using systems::leal::campello_widgets::win32::isTextCharacter;

// WM_CHAR also arrives for keys that write nothing; they must not reach a
// text field as text.
TEST(WindowsCharMessage, ControlCharactersAreNotText)
{
    for (char32_t c = 0; c < 0x20; ++c)
        EXPECT_FALSE(isTextCharacter(c)) << "U+" << std::hex << static_cast<unsigned>(c);
    EXPECT_FALSE(isTextCharacter(0x7F));  // Ctrl+Backspace
}

TEST(WindowsCharMessage, LettersAreText)
{
    EXPECT_TRUE(isTextCharacter(U' '));
    EXPECT_TRUE(isTextCharacter(U'a'));
    EXPECT_TRUE(isTextCharacter(U'~'));
    EXPECT_TRUE(isTextCharacter(U'\u00F1'));  // n with tilde
    EXPECT_TRUE(isTextCharacter(U'\u20AC'));  // euro sign
    EXPECT_TRUE(isTextCharacter(0xD83D));     // the two halves of an emoji
    EXPECT_TRUE(isTextCharacter(0xDE00));
}
