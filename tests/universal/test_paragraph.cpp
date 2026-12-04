// Paragraph and ParagraphBuilder, laid out with a deterministic text system:
// at font size 10 every code point is 5 wide, ascent 9, descent 3 (lines 12).

#include <gtest/gtest.h>
#include <campello_widgets/ui/canvas.hpp>
#include <campello_widgets/ui/paragraph.hpp>
#include <campello_widgets/ui/text_system.hpp>

#include <limits>
#include <variant>

namespace cw = systems::leal::campello_widgets;

namespace
{
    constexpr float kInf = std::numeric_limits<float>::infinity();

    class ParagraphTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            text_system = std::make_shared<cw::FixedTextSystem>();
            cw::TextSystem::setForTesting(text_system);
        }
        void TearDown() override { cw::TextSystem::setForTesting(nullptr); }

        static cw::ParagraphStyle style(cw::TextAlign align = cw::TextAlign::start)
        {
            cw::ParagraphStyle s;
            s.text_align = align;
            s.default_style.font_size = 10.0f;
            return s;
        }

        static cw::Paragraph make(std::string_view text, cw::ParagraphStyle s = style())
        {
            cw::ParagraphBuilder b(std::move(s));
            b.addText(text);
            return b.build();
        }

        std::shared_ptr<cw::FixedTextSystem> text_system;
    };

    std::vector<std::string> lineTexts(const cw::Paragraph& p)
    {
        std::vector<std::string> out;
        for (const auto& l : p.computeLineMetrics()) out.push_back(p.text().substr(l.start, l.end - l.start));
        return out;
    }

    std::vector<cw::DrawTextCmd> texts(const cw::Canvas& canvas)
    {
        std::vector<cw::DrawTextCmd> out;
        for (const auto& c : canvas.commands())
            if (auto* t = std::get_if<cw::DrawTextCmd>(&c)) out.push_back(*t);
        return out;
    }
}

TEST_F(ParagraphTest, BuilderConcatenatesAndMergesStyles)
{
    cw::ParagraphBuilder b(style());
    b.addText("ab");
    b.pushStyle(cw::TextStyle{}.withColor(cw::Color::red()));
    b.addText("cd");
    b.pushStyle(cw::TextStyle{}.withFontSize(20.0f));
    b.addText("ef");
    b.pop();
    b.addText("gh");
    b.pop();
    b.addText("ij");
    cw::Paragraph p = b.build();
    p.layout(kInf);
    EXPECT_EQ(p.text(), "abcdefghij");

    cw::Canvas canvas(800.0f, 600.0f);
    canvas.drawParagraph(p, {0, 0});
    const auto runs = texts(canvas);
    ASSERT_EQ(runs.size(), 5u);
    EXPECT_EQ(runs[1].span.text, "cd");
    EXPECT_EQ(runs[1].span.style.color, cw::Color::red());
    EXPECT_FLOAT_EQ(runs[1].span.style.font_size, 10.0f);
    EXPECT_EQ(runs[2].span.style.color, cw::Color::red());  // merged over the parent
    EXPECT_FLOAT_EQ(runs[2].span.style.font_size, 20.0f);
    EXPECT_FLOAT_EQ(runs[3].span.style.font_size, 10.0f);  // popped
    EXPECT_EQ(runs[4].span.style.color, cw::Color::black());
}

TEST_F(ParagraphTest, OneLineWithoutWidth)
{
    cw::Paragraph p = make("HELLO");
    p.layout(kInf);
    EXPECT_FLOAT_EQ(p.width(), 25.0f);  // unbounded: the longest line
    EXPECT_FLOAT_EQ(p.height(), 12.0f);
    EXPECT_FLOAT_EQ(p.longestLine(), 25.0f);
    EXPECT_FLOAT_EQ(p.maxIntrinsicWidth(), 25.0f);
    EXPECT_FLOAT_EQ(p.minIntrinsicWidth(), 25.0f);
    EXPECT_FLOAT_EQ(p.alphabeticBaseline(), 9.0f);
    EXPECT_FALSE(p.didExceedMaxLines());
}

TEST_F(ParagraphTest, WrapsAtSpaces)
{
    cw::Paragraph p = make("aaa bbb ccc");
    p.layout(40.0f);
    EXPECT_EQ(lineTexts(p), (std::vector<std::string>{"aaa bbb ", "ccc"}));
    const auto lines = p.computeLineMetrics();
    EXPECT_FLOAT_EQ(lines[0].width, 35.0f);  // trailing space excluded
    EXPECT_FLOAT_EQ(lines[1].width, 15.0f);
    EXPECT_FLOAT_EQ(lines[1].baseline, 21.0f);
    EXPECT_FLOAT_EQ(p.height(), 24.0f);
    EXPECT_FLOAT_EQ(p.width(), 40.0f);
    EXPECT_FLOAT_EQ(p.longestLine(), 35.0f);

    p.layout(35.0f);  // exactly fits
    EXPECT_EQ(lineTexts(p).size(), 2u);
    p.layout(34.0f);
    EXPECT_EQ(lineTexts(p), (std::vector<std::string>{"aaa ", "bbb ", "ccc"}));
}

TEST_F(ParagraphTest, LayingOutAtMaxIntrinsicWidthBreaksNothing)
{
    cw::Paragraph p = make("one two three four");
    p.layout(kInf);
    p.layout(p.maxIntrinsicWidth());
    EXPECT_EQ(lineTexts(p).size(), 1u);
}

TEST_F(ParagraphTest, NewlinesBreakAndEmptyLinesHaveHeight)
{
    cw::Paragraph p = make("a\n\nb");
    p.layout(kInf);
    const auto lines = p.computeLineMetrics();
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_TRUE(lines[0].hard_break);
    EXPECT_TRUE(lines[1].hard_break);
    EXPECT_FALSE(lines[2].hard_break);
    EXPECT_FLOAT_EQ(lines[1].height, 12.0f);
    EXPECT_FLOAT_EQ(lines[1].width, 0.0f);
    EXPECT_FLOAT_EQ(p.height(), 36.0f);

    cw::Paragraph trailing = make("a\n");
    trailing.layout(kInf);
    EXPECT_EQ(trailing.computeLineMetrics().size(), 2u);  // as Flutter: a last, empty line

    cw::Paragraph empty = make("");
    empty.layout(100.0f);
    EXPECT_FLOAT_EQ(empty.height(), 12.0f);
    EXPECT_FLOAT_EQ(empty.longestLine(), 0.0f);
}

TEST_F(ParagraphTest, WordsWiderThanTheLineBreakBetweenCodePoints)
{
    cw::Paragraph p = make("abcdefgh ij");
    p.layout(20.0f);
    EXPECT_EQ(lineTexts(p), (std::vector<std::string>{"abcd", "efgh ", "ij"}));
    EXPECT_FLOAT_EQ(p.minIntrinsicWidth(), 40.0f);

    cw::Paragraph narrow = make("ab");  // narrower than one code point
    narrow.layout(2.0f);
    EXPECT_EQ(lineTexts(narrow), (std::vector<std::string>{"a", "b"}));

    cw::Paragraph utf8 = make("\xC3\xA9\xC3\xA9\xC3\xA9");  // "ééé", two bytes each
    utf8.layout(10.0f);
    EXPECT_EQ(lineTexts(utf8), (std::vector<std::string>{"\xC3\xA9\xC3\xA9", "\xC3\xA9"}));
}

TEST_F(ParagraphTest, Alignment)
{
    auto left = [&](cw::TextAlign align, cw::TextDirection direction = cw::TextDirection::ltr) {
        auto s = style(align);
        s.text_direction = direction;
        cw::Paragraph p = make("abc", s);
        p.layout(100.0f);
        return p.computeLineMetrics()[0].left;
    };
    EXPECT_FLOAT_EQ(left(cw::TextAlign::left), 0.0f);
    EXPECT_FLOAT_EQ(left(cw::TextAlign::start), 0.0f);
    EXPECT_FLOAT_EQ(left(cw::TextAlign::center), 42.5f);
    EXPECT_FLOAT_EQ(left(cw::TextAlign::right), 85.0f);
    EXPECT_FLOAT_EQ(left(cw::TextAlign::end), 85.0f);
    EXPECT_FLOAT_EQ(left(cw::TextAlign::start, cw::TextDirection::rtl), 85.0f);
    EXPECT_FLOAT_EQ(left(cw::TextAlign::end, cw::TextDirection::rtl), 0.0f);

    // Unbounded: relative to the longest line.
    cw::Paragraph p = make("a\nabc", style(cw::TextAlign::center));
    p.layout(kInf);
    EXPECT_FLOAT_EQ(p.computeLineMetrics()[0].left, 5.0f);
}

TEST_F(ParagraphTest, JustifyStretchesGapsExceptOnTheLastLine)
{
    cw::Paragraph p = make("aa bb cc dd", style(cw::TextAlign::justify));
    p.layout(45.0f);
    const auto lines = p.computeLineMetrics();
    ASSERT_EQ(lines.size(), 2u);
    EXPECT_FLOAT_EQ(lines[0].width, 45.0f);  // 40 + two gaps of 2.5
    EXPECT_FLOAT_EQ(lines[1].width, 10.0f);
    const auto cc = p.getBoxesForRange(6, 8);
    ASSERT_EQ(cc.size(), 1u);
    EXPECT_FLOAT_EQ(cc[0].x, 35.0f);
    EXPECT_FLOAT_EQ(cc[0].width, 10.0f);
}

TEST_F(ParagraphTest, MaxLinesAndEllipsis)
{
    auto s = style();
    s.max_lines = 1;
    cw::Paragraph clipped = make("aaa bbb ccc", s);
    clipped.layout(40.0f);
    EXPECT_EQ(lineTexts(clipped), (std::vector<std::string>{"aaa bbb "}));
    EXPECT_TRUE(clipped.didExceedMaxLines());
    EXPECT_FLOAT_EQ(clipped.height(), 12.0f);

    s.ellipsis = "\xE2\x80\xA6";  // "…": one code point, 5 wide
    cw::Paragraph fits = make("aaa bbb ccc", s);
    fits.layout(40.0f);  // "aaa bbb" 35 + 5
    EXPECT_FLOAT_EQ(fits.longestLine(), 40.0f);
    cw::Canvas canvas(800.0f, 600.0f);
    canvas.drawParagraph(fits, {0, 0});
    auto runs = texts(canvas);
    ASSERT_EQ(runs.size(), 2u);
    EXPECT_EQ(runs[0].span.text, "aaa bbb");
    EXPECT_EQ(runs[1].span.text, "\xE2\x80\xA6");
    EXPECT_FLOAT_EQ(runs[1].origin.x, 35.0f);

    cw::Paragraph trimmed = make("aaa bbb ccc", s);
    trimmed.layout(38.0f);  // "aaa bb" 30 + 5
    EXPECT_FLOAT_EQ(trimmed.longestLine(), 35.0f);
    EXPECT_EQ(lineTexts(trimmed), (std::vector<std::string>{"aaa bb"}));

    cw::Paragraph short_text = make("aaa", s);
    short_text.layout(40.0f);
    EXPECT_FALSE(short_text.didExceedMaxLines());
    EXPECT_FLOAT_EQ(short_text.longestLine(), 15.0f);  // no ellipsis
}

TEST_F(ParagraphTest, MixedSizesShareABaseline)
{
    cw::ParagraphBuilder b(style());
    b.addText("ab");
    b.pushStyle(cw::TextStyle{}.withFontSize(20.0f));
    b.addText("CD");
    cw::Paragraph p = b.build();
    p.layout(kInf);
    EXPECT_FLOAT_EQ(p.longestLine(), 30.0f);
    EXPECT_FLOAT_EQ(p.height(), 24.0f);  // ascent 18 + descent 6
    EXPECT_FLOAT_EQ(p.alphabeticBaseline(), 18.0f);

    cw::Canvas canvas(800.0f, 600.0f);
    canvas.drawParagraph(p, {100, 50});
    const auto runs = texts(canvas);
    ASSERT_EQ(runs.size(), 2u);
    // drawText's origin is the top-left; the baseline is ascent below it.
    EXPECT_FLOAT_EQ(runs[0].origin.x, 100.0f);
    EXPECT_FLOAT_EQ(runs[0].origin.y, 50.0f + 18.0f - 9.0f);
    EXPECT_FLOAT_EQ(runs[1].origin.x, 110.0f);
    EXPECT_FLOAT_EQ(runs[1].origin.y, 50.0f);
}

TEST_F(ParagraphTest, LineHeight)
{
    auto s = style();
    s.default_style.height = 2.0f;
    cw::Paragraph p = make("a\nb", s);
    p.layout(kInf);
    const auto lines = p.computeLineMetrics();
    EXPECT_FLOAT_EQ(lines[0].height, 20.0f);
    EXPECT_FLOAT_EQ(lines[0].ascent, 15.0f);  // 20 shared as 9 : 3
    EXPECT_FLOAT_EQ(p.height(), 40.0f);

    auto ps = style();
    ps.height = 1.5f;  // paragraph-wide
    cw::Paragraph q = make("a", ps);
    q.layout(kInf);
    EXPECT_FLOAT_EQ(q.height(), 15.0f);
}

TEST_F(ParagraphTest, LetterAndWordSpacing)
{
    auto s = style();
    s.default_style.letter_spacing = 1.0f;
    s.default_style.word_spacing = 4.0f;
    cw::Paragraph p = make("ab cd", s);
    p.layout(kInf);
    EXPECT_FLOAT_EQ(p.longestLine(), 5 * 6.0f + 4.0f);
}

TEST_F(ParagraphTest, BoxesForRanges)
{
    cw::Paragraph p = make("hello world");
    p.layout(kInf);
    auto boxes = p.getBoxesForRange(6, 11);
    ASSERT_EQ(boxes.size(), 1u);
    EXPECT_FLOAT_EQ(boxes[0].x, 30.0f);
    EXPECT_FLOAT_EQ(boxes[0].width, 25.0f);
    EXPECT_FLOAT_EQ(boxes[0].height, 12.0f);

    p.layout(40.0f);  // "hello " / "world"
    boxes = p.getBoxesForRange(3, 8);
    ASSERT_EQ(boxes.size(), 2u);
    EXPECT_FLOAT_EQ(boxes[0].x, 15.0f);
    EXPECT_FLOAT_EQ(boxes[0].width, 10.0f);
    EXPECT_FLOAT_EQ(boxes[1].x, 0.0f);
    EXPECT_FLOAT_EQ(boxes[1].y, 12.0f);
    EXPECT_FLOAT_EQ(boxes[1].width, 10.0f);
    EXPECT_TRUE(p.getBoxesForRange(5, 5).empty());
}

TEST_F(ParagraphTest, PositionForOffset)
{
    cw::Paragraph p = make("hello world");
    p.layout(40.0f);
    EXPECT_EQ(p.getPositionForOffset({12, 5}), 2u);    // nearer 10 than 15
    EXPECT_EQ(p.getPositionForOffset({13, 5}), 3u);
    EXPECT_EQ(p.getPositionForOffset({-5, 5}), 0u);
    EXPECT_EQ(p.getPositionForOffset({90, 5}), 5u);    // past the end of "hello"
    EXPECT_EQ(p.getPositionForOffset({7, 15}), 7u);    // "w|orld"
    EXPECT_EQ(p.getPositionForOffset({0, 500}), 6u);   // below: the last line
}

TEST_F(ParagraphTest, MeasurementsAreCachedAcrossLayouts)
{
    cw::Paragraph p = make("the quick brown fox jumps over the lazy dog");
    p.layout(60.0f);
    const int first = text_system->calls;
    p.layout(60.0f);
    EXPECT_EQ(text_system->calls, first);
}

TEST_F(ParagraphTest, DecorationsDrawRules)
{
    auto s = style();
    s.default_style.decoration = cw::TextDecoration::underline | cw::TextDecoration::lineThrough;
    s.default_style.decoration_color = cw::Color::red();
    cw::Paragraph p = make("abc", s);
    p.layout(kInf);
    cw::Canvas canvas(800.0f, 600.0f);
    canvas.drawParagraph(p, {0, 0});
    int rules = 0;
    for (const auto& c : canvas.commands())
        if (auto* r = std::get_if<cw::DrawRectCmd>(&c))
        {
            ++rules;
            EXPECT_FLOAT_EQ(r->rect.width, 15.0f);
            EXPECT_EQ(r->paint.color, cw::Color::red());
        }
    EXPECT_EQ(rules, 2);
}
