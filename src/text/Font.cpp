#include "viewer/text/Font.hpp"

#include "viewer/text/SystemFonts.hpp"

#include "EmbeddedFonts.hpp"

#include <hb.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>

#include <algorithm>
#include <array>
#include <cmath>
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

} // namespace

struct Font::Impl
{
    std::vector<uint8_t> data; // stb_truetype reads it in place
    stbtt_fontinfo info{};
    int ascent = 0;
    int descent = 0;
    int lineGap = 0;
    int faceIndex = 0;
    // HarfBuzz's view of `data`, for shaping (Font::shape makes a font of
    // each size from `shaper`).
    hb_face_t* shapeFace = nullptr;
    hb_font_t* shaper = nullptr;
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

    ~Impl()
    {
        hb_font_destroy(shaper);
        hb_face_destroy(shapeFace);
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
    hb_blob_t* blob = hb_blob_create(reinterpret_cast<const char*>(f.data.data()),
                                     static_cast<unsigned int>(f.data.size()),
                                     HB_MEMORY_MODE_READONLY, nullptr, nullptr);
    f.shapeFace = hb_face_create(blob, static_cast<unsigned int>(faceIndex));
    hb_blob_destroy(blob);
    f.shaper = hb_font_create(f.shapeFace);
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

std::vector<Font::Shaped> Font::shape(std::u32string_view text, size_t start, size_t length,
                                      float pixelSize) const
{
    std::vector<Shaped> out;
    if(length == 0 || start + length > text.size())
    {
        return out;
    }
    // Positions in 64ths of a pixel.
    hb_font_t* font = hb_font_create_sub_font(impl_->shaper);
    const auto scale = static_cast<int>(std::lround(pixelSize * 64.0f));
    hb_font_set_scale(font, scale, scale);
    hb_buffer_t* buffer = hb_buffer_create();
    hb_buffer_add_utf32(buffer, reinterpret_cast<const uint32_t*>(text.data()),
                        static_cast<int>(text.size()), static_cast<unsigned int>(start),
                        static_cast<int>(length));
    hb_buffer_guess_segment_properties(buffer);
    hb_shape(font, buffer, nullptr, 0);
    unsigned int count = 0;
    const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buffer, &count);
    const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buffer, &count);
    out.reserve(count);
    for(unsigned int i = 0; i < count; i++)
    {
        Shaped g;
        g.glyph = static_cast<int>(infos[i].codepoint);
        g.cluster = infos[i].cluster;
        g.advance = static_cast<float>(positions[i].x_advance) / 64.0f;
        g.dx = static_cast<float>(positions[i].x_offset) / 64.0f;
        g.dy = -static_cast<float>(positions[i].y_offset) / 64.0f;
        out.push_back(g);
    }
    hb_buffer_destroy(buffer);
    hb_font_destroy(font);
    return out;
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
