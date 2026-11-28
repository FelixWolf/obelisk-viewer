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
    // The file it was loaded from, and its face in it.
    std::span<const uint8_t> data() const;
    int faceIndex() const;
    float advance(int glyph, float pixelSize) const;
    float kerning(int left, int right, float pixelSize) const;

    // A glyph's coverage, one byte a pixel, with where its top left corner
    // goes from the pen on the baseline (y down).
    struct Bitmap
    {
        int width = 0;
        int height = 0;
        int left = 0;
        int top = 0;
        std::vector<uint8_t> pixels;
    };
    Bitmap rasterize(int glyph, float pixelSize) const;

private:
    Font();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Fonts tried in order for each character, the first that has it drawing
// it (LLFontGL's fallback list), then, if asked, the system's fonts
// (SystemFonts); the first sets the line's metrics.
class FontStack
{
public:
    FontStack() = default;
    explicit FontStack(std::vector<std::shared_ptr<const Font>> fonts, bool system = false);
    // The built-in fonts, Inter then DejaVu Sans, then the system's. Empty
    // if neither built-in font loads.
    static FontStack builtin();

    bool empty() const { return fonts_.empty(); }
    const Font& primary() const { return *fonts_.front(); }

    struct Pick
    {
        const Font* font = nullptr;
        int glyph = 0;
    };
    // The first font with a glyph for `codepoint`; the primary's missing
    // glyph (0) if none has one.
    Pick find(char32_t codepoint) const;

private:
    std::vector<std::shared_ptr<const Font>> fonts_;
    bool system_ = false;
};

} // namespace viewer::text
