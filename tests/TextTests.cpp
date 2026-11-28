#include "viewer/text/Clusters.hpp"
#include "viewer/text/Font.hpp"
#include "viewer/text/GlyphAtlas.hpp"
#include "viewer/text/SystemFonts.hpp"
#include "viewer/text/TextLayout.hpp"

#include <doctest/doctest.h>

#include <algorithm>

using namespace viewer::text;

TEST_CASE("Text: UTF-8 decoding, malformed bytes replaced")
{
    CHECK(decodeUtf8("Hi") == U"Hi");
    CHECK(decodeUtf8("\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80") == U"é€\U0001F600");
    CHECK(decodeUtf8("a\xFF"
                     "b") == U"a�b");
    CHECK(decodeUtf8("\xE2\x82") == U"�");     // cut short
    CHECK(decodeUtf8("\xC0\xAF") == U"�");     // overlong
    CHECK(decodeUtf8("\xED\xA0\x80") == U"�"); // a surrogate
}

TEST_CASE("Text: the built-in font lays out lines, wrapped and centered")
{
    const auto font = Font::builtin();
    REQUIRE(font);
    GlyphAtlas atlas(256);
    LayoutOptions options;
    options.pixelSize = 16.0f;

    const TextLayout one = layoutText(atlas, *font, "Hello", options);
    CHECK(one.complete);
    CHECK(one.lines == 1);
    CHECK(one.glyphs.size() == 5);
    CHECK(one.size.x > 20.0f);
    CHECK(one.size.y == one.lineHeight);
    // Whole pixels, left to right.
    for(size_t i = 1; i < one.glyphs.size(); i++)
    {
        CHECK(one.glyphs[i].position.x > one.glyphs[i - 1].position.x);
        CHECK(one.glyphs[i].position.x == std::round(one.glyphs[i].position.x));
    }

    // Line breaks ("\r\n" being one); empty lines skipped if asked.
    CHECK(layoutText(atlas, *font, "a\r\nb\n\nc\n", options).lines == 4);
    options.skipEmptyLines = true;
    CHECK(layoutText(atlas, *font, "a\r\nb\n\nc\n", options).lines == 3);
    CHECK(layoutText(atlas, *font, "", options).lines == 0);

    // Wrapping at spaces (which go), or within a word too long for a line.
    options.maxWidth = one.size.x + 2.0f;
    const TextLayout words = layoutText(atlas, *font, "Hello Hello Hello", options);
    CHECK(words.lines == 3);
    CHECK(words.glyphs.size() == 15);
    CHECK(words.size.x <= options.maxWidth);
    options.maxWidth = one.size.x * 0.5f;
    const TextLayout broken = layoutText(atlas, *font, "HelloHello", options);
    CHECK(broken.lines >= 3);
    CHECK(broken.glyphs.size() == 10);

    // Centered: a short line's glyphs start further in.
    options.maxWidth = 1000.0f;
    options.align = Align::Center;
    const TextLayout centered = layoutText(atlas, *font, "Hello Hello\nHi", options);
    REQUIRE(centered.lines == 2);
    const auto secondLine =
        std::find_if(centered.glyphs.begin(), centered.glyphs.end(),
                     [&](const PlacedGlyph& g) { return g.position.y > centered.lineHeight; });
    REQUIRE(secondLine != centered.glyphs.end());
    CHECK(secondLine->position.x > centered.glyphs.front().position.x + 10.0f);
}

TEST_CASE("Text: characters Inter lacks fall back to DejaVu Sans")
{
    const FontStack fonts = FontStack::builtin();
    REQUIRE_FALSE(fonts.empty());
    const auto inter = Font::builtin();
    REQUIRE(inter);
    // Inter has these; they stay in the primary.
    CHECK(fonts.find(U'A').font == &fonts.primary());
    // Block, dingbat, smiley, Braille, Hebrew, Arabic: not in Inter.
    for(const char32_t c : {U'█', U'✔', U'☺', U'⠀', U'א', U'ا'})
    {
        CHECK(inter->glyphIndex(c) == 0);
        const FontStack::Pick pick = fonts.find(c);
        CHECK(pick.glyph != 0);
        CHECK(pick.font != &fonts.primary());
    }
    // In neither: the primary's missing glyph.
    const FontStack::Pick none = fonts.find(U'\U0010FFFD');
    CHECK(none.font == &fonts.primary());
    CHECK(none.glyph == 0);

    // Mixed text places every glyph, at Inter's line height.
    GlyphAtlas atlas(256);
    LayoutOptions options;
    options.pixelSize = 16.0f;
    const TextLayout mixed = layoutText(atlas, fonts, "A█✔B", options);
    CHECK(mixed.complete);
    CHECK(mixed.glyphs.size() == 4);
    CHECK(mixed.lineHeight == layoutText(atlas, *inter, "A", options).lineHeight);
}

TEST_CASE("Text: system fonts, found per character, draw it")
{
    // What's installed varies, so: whatever is found draws the character,
    // is found again (the same), and the built-in stack hands it out.
    SystemFonts& system = SystemFonts::instance();
    const FontStack fonts = FontStack::builtin();
    REQUIRE_FALSE(fonts.empty());
    for(const char32_t c : {U'\u3042', U'\uD55C', U'\u0E01', U'\u0915'})
    {
        const Font* font = system.find(c);
        CHECK(system.find(c) == font);
        if(font)
        {
            const int glyph = font->glyphIndex(c);
            CHECK(glyph != 0);
            CHECK(font->hasOutline(glyph));
            const FontStack::Pick pick = fonts.find(c);
            CHECK(pick.font == font);
            CHECK(pick.glyph == glyph);
        }
        else
        {
            CHECK(fonts.find(c).glyph == 0);
        }
    }
    CHECK(system.loadedCount() == system.loaded().size());
    // Nothing has a noncharacter.
    CHECK(system.find(U'\uFFFF') == nullptr);
}

TEST_CASE("Text: emoji are drawn in color from Twemoji")
{
    const FontStack fonts = FontStack::builtin();
    REQUIRE_FALSE(fonts.empty());
    REQUIRE(fonts.emoji() != nullptr);
    const Font& emoji = *fonts.emoji();

    // U+1F600 goes to the emoji font first (DejaVu has it in black and
    // white); U+263A only if asked for (U+FE0F), U+1F600 not if text is.
    CHECK(fonts.find(U'\U0001F600').font == &emoji);
    CHECK(fonts.find(U'\u263A').font != &emoji);
    CHECK(fonts.find(U'\u263A', Presentation::Emoji).font == &emoji);
    CHECK(fonts.find(U'\U0001F600', Presentation::Text).font != &emoji);
    CHECK(fonts.find(U'A', Presentation::Emoji).font == &fonts.primary());

    // Its glyphs are layers, drawn in color, premultiplied.
    const int smile = emoji.glyphIndex(U'\U0001F600');
    REQUIRE(smile != 0);
    CHECK(emoji.hasColor(smile));
    CHECK_FALSE(fonts.primary().hasColor(fonts.primary().glyphIndex(U'A')));
    const Font::Bitmap bitmap = emoji.rasterize(smile, 32.0f);
    CHECK(bitmap.color);
    REQUIRE(bitmap.width > 20);
    REQUIRE(bitmap.pixels.size() == static_cast<size_t>(bitmap.width * bitmap.height) * 4);
    bool colored = false;
    bool premultiplied = true;
    for(size_t i = 0; i < bitmap.pixels.size(); i += 4)
    {
        const uint8_t* p = &bitmap.pixels[i];
        colored = colored || (p[3] > 200 && p[0] != p[2]);
        premultiplied = premultiplied && p[0] <= p[3] && p[1] <= p[3] && p[2] <= p[3];
    }
    CHECK(colored); // a yellow face
    CHECK(premultiplied);

    // Laid out: the emoji's glyph is a color one, the letters' aren't, and
    // what's never drawn (variation selectors, joiners, tags) takes no room.
    GlyphAtlas atlas(256);
    LayoutOptions options;
    options.pixelSize = 16.0f;
    const TextLayout mixed = layoutText(atlas, fonts, "a\U0001F600b\u2764\uFE0F", options);
    REQUIRE(mixed.glyphs.size() == 4);
    CHECK_FALSE(mixed.glyphs[0].color);
    CHECK(mixed.glyphs[1].color);
    CHECK_FALSE(mixed.glyphs[2].color);
    CHECK(mixed.glyphs[3].color); // U+2764 asked for as emoji
    const float plain = layoutText(atlas, fonts, "ab", options).size.x;
    CHECK(layoutText(atlas, fonts, "a\u200D\uFE0F\U000E0067b", options).size.x == plain);
    CHECK(layoutText(atlas, fonts, "a\u200D\uFE0F\U000E0067b", options).glyphs.size() == 2);
}

TEST_CASE("Text: clusters keep marks, joiners, modifiers, tags and flags with their base")
{
    const auto spans = [](std::u32string_view text)
    {
        std::vector<std::pair<size_t, size_t>> out;
        for(const Cluster& c : clusters(text))
        {
            out.emplace_back(c.start, c.end);
        }
        return out;
    };
    using Spans = std::vector<std::pair<size_t, size_t>>;
    CHECK(spans(U"ab") == Spans{{0, 1}, {1, 2}});
    CHECK(spans(U"e\u0301x") == Spans{{0, 2}, {2, 3}});                           // a mark
    CHECK(spans(U"\U0001F44D\U0001F3FDa") == Spans{{0, 2}, {2, 3}});              // a skin tone
    CHECK(spans(U"\U0001F468\u200D\U0001F469\u200D\U0001F467") == Spans{{0, 5}}); // joined
    CHECK(spans(U"\U0001F1FA\U0001F1F8\U0001F1EF\U0001F1F5") == Spans{{0, 2}, {2, 4}}); // flags
    CHECK(spans(U"\U0001F3F4\U000E0067\U000E0062\U000E007F") == Spans{{0, 4}});         // tags
    CHECK(spans(U"1\uFE0F\u20E3") == Spans{{0, 3}});                                    // a keycap

    CHECK(clusters(U"\u2764\uFE0F").front().presentation == Presentation::Emoji);
    CHECK(clusters(U"\u2764\uFE0E").front().presentation == Presentation::Text);
    CHECK(clusters(U"\u2764").front().presentation == Presentation::Default);
    CHECK(clusters(U"\U0001F44D\U0001F3FD").front().presentation == Presentation::Emoji);

    CHECK(scriptOf(U'a') != 0);
    CHECK(scriptOf(U'a') != scriptOf(U'\u0627'));
    CHECK(scriptOf(U' ') == 0);
    CHECK(scriptOf(U'1') == 0);
}

TEST_CASE("Text: shaping joins emoji sequences and scripts")
{
    const FontStack fonts = FontStack::builtin();
    REQUIRE_FALSE(fonts.empty());
    GlyphAtlas atlas(512);
    LayoutOptions options;
    options.pixelSize = 24.0f;
    // Each sequence is one color glyph, as wide as one emoji.
    const TextLayout one = layoutText(atlas, fonts, "\U0001F44D", options);
    REQUIRE(one.glyphs.size() == 1);
    for(const char* sequence : {"\U0001F44D\U0001F3FD",                       // skin tone
                                "\U0001F468\u200D\U0001F469\u200D\U0001F467", // a family
                                "\U0001F1FA\U0001F1F8",                       // a flag
                                "\U0001F3F3\uFE0F\u200D\U0001F308",           // rainbow flag
                                "1\uFE0F\u20E3",                              // a keycap
                                "\U0001F3F4\U000E0067\U000E0062\U000E0073\U000E0063\U000E0074"
                                "\U000E007F"}) // Scotland
    {
        INFO(sequence);
        const TextLayout layout = layoutText(atlas, fonts, sequence, options);
        REQUIRE(layout.glyphs.size() == 1);
        CHECK(layout.glyphs[0].color);
        CHECK(layout.size.x == doctest::Approx(one.size.x).epsilon(0.15));
    }

    // Arabic joins (DejaVu's forms for letters in a word aren't their
    // isolated ones) and runs right to left: the last letter first.
    const auto dejavu = Font::builtinFallback();
    REQUIRE(dejavu);
    const std::u32string arabic = U"\u0645\u0631\u062D\u0628\u0627";
    const auto shaped = dejavu->shape(arabic, 0, arabic.size(), 24.0f);
    REQUIRE(shaped.size() == arabic.size());
    CHECK(shaped.front().cluster == arabic.size() - 1);
    CHECK(shaped.back().cluster == 0);
    CHECK(shaped.back().glyph != dejavu->glyphIndex(arabic[0]));

    // Shaping kerns: "AV" narrower than "A" and "V" apart.
    const auto inter = Font::builtin();
    REQUIRE(inter);
    const auto av = inter->shape(U"AV", 0, 2, 24.0f);
    REQUIRE(av.size() == 2);
    CHECK(av[0].advance < inter->advance(inter->glyphIndex(U'A'), 24.0f));
}

TEST_CASE("Text: the glyph atlas reuses glyphs, reports changes, and fills up")
{
    const auto font = Font::builtin();
    REQUIRE(font);
    GlyphAtlas atlas(64);
    CHECK(atlas.takeChanged().has_value()); // all of it, new
    CHECK_FALSE(atlas.takeChanged().has_value());
    const int a = font->glyphIndex(U'A');
    CHECK(a != 0);
    const Glyph* first = atlas.glyph(*font, 16.0f, a);
    REQUIRE(first);
    CHECK(first->size.x > 0.0f);
    CHECK(atlas.takeChanged().has_value());
    CHECK(atlas.glyph(*font, 16.0f, a) == first);
    CHECK_FALSE(atlas.takeChanged().has_value());
    // A space has no bitmap.
    const Glyph* space = atlas.glyph(*font, 16.0f, font->glyphIndex(U' '));
    REQUIRE(space);
    CHECK(space->size.x == 0.0f);
    // Big glyphs soon fill a small atlas; clearing makes room again.
    bool full = false;
    for(char32_t c = U'B'; c <= U'Z' && !full; c++)
    {
        full = atlas.glyph(*font, 40.0f, font->glyphIndex(c)) == nullptr;
    }
    CHECK(full);
    atlas.clear();
    CHECK(atlas.glyph(*font, 40.0f, font->glyphIndex(U'Q')) != nullptr);
}

TEST_CASE("Text: the atlas's disc is round, full in the middle")
{
    GlyphAtlas atlas(64);
    const Glyph* disc = atlas.disc(6.0f);
    REQUIRE(disc);
    CHECK(disc->size == glm::vec2(13.0f));
    CHECK(disc->offset == glm::vec2(-6.5f));
    CHECK(atlas.disc(6.0f) == disc);
    const auto at = [&](int x, int y)
    {
        const glm::vec2 p =
            disc->uv0 * 64.0f + glm::vec2(static_cast<float>(x), static_cast<float>(y));
        // Coverage: white, premultiplied, so every channel is the alpha.
        return atlas.pixels()[(static_cast<size_t>(p.y) * 64 + static_cast<size_t>(p.x)) * 4 + 3];
    };
    CHECK(at(6, 6) == 255); // the middle
    CHECK(at(0, 6) > 0);    // the edge, halfway down
    CHECK(at(0, 0) == 0);   // a corner, outside
    CHECK(at(12, 12) == 0);
}
