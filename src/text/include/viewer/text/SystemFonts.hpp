#pragma once

// Fonts installed on the system, found for characters the built-in fonts
// lack (Chinese, Japanese, Korean, Thai, Indic scripts and so on), as the
// official viewer falls back to them (LLWindow::findFallbackFontForChar):
// on Linux fontconfig's best font for the character (loaded at run time, so
// none is needed to run), on Windows DirectWrite's (the official viewer
// lists files in fonts.xml there). Each font file is read once and kept for
// as long as the program runs; what's found for each character is
// remembered, misses too. Safe from any thread.

#include "viewer/text/Font.hpp"

#include <cstddef>
#include <memory>
#include <vector>

namespace viewer::text
{

class SystemFonts
{
public:
    // The one for the program.
    static SystemFonts& instance();

    // A system font with a glyph to draw for `codepoint` (one already
    // loaded if one has it), or null. The first time a character is missed
    // this asks the system, and may read a font file.
    const Font* find(char32_t codepoint);

    // The fonts loaded so far, in the order they were loaded (fonts are
    // only ever added).
    std::vector<std::shared_ptr<const Font>> loaded() const;
    size_t loadedCount() const;

    SystemFonts(const SystemFonts&) = delete;
    SystemFonts& operator=(const SystemFonts&) = delete;

    struct Impl;

private:
    SystemFonts();
    ~SystemFonts();
    std::unique_ptr<Impl> impl_;
};

} // namespace viewer::text
