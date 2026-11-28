#pragma once

// A TrueType font (stb_truetype): metrics, glyph lookup, kerning, and glyph
// bitmaps. Sizes are in pixels per em, as point sizes are (10 points at 96
// dpi: 13.33 pixels), not the height of a line.

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace viewer::text
{

class Font
{
public:
    // Null if the data isn't a font stb_truetype reads. `faceIndex` picks
    // a face of a collection (.ttc).
    static std::shared_ptr<const Font> load(std::vector<uint8_t> data, int faceIndex = 0);
    // The built-in font (Inter Regular).
    static std::shared_ptr<const Font> builtin();
    // The built-in font's file, there for as long as the program runs.
    static std::span<const uint8_t> builtinData();
    // The built-in fallback (DejaVu Sans: symbols, box drawing, dingbats,
    // Hebrew, Arabic and more that Inter lacks, as the Second Life viewer
    // falls back to), and its file, there for as long as the program runs.
    static std::shared_ptr<const Font> builtinFallback();
    static std::span<const uint8_t> builtinFallbackData();
    // The built-in emoji (Twemoji, layered in color: COLR/CPAL v0), as the
    // Second Life viewer's TwemojiSVG, and its file.
    static std::shared_ptr<const Font> builtinEmoji();
    static std::span<const uint8_t> builtinEmojiData();
    // Its file with only U+1F000 to U+1FFFF in its character map, those the
    // official viewer draws with its emoji font (LLStringOps::isEmoji), for
    // an engine that can only try fonts in order (RmlUi). Built once, there
    // for as long as the program runs.
    static std::span<const uint8_t> builtinEmojiRangeData();
    ~Font();

    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;

    struct Metrics
    {
        float ascent = 0.0f;  // above the baseline
        float descent = 0.0f; // below it (positive)
        float lineGap = 0.0f;
        float lineHeight() const { return ascent + descent + lineGap; }
    };
    Metrics metrics(float pixelSize) const;
    // The glyph for a code point (0, the missing glyph's box, if it has none).
    int glyphIndex(char32_t codepoint) const;
    // Whether a glyph has an outline to draw (not a blank, nor one only a
    // color table or bitmap draws).
    bool hasOutline(int glyph) const;
    // Whether a glyph is drawn in color, in layers (COLR v0).
    bool hasColor(int glyph) const;
    // The file it was loaded from, and its face in it.
    std::span<const uint8_t> data() const;
    int faceIndex() const;
    float advance(int glyph, float pixelSize) const;
    float kerning(int left, int right, float pixelSize) const;

    // A glyph's coverage, one byte a pixel, or for a color glyph its
    // colors (RGBA, premultiplied, sRGB-encoded), with where its top left
    // corner goes from the pen on the baseline (y down).
    struct Bitmap
    {
        int width = 0;
        int height = 0;
        int left = 0;
        int top = 0;
        bool color = false;
        std::vector<uint8_t> pixels;
    };
    Bitmap rasterize(int glyph, float pixelSize) const;

private:
    Font();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// How a character asks to be shown: as the font list has it, as emoji (it's
// followed by U+FE0F), or as text (U+FE0E).
enum class Presentation
{
    Default,
    Emoji,
    Text,
};

// Whether the official viewer draws a character with its emoji font first
// (LLStringOps::isEmoji: U+1F000 to U+1FFFF).
bool isEmojiRange(char32_t codepoint);

// Fonts tried in order for each character, the first that has it drawing
// it (LLFontGL's fallback list), then, if asked, the system's fonts
// (SystemFonts), then the emoji font if there's one; the first sets the
// line's metrics. The emoji font is tried first for characters in the
// emoji range (but those asking for text) and those asking for emoji.
class FontStack
{
public:
    FontStack() = default;
    explicit FontStack(std::vector<std::shared_ptr<const Font>> fonts, bool system = false,
                       std::shared_ptr<const Font> emoji = nullptr);
    // The built-in fonts, Inter then DejaVu Sans, then the system's, with
    // Twemoji for emoji. Empty if neither Inter nor DejaVu loads.
    static FontStack builtin();

    bool empty() const { return fonts_.empty(); }
    const Font& primary() const { return *fonts_.front(); }
    const Font* emoji() const { return emoji_.get(); }

    struct Pick
    {
        const Font* font = nullptr;
        int glyph = 0;
    };
    // The font to draw `codepoint` with; the primary's missing glyph (0) if
    // none has one.
    Pick find(char32_t codepoint, Presentation presentation = Presentation::Default) const;

private:
    std::vector<std::shared_ptr<const Font>> fonts_;
    bool system_ = false;
    std::shared_ptr<const Font> emoji_;
};

} // namespace viewer::text
