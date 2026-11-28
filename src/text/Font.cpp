#include "viewer/text/Font.hpp"

#include "viewer/text/SystemFonts.hpp"

#include "EmbeddedFonts.hpp"

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>

namespace viewer::text
{

namespace
{

uint16_t u16(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0] << 8 | p[1]);
}

uint32_t u32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 |
           static_cast<uint32_t>(p[2]) << 8 | p[3];
}

void put16(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void put32(std::vector<uint8_t>& out, uint32_t v)
{
    put16(out, v >> 16);
    put16(out, v & 0xFFFF);
}

void set32(std::vector<uint8_t>& out, size_t at, uint32_t v)
{
    out[at] = static_cast<uint8_t>(v >> 24);
    out[at + 1] = static_cast<uint8_t>(v >> 16);
    out[at + 2] = static_cast<uint8_t>(v >> 8);
    out[at + 3] = static_cast<uint8_t>(v);
}

// `font` (one face, not a collection) with a character map of only the
// characters it has from `first` to `last` (a format 12 subtable, appended,
// the table directory pointed at it; the old map's bytes stay, unused).
std::vector<uint8_t> withCharacters(std::span<const uint8_t> font, char32_t first, char32_t last)
{
    stbtt_fontinfo info{};
    if(font.size() < 12 || !stbtt_InitFont(&info, font.data(), 0))
    {
        return {};
    }
    struct Group
    {
        uint32_t start = 0;
        uint32_t end = 0;
        uint32_t glyph = 0;
    };
    std::vector<Group> groups;
    for(char32_t c = first; c <= last; c++)
    {
        const int glyph = stbtt_FindGlyphIndex(&info, static_cast<int>(c));
        if(glyph == 0)
        {
            continue;
        }
        const auto g = static_cast<uint32_t>(glyph);
        if(!groups.empty() && groups.back().end + 1 == c &&
           groups.back().glyph + (c - groups.back().start) == g)
        {
            groups.back().end = c;
        }
        else
        {
            groups.push_back({c, c, g});
        }
    }
    std::vector<uint8_t> out(font.begin(), font.end());
    while(out.size() % 4 != 0)
    {
        out.push_back(0);
    }
    const auto offset = static_cast<uint32_t>(out.size());
    put16(out, 0);  // version
    put16(out, 1);  // one subtable
    put16(out, 3);  // Windows,
    put16(out, 10); // full Unicode
    put32(out, 12);
    put16(out, 12); // format 12
    put16(out, 0);
    put32(out, static_cast<uint32_t>(16 + 12 * groups.size()));
    put32(out, 0); // language
    put32(out, static_cast<uint32_t>(groups.size()));
    for(const Group& g : groups)
    {
        put32(out, g.start);
        put32(out, g.end);
        put32(out, g.glyph);
    }
    const uint16_t tables = u16(out.data() + 4);
    for(uint16_t i = 0; i < tables; i++)
    {
        const size_t record = 12 + 16 * static_cast<size_t>(i);
        if(record + 16 <= font.size() && std::memcmp(out.data() + record, "cmap", 4) == 0)
        {
            set32(out, record + 8, offset);
            set32(out, record + 12, static_cast<uint32_t>(out.size()) - offset);
            return out;
        }
    }
    return {};
}

} // namespace

struct Font::Impl
{
    std::vector<uint8_t> data; // stb_truetype reads it in place
    stbtt_fontinfo info{};
    int ascent = 0;
    int descent = 0;
    int lineGap = 0;
    int faceIndex = 0;
    // Color layers (COLR v0): where its base glyph records and layer
    // records are in `data` (none if no records), and the first palette
    // (CPAL), RGBA, sRGB-encoded, not premultiplied.
    size_t colorBase = 0;
    uint16_t colorBaseCount = 0;
    size_t colorLayers = 0;
    uint16_t colorLayerCount = 0;
    std::vector<std::array<uint8_t, 4>> palette;

    // A glyph's layers: the first and how many (none: not a color glyph).
    std::pair<uint16_t, uint16_t> layers(int glyph) const
    {
        uint32_t lo = 0;
        uint32_t hi = colorBaseCount;
        while(lo < hi)
        {
            const uint32_t mid = (lo + hi) / 2;
            const uint8_t* record = data.data() + colorBase + 6 * static_cast<size_t>(mid);
            const int id = u16(record);
            if(id == glyph)
            {
                const uint16_t firstLayer = u16(record + 2);
                const uint16_t count = u16(record + 4);
                if(static_cast<uint32_t>(firstLayer) + count > colorLayerCount)
                {
                    return {0, 0};
                }
                return {firstLayer, count};
            }
            if(id < glyph)
            {
                lo = mid + 1;
            }
            else
            {
                hi = mid;
            }
        }
        return {0, 0};
    }

    void readColor()
    {
        const auto colr =
            stbtt__find_table(data.data(), static_cast<stbtt_uint32>(info.fontstart), "COLR");
        const auto cpal =
            stbtt__find_table(data.data(), static_cast<stbtt_uint32>(info.fontstart), "CPAL");
        const size_t size = data.size();
        if(colr == 0 || cpal == 0 || colr + 14 > size || cpal + 14 > size)
        {
            return;
        }
        const uint8_t* c = data.data() + colr;
        const uint16_t baseCount = u16(c + 2);
        const size_t base = colr + u32(c + 4);
        const size_t layers = colr + u32(c + 8);
        const uint16_t layerCount = u16(c + 12);
        if(base + 6 * static_cast<size_t>(baseCount) > size ||
           layers + 4 * static_cast<size_t>(layerCount) > size)
        {
            return;
        }
        const uint8_t* p = data.data() + cpal;
        const uint16_t entries = u16(p + 2);
        const uint16_t palettes = u16(p + 4);
        const uint16_t records = u16(p + 6);
        const size_t colors = cpal + u32(p + 8);
        if(palettes == 0 || colors + 4 * static_cast<size_t>(records) > size)
        {
            return;
        }
        const uint16_t first = u16(p + 12);
        for(uint32_t i = 0; i < entries && first + i < records; i++)
        {
            const uint8_t* bgra = data.data() + colors + 4 * static_cast<size_t>(first + i);
            palette.push_back({bgra[2], bgra[1], bgra[0], bgra[3]});
        }
        colorBase = base;
        colorBaseCount = baseCount;
        colorLayers = layers;
        colorLayerCount = layerCount;
    }
};

Font::Font() : impl_(std::make_unique<Impl>()) {}

Font::~Font() = default;

std::shared_ptr<const Font> Font::load(std::vector<uint8_t> data, int faceIndex)
{
    if(data.empty())
    {
        return nullptr;
    }
    std::shared_ptr<Font> font(new Font());
    Impl& f = *font->impl_;
    f.data = std::move(data);
    f.faceIndex = faceIndex;
    const int offset = stbtt_GetFontOffsetForIndex(f.data.data(), faceIndex);
    if(offset < 0 || !stbtt_InitFont(&f.info, f.data.data(), offset))
    {
        return nullptr;
    }
    stbtt_GetFontVMetrics(&f.info, &f.ascent, &f.descent, &f.lineGap);
    f.readColor();
    return font;
}

std::shared_ptr<const Font> Font::builtin()
{
    return load(std::vector<uint8_t>(std::begin(embedded::kInterRegularTtf),
                                     std::end(embedded::kInterRegularTtf)));
}

std::span<const uint8_t> Font::builtinData()
{
    return embedded::kInterRegularTtf;
}

std::shared_ptr<const Font> Font::builtinFallback()
{
    return load(std::vector<uint8_t>(std::begin(embedded::kDejaVuSansTtf),
                                     std::end(embedded::kDejaVuSansTtf)));
}

std::span<const uint8_t> Font::builtinFallbackData()
{
    return embedded::kDejaVuSansTtf;
}

std::shared_ptr<const Font> Font::builtinEmoji()
{
    return load(std::vector<uint8_t>(std::begin(embedded::kTwemojiMozillaTtf),
                                     std::end(embedded::kTwemojiMozillaTtf)));
}

std::span<const uint8_t> Font::builtinEmojiData()
{
    return embedded::kTwemojiMozillaTtf;
}

std::span<const uint8_t> Font::builtinEmojiRangeData()
{
    static const std::vector<uint8_t> data =
        withCharacters(embedded::kTwemojiMozillaTtf, 0x1F000, 0x1FFFF);
    return data;
}

Font::Metrics Font::metrics(float pixelSize) const
{
    const float scale = stbtt_ScaleForMappingEmToPixels(&impl_->info, pixelSize);
    return {static_cast<float>(impl_->ascent) * scale, -static_cast<float>(impl_->descent) * scale,
            static_cast<float>(impl_->lineGap) * scale};
}

int Font::glyphIndex(char32_t codepoint) const
{
    return stbtt_FindGlyphIndex(&impl_->info, static_cast<int>(codepoint));
}

bool Font::hasOutline(int glyph) const
{
    return stbtt_IsGlyphEmpty(&impl_->info, glyph) == 0;
}

bool Font::hasColor(int glyph) const
{
    return impl_->layers(glyph).second > 0;
}

std::span<const uint8_t> Font::data() const
{
    return impl_->data;
}

int Font::faceIndex() const
{
    return impl_->faceIndex;
}

float Font::advance(int glyph, float pixelSize) const
{
    int advance = 0;
    int bearing = 0;
    stbtt_GetGlyphHMetrics(&impl_->info, glyph, &advance, &bearing);
    return static_cast<float>(advance) * stbtt_ScaleForMappingEmToPixels(&impl_->info, pixelSize);
}

float Font::kerning(int left, int right, float pixelSize) const
{
    const int kern = stbtt_GetGlyphKernAdvance(&impl_->info, left, right);
    return static_cast<float>(kern) * stbtt_ScaleForMappingEmToPixels(&impl_->info, pixelSize);
}

Font::Bitmap Font::rasterize(int glyph, float pixelSize) const
{
    const float scale = stbtt_ScaleForMappingEmToPixels(&impl_->info, pixelSize);
    if(const auto [first, count] = impl_->layers(glyph); count > 0)
    {
        // Its layers, bottom first, each its outline in its palette color,
        // blended over those below (in sRGB-encoded values, as browsers
        // blend them), in the box they all fill.
        struct Layer
        {
            int glyph = 0;
            std::array<float, 4> color{};
            int x0 = 0;
            int y0 = 0;
            int x1 = 0;
            int y1 = 0;
        };
        std::vector<Layer> layers;
        int x0 = 0;
        int y0 = 0;
        int x1 = 0;
        int y1 = 0;
        for(uint16_t i = 0; i < count; i++)
        {
            const uint8_t* record =
                impl_->data.data() + impl_->colorLayers + 4 * static_cast<size_t>(first + i);
            Layer layer;
            layer.glyph = u16(record);
            const uint16_t entry = u16(record + 2);
            if(entry == 0xFFFF)
            {
                layer.color = {1.0f, 1.0f, 1.0f, 1.0f}; // the text's color: white
            }
            else if(entry < impl_->palette.size())
            {
                const auto& c = impl_->palette[entry];
                layer.color = {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, c[3] / 255.0f};
            }
            else
            {
                continue;
            }
            stbtt_GetGlyphBitmapBox(&impl_->info, layer.glyph, scale, scale, &layer.x0, &layer.y0,
                                    &layer.x1, &layer.y1);
            if(layer.x1 <= layer.x0 || layer.y1 <= layer.y0)
            {
                continue;
            }
            if(layers.empty())
            {
                x0 = layer.x0;
                y0 = layer.y0;
                x1 = layer.x1;
                y1 = layer.y1;
            }
            else
            {
                x0 = std::min(x0, layer.x0);
                y0 = std::min(y0, layer.y0);
                x1 = std::max(x1, layer.x1);
                y1 = std::max(y1, layer.y1);
            }
            layers.push_back(layer);
        }
        Bitmap bitmap;
        bitmap.color = true;
        bitmap.width = x1 - x0;
        bitmap.height = y1 - y0;
        bitmap.left = x0;
        bitmap.top = y0;
        if(layers.empty())
        {
            bitmap.width = bitmap.height = 0;
            return bitmap;
        }
        const size_t pixels =
            static_cast<size_t>(bitmap.width) * static_cast<size_t>(bitmap.height);
        std::vector<float> rgba(pixels * 4, 0.0f);
        std::vector<uint8_t> coverage;
        for(const Layer& layer : layers)
        {
            const int w = layer.x1 - layer.x0;
            const int h = layer.y1 - layer.y0;
            coverage.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
            stbtt_MakeGlyphBitmap(&impl_->info, coverage.data(), w, h, w, scale, scale,
                                  layer.glyph);
            for(int y = 0; y < h; y++)
            {
                for(int x = 0; x < w; x++)
                {
                    const float a =
                        coverage[static_cast<size_t>(y * w + x)] / 255.0f * layer.color[3];
                    if(a <= 0.0f)
                    {
                        continue;
                    }
                    float* o = &rgba[(static_cast<size_t>(y + layer.y0 - y0) * bitmap.width +
                                      static_cast<size_t>(x + layer.x0 - x0)) *
                                     4];
                    for(int k = 0; k < 3; k++)
                    {
                        o[k] = layer.color[static_cast<size_t>(k)] * a + o[k] * (1.0f - a);
                    }
                    o[3] = a + o[3] * (1.0f - a);
                }
            }
        }
        bitmap.pixels.resize(pixels * 4);
        for(size_t i = 0; i < rgba.size(); i++)
        {
            bitmap.pixels[i] =
                static_cast<uint8_t>(std::lround(std::clamp(rgba[i], 0.0f, 1.0f) * 255.0f));
        }
        return bitmap;
    }
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    stbtt_GetGlyphBitmapBox(&impl_->info, glyph, scale, scale, &x0, &y0, &x1, &y1);
    Bitmap bitmap;
    bitmap.width = std::max(x1 - x0, 0);
    bitmap.height = std::max(y1 - y0, 0);
    bitmap.left = x0;
    bitmap.top = y0;
    if(bitmap.width == 0 || bitmap.height == 0)
    {
        return bitmap;
    }
    bitmap.pixels.resize(static_cast<size_t>(bitmap.width) * static_cast<size_t>(bitmap.height));
    stbtt_MakeGlyphBitmap(&impl_->info, bitmap.pixels.data(), bitmap.width, bitmap.height,
                          bitmap.width, scale, scale, glyph);
    return bitmap;
}

bool isEmojiRange(char32_t codepoint)
{
    return codepoint >= 0x1F000 && codepoint <= 0x1FFFF;
}

FontStack::FontStack(std::vector<std::shared_ptr<const Font>> fonts, bool system,
                     std::shared_ptr<const Font> emoji)
    : system_(system), emoji_(std::move(emoji))
{
    for(auto& font : fonts)
    {
        if(font)
        {
            fonts_.push_back(std::move(font));
        }
    }
}

FontStack FontStack::builtin()
{
    return FontStack({Font::builtin(), Font::builtinFallback()}, true, Font::builtinEmoji());
}

FontStack::Pick FontStack::find(char32_t codepoint, Presentation presentation) const
{
    if(fonts_.empty())
    {
        return {};
    }
    if(emoji_ && presentation != Presentation::Text &&
       (presentation == Presentation::Emoji || isEmojiRange(codepoint)))
    {
        if(const int glyph = emoji_->glyphIndex(codepoint); glyph != 0)
        {
            return {emoji_.get(), glyph};
        }
    }
    for(const auto& font : fonts_)
    {
        if(const int glyph = font->glyphIndex(codepoint); glyph != 0)
        {
            return {font.get(), glyph};
        }
    }
    if(system_)
    {
        if(const Font* font = SystemFonts::instance().find(codepoint))
        {
            return {font, font->glyphIndex(codepoint)};
        }
    }
    if(emoji_)
    {
        if(const int glyph = emoji_->glyphIndex(codepoint); glyph != 0)
        {
            return {emoji_.get(), glyph};
        }
    }
    return {fonts_.front().get(), 0};
}

} // namespace viewer::text
