#pragma once

// Text cut into clusters: a base character and what joins it, which must
// be drawn by one font and shaped together (HarfBuzz) for an emoji sequence
// to become its one glyph, or a mark to sit on its letter. Close to
// Unicode's extended grapheme clusters (UAX #29) for what matters here:
// combining marks, variation selectors, joiners and the character after a
// zero width joiner, emoji skin tone modifiers, tags, and regional
// indicators in pairs (flags). Shared by world text (layoutText) and the
// interface's font engine.

#include "viewer/text/Font.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace viewer::text
{

struct Cluster
{
    size_t start = 0; // its characters: [start, end)
    size_t end = 0;
    // Emoji if it holds U+FE0F, a skin tone modifier, a keycap (U+20E3) or
    // a joined sequence; text if it holds U+FE0E.
    Presentation presentation = Presentation::Default;
};
std::vector<Cluster> clusters(std::u32string_view text);

// A character's script (an ISO 15924 tag, as HarfBuzz's hb_script_t), or
// 0 for those that take their neighbours' (common and inherited: spaces,
// punctuation, digits, marks, emoji).
uint32_t scriptOf(char32_t codepoint);

} // namespace viewer::text
