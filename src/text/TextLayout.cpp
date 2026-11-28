#include "viewer/text/TextLayout.hpp"

#include "viewer/text/Clusters.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace viewer::text
{

namespace
{

constexpr char32_t kReplacement = 0xFFFD;

bool isBreak(char32_t c)
{
    return c == U'\n' || c == U'\r';
}

bool isSpace(char32_t c)
{
    return c == U' ' || c == U'\t' || c == 0x3000;
}

// One glyph of a line, before alignment.
struct Item
{
    const Font* font = nullptr; // the stack's font that has it
    int glyph = 0;
    float x = 0.0f; // pen position, from the line's start
    float advance = 0.0f;
    float dx = 0.0f; // where it goes from the pen (marks, ...)
    float dy = 0.0f;
    bool space = false;
    bool clusterStart = true; // a line may be cut before it
};

} // namespace

std::u32string decodeUtf8(std::string_view utf8)
{
    std::u32string out;
    out.reserve(utf8.size());
    size_t i = 0;
    while(i < utf8.size())
    {
        const auto b = static_cast<uint8_t>(utf8[i]);
        int extra = 0;
        char32_t c = 0;
        char32_t least = 0;
        if(b < 0x80)
        {
            out.push_back(b);
            i++;
            continue;
        }
        if((b & 0xE0) == 0xC0)
        {
            extra = 1;
            c = b & 0x1F;
            least = 0x80;
        }
        else if((b & 0xF0) == 0xE0)
        {
            extra = 2;
            c = b & 0x0F;
            least = 0x800;
        }
        else if((b & 0xF8) == 0xF0)
        {
            extra = 3;
            c = b & 0x07;
            least = 0x10000;
        }
        else
        {
            out.push_back(kReplacement);
            i++;
            continue;
        }
        size_t j = i + 1;
        bool ok = true;
        for(int k = 0; k < extra; k++, j++)
        {
            if(j >= utf8.size() || (static_cast<uint8_t>(utf8[j]) & 0xC0) != 0x80)
            {
                ok = false;
                break;
            }
            c = (c << 6) | (static_cast<uint8_t>(utf8[j]) & 0x3F);
        }
        if(!ok || c < least || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
        {
            out.push_back(kReplacement);
            i = ok ? j : std::max(j, i + 1);
            continue;
        }
        out.push_back(c);
        i = j;
    }
    return out;
}

namespace
{

// A line's characters as glyphs, unwrapped: cut into clusters, each drawn
// by the font the stack picks for its first character, runs of clusters
// with the same font and script shaped together.
std::vector<Item> shapeLine(const FontStack& fonts, std::u32string_view chars, float size)
{
    struct Run
    {
        const Font* font = nullptr;
        uint32_t script = 0;
        size_t start = 0;
        size_t end = 0;
    };
    std::vector<Run> runs;
    for(const Cluster& cluster : clusters(chars))
    {
        const char32_t base = chars[cluster.start];
        const Font* font = fonts.find(base, cluster.presentation).font;
        const uint32_t script = scriptOf(base);
        if(!runs.empty() && runs.back().font == font &&
           (script == 0 || runs.back().script == 0 || runs.back().script == script))
        {
            runs.back().end = cluster.end;
            if(runs.back().script == 0)
            {
                runs.back().script = script;
            }
            continue;
        }
        runs.push_back({font, script, cluster.start, cluster.end});
    }
    std::vector<Item> items;
    for(const Run& run : runs)
    {
        size_t previous = SIZE_MAX;
        for(const Font::Shaped& g : run.font->shape(chars, run.start, run.end - run.start, size))
        {
            Item item;
            item.font = run.font;
            item.glyph = g.glyph;
            item.advance = g.advance;
            item.dx = g.dx;
            item.dy = g.dy;
            item.space = isSpace(chars[g.cluster]);
            item.clusterStart = g.cluster != previous;
            previous = g.cluster;
            items.push_back(item);
        }
    }
    return items;
}

} // namespace

TextLayout layoutText(GlyphAtlas& atlas, const Font& font, std::string_view utf8,
                      const LayoutOptions& options)
{
    // A stack of one, not owning it.
    return layoutText(atlas, FontStack({std::shared_ptr<const Font>(&font, [](const Font*) {})}),
                      utf8, options);
}

TextLayout layoutText(GlyphAtlas& atlas, const FontStack& fonts, std::string_view utf8,
                      const LayoutOptions& options)
{
    TextLayout layout;
    if(fonts.empty())
    {
        return layout;
    }
    const float size = options.pixelSize;
    const Font::Metrics metrics = fonts.primary().metrics(size);
    layout.lineHeight = std::round(metrics.lineHeight() + options.lineGap);
    layout.ascent = std::round(metrics.ascent);
    const std::u32string text = decodeUtf8(utf8);
    if(text.empty())
    {
        return layout;
    }

    // Lines of glyphs, wrapped. A break at the very end starts no line.
    std::vector<std::vector<Item>> lines;
    size_t start = 0;
    while(start < text.size())
    {
        size_t end = start;
        while(end < text.size() && !isBreak(text[end]))
        {
            end++;
        }
        if(end > start || !options.skipEmptyLines)
        {
            // Its characters, tabs as spaces, other control characters
            // gone, as glyphs.
            std::u32string chars;
            for(size_t i = start; i < end; i++)
            {
                if(text[i] >= 0x20 || text[i] == U'\t')
                {
                    chars.push_back(text[i] == U'\t' ? U' ' : text[i]);
                }
            }
            const std::vector<Item> items = shapeLine(fonts, chars, size);
            std::vector<Item> line;
            float pen = 0.0f;
            for(size_t i = 0; i < items.size(); i++)
            {
                Item item = items[i];
                if(pen + item.advance > options.maxWidth && !line.empty() && !item.space)
                {
                    // Wrap: after the line's last space if it has one (that
                    // space and any before it go), else here, or before
                    // this glyph's cluster if it's within one.
                    size_t cut = line.size();
                    bool spaced = false;
                    for(size_t k = line.size(); k > 0; k--)
                    {
                        if(line[k - 1].space)
                        {
                            cut = k;
                            spaced = true;
                            break;
                        }
                    }
                    for(size_t k = line.size(); !spaced && !item.clusterStart && k > 0; k--)
                    {
                        if(line[k - 1].clusterStart)
                        {
                            cut = k - 1;
                            break;
                        }
                    }
                    std::vector<Item> rest(line.begin() + static_cast<ptrdiff_t>(cut), line.end());
                    line.resize(cut);
                    while(!line.empty() && line.back().space)
                    {
                        line.pop_back();
                    }
                    if(line.empty())
                    {
                        line = std::move(rest);
                        rest.clear();
                    }
                    lines.push_back(std::move(line));
                    line = std::move(rest);
                    const float shift = line.empty() ? 0.0f : line.front().x;
                    for(Item& it : line)
                    {
                        it.x -= shift;
                    }
                    pen = line.empty() ? 0.0f : line.back().x + line.back().advance;
                }
                if(item.space && line.empty() && !lines.empty() && i > 0)
                {
                    continue; // spaces a wrap left at a line's start
                }
                item.x = pen;
                pen += item.advance;
                line.push_back(item);
            }
            lines.push_back(std::move(line));
        }
        if(end >= text.size())
        {
            break;
        }
        // "\r\n" is one break.
        start =
            end + ((text[end] == U'\r' && end + 1 < text.size() && text[end + 1] == U'\n') ? 2 : 1);
    }
    if(options.skipEmptyLines)
    {
        std::erase_if(lines, [](const std::vector<Item>& l) { return l.empty(); });
    }

    // Widths (without trailing spaces), then glyphs placed and aligned.
    std::vector<float> widths;
    widths.reserve(lines.size());
    float widest = 0.0f;
    for(const auto& line : lines)
    {
        float width = 0.0f;
        for(const Item& item : line)
        {
            if(!item.space)
            {
                width = item.x + item.advance;
            }
        }
        width = std::ceil(width);
        widths.push_back(width);
        widest = std::max(widest, width);
    }
    layout.lines = lines.size();
    layout.size = glm::vec2(widest, layout.lineHeight * static_cast<float>(lines.size()) -
                                        (lines.empty() ? 0.0f : std::round(options.lineGap)));
    for(size_t l = 0; l < lines.size(); l++)
    {
        float x0 = 0.0f;
        if(options.align == Align::Center)
        {
            x0 = std::floor((widest - widths[l]) * 0.5f);
        }
        else if(options.align == Align::Right)
        {
            x0 = widest - widths[l];
        }
        const float baseline = layout.ascent + layout.lineHeight * static_cast<float>(l);
        for(const Item& item : lines[l])
        {
            const Glyph* glyph = atlas.glyph(*item.font, size, item.glyph);
            if(!glyph)
            {
                layout.complete = false;
                continue;
            }
            if(glyph->size.x <= 0.0f)
            {
                continue;
            }
            PlacedGlyph placed;
            placed.position = glm::vec2(std::round(x0 + item.x + item.dx) + glyph->offset.x,
                                        std::round(baseline + item.dy) + glyph->offset.y);
            placed.size = glyph->size;
            placed.uv0 = glyph->uv0;
            placed.uv1 = glyph->uv1;
            placed.color = glyph->color;
            layout.glyphs.push_back(placed);
        }
    }
    return layout;
}

} // namespace viewer::text
