// Labels (Scene::labels): text laid out in the glyph atlas, as quads at
// whole pixels on screen, drawn after tonemapping like the official
// viewer's floating text (llhudtext.cpp): over the view and depth tested
// at the label's point, or into the HUD image.

#include "RendererPasses.hpp"
#include "RendererPipelines.hpp"
#include "viewer/render/Renderer.hpp"

#include "viewer/core/Log.hpp"
#include "viewer/text/TextLayout.hpp"

#include <SDL3/SDL_error.h>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <vector>

namespace viewer::render
{

namespace
{

constexpr uint32_t kAtlasSize = 1024;
// Floating text: lines no wider than this (HUD_TEXT_MAX_WIDTH_NO_BUBBLE),
// the last baseline this far above the point (VERTICAL_PADDING).
constexpr float kTextMaxWidth = 1000.0f;
constexpr float kTextBaseline = 12.0f;
// Name tags (llhudnametag.cpp): lines no wider than NAMETAG_MAX_WIDTH, this
// far apart (LINE_PADDING), in a bubble this much wider and taller than
// they are (HORIZONTAL_PADDING, VERTICAL_PADDING) with corners this round.
constexpr float kTagMaxWidth = 298.0f;
constexpr float kTagLineGap = 3.0f;
constexpr float kTagPaddingX = 16.0f;
constexpr float kTagPaddingY = 12.0f;
constexpr float kTagCorner = 6.0f;
// Chat in a name tag: lines no wider than HUD_TEXT_MAX_WIDTH, this far in
// from the bubble's left (HORIZONTAL_PADDING / 2, and one); the header band
// this much taller than its lines (VERTICAL_PADDING / 3).
constexpr float kChatMaxWidth = 190.0f;
constexpr float kChatIndent = 9.0f;
constexpr float kHeaderPadding = 4.0f;
// A voice indicator: its middle this far over the bubble, its dot's radius,
// and the bars at each side: how wide, how far apart, and how tall the
// first gets and each further one more.
constexpr float kVoiceRaise = 13.0f;
constexpr float kVoiceDot = 3.0f;
constexpr float kVoiceBarWidth = 3.0f;
constexpr float kVoiceBarStep = 5.0f;
constexpr int kVoiceBars = 3;
constexpr float kVoiceBarHeight = 9.0f;
constexpr float kVoiceBarTaller = 5.0f;

struct LabelVertex
{
    glm::vec4 position; // clip space
    glm::vec2 uv;
    uint32_t color;     // RGBA8
    uint32_t flags = 0; // kColorGlyph: the atlas's colors, not `color`'s
};
static_assert(sizeof(LabelVertex) == 32);

// A glyph drawn in its own colors (an emoji's), only faded by its vertex
// color's alpha.
constexpr uint32_t kColorGlyph = 1;

uint32_t packColor(const glm::vec4& c)
{
    auto byte = [](float v)
    { return static_cast<uint32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    return byte(c.r) | byte(c.g) << 8 | byte(c.b) << 16 | byte(c.a) << 24;
}

// How strong a label's drop shadow is: none for dark text, full for light
// (LLFontGL::render: by HSL lightness, 0.35 to 0.6).
float shadowStrength(const glm::vec4& color)
{
    const float lightness =
        0.5f * (std::max({color.r, color.g, color.b}) + std::min({color.r, color.g, color.b}));
    return std::clamp((lightness - 0.35f) / 0.25f, 0.0f, 1.0f);
}

struct Placed
{
    const Label* label = nullptr;
    glm::vec2 pixel{0.0f}; // the point on screen (whole pixels, y down)
    float depth = 0.0f;
    float distance = 0.0f; // for drawing far ones first
};

} // namespace

void Renderer::uploadLabels(SDL_GPUCommandBuffer* commands, const Scene& scene,
                            const Camera& camera, const glm::mat4& viewProjection, uint32_t width,
                            uint32_t height)
{
    labelVertices_ = 0;
    labelPanelsFirst_ = 0;
    hudLabelFirst_.assign(scene.hud.surfaces.size(), 0);
    hudLabelCount_.assign(scene.hud.surfaces.size(), 0);
    labelImages_.clear();
    labelPicks_.clear();
    labelViewProjection_ = viewProjection;
    labelSize_ = glm::vec2(static_cast<float>(width), static_cast<float>(height));
    labelEye_ = scene.camera.position;
    if((scene.labels.empty() && scene.panels.empty() && scene.pointerLines.empty()) || width == 0 ||
       height == 0)
    {
        return;
    }
    if(fonts_.empty())
    {
        fonts_ = text::FontStack::builtin();
        if(fonts_.empty())
        {
            log::error("loading the built-in fonts failed");
            return;
        }
    }
    if(!glyphs_)
    {
        glyphs_ = std::make_unique<text::GlyphAtlas>(kAtlasSize);
    }
    if(!glyphTexture_)
    {
        SDL_GPUTextureCreateInfo info = {};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = kAtlasSize;
        info.height = kAtlasSize;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        glyphTexture_ = SDL_CreateGPUTexture(device_, &info);
        SDL_GPUTransferBufferCreateInfo transfer = {};
        transfer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        transfer.size = kAtlasSize * kAtlasSize * 4;
        glyphTransfer_ = SDL_CreateGPUTransferBuffer(device_, &transfer);
        if(!glyphTexture_ || !glyphTransfer_)
        {
            log::error("creating the glyph atlas failed: {}", SDL_GetError());
            return;
        }
    }

    // Where each label is on screen: scene ones in front of the camera,
    // far ones first; then the HUD's.
    // In pixels of the view, or of the HUD image for the HUD's labels (its
    // own size: Hud::imageSize).
    const glm::vec2 viewSize(static_cast<float>(width), static_cast<float>(height));
    // Each HUD surface's: its image's size, and HUD space to it.
    const size_t hudSurfaces = scene.hud.surfaces.size();
    std::vector<glm::vec2> hudSizes(hudSurfaces);
    std::vector<glm::mat4> hudViewProjections(hudSurfaces);
    for(size_t h = 0; h < hudSurfaces; h++)
    {
        hudSizes[h] = glm::vec2(scene.hud.imageSize(scene.hud.surfaces[h]));
        hudViewProjections[h] = Renderer::hudViewProjection(scene.hud, scene.hud.surfaces[h]);
    }
    glm::vec2 size = viewSize;
    std::vector<Placed> world;
    std::vector<Placed> hud;
    for(const Label& label : scene.labels)
    {
        if(label.lines.empty() || (label.hud && label.hudSurface >= hudSurfaces))
        {
            continue;
        }
        const glm::vec4 clip =
            (label.hud ? hudViewProjections[label.hudSurface] : viewProjection) *
            glm::vec4(label.position, 1.0f);
        if(clip.w <= 1e-6f)
        {
            continue;
        }
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if(!label.hud && (ndc.z < 0.0f || ndc.z > 1.0f))
        {
            continue;
        }
        Placed p;
        p.label = &label;
        p.pixel = glm::round(glm::vec2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f) *
                             (label.hud ? hudSizes[label.hudSurface] : viewSize));
        p.depth = label.hud || label.overAll ? 0.0f : ndc.z;
        // The HUD looks along +X; those over all are drawn last.
        p.distance = label.overAll ? 0.0f : label.hud ? label.position.x : clip.w;
        (label.hud ? hud : world).push_back(p);
    }
    auto farFirst = [](const Placed& a, const Placed& b) { return a.distance > b.distance; };
    std::sort(world.begin(), world.end(), farFirst);
    // The HUD's by surface (each one's drawn into its own image), then
    // far first.
    std::sort(hud.begin(), hud.end(),
              [&](const Placed& a, const Placed& b)
              {
                  return a.label->hudSurface != b.label->hudSurface
                             ? a.label->hudSurface < b.label->hudSurface
                             : farFirst(a, b);
              });

    // Quads (bubbles, then for each glyph a shadow quad and its own), from
    // pixels to clip space. Should the atlas fill up, it's cleared and every
    // label laid out again.
    std::vector<LabelVertex> vertices;
    // Where a pixel goes in clip space: on screen (labels), or on the panel
    // being laid out (over everything but what's in front: kPanelDepth).
    const Panel* panel = nullptr;
    glm::mat4 panelToClip(1.0f);
    // The view's roll (the head tilted, in a headset): how far the world's
    // up is turned on screen from the view's (clockwise, as pixels go, y
    // down); the world's labels turned as much about their points, upright.
    float roll = 0.0f;
    {
        const glm::vec3 forward = glm::normalize(camera.target - camera.position);
        const glm::vec3 up = glm::normalize(camera.up);
        const glm::vec3 right = glm::normalize(glm::cross(forward, up));
        const glm::vec3 worldUp(0.0f, 0.0f, 1.0f);
        const glm::vec3 onScreen = worldUp - forward * glm::dot(worldUp, forward);
        if(glm::length(onScreen) > 0.1f) // (not looking straight up or down)
        {
            roll = std::atan2(glm::dot(onScreen, right), glm::dot(onScreen, up));
        }
    }
    const glm::vec2 turn(std::cos(roll), std::sin(roll));
    std::optional<glm::vec2> turnedAbout; // the label being laid out's point
    auto toClip = [&](glm::vec2 pixel, float depth)
    {
        if(!panel)
        {
            if(turnedAbout)
            {
                const glm::vec2 d = pixel - *turnedAbout;
                pixel = *turnedAbout +
                        glm::vec2(turn.x * d.x - turn.y * d.y, turn.y * d.x + turn.x * d.y);
            }
            const glm::vec2 ndc = pixel / size * 2.0f - 1.0f;
            return glm::vec4(ndc.x, -ndc.y, depth, 1.0f); // clip space y is up
        }
        const glm::vec2 local =
            glm::vec2(pixel.x - panel->size.x * 0.5f, panel->size.y * 0.5f - pixel.y) *
            panel->metersPerPixel;
        // Just behind what's in front (VR's controllers), over the rest.
        glm::vec4 clip = panelToClip * glm::vec4(local, 0.0f, 1.0f);
        clip.z = kPanelDepth * clip.w;
        return clip;
    };
    auto quad = [&](glm::vec2 topLeft, glm::vec2 extent, glm::vec2 uv0, glm::vec2 uv1,
                    uint32_t color, float depth, uint32_t flags = 0)
    {
        const LabelVertex v00{toClip(topLeft, depth), uv0, color, flags};
        const LabelVertex v10{
            toClip({topLeft.x + extent.x, topLeft.y}, depth), {uv1.x, uv0.y}, color, flags};
        const LabelVertex v01{
            toClip({topLeft.x, topLeft.y + extent.y}, depth), {uv0.x, uv1.y}, color, flags};
        const LabelVertex v11{toClip(topLeft + extent, depth), uv1, color, flags};
        vertices.insert(vertices.end(), {v00, v10, v11, v00, v11, v01});
    };
    // A rounded box: the disc's quarters at the corners (the bottom ones
    // square if not `roundBottom`), its middle texel stretched over the rest.
    auto box = [&](glm::vec2 topLeft, glm::vec2 extent, uint32_t color, float depth,
                   bool roundBottom, float radius = kTagCorner)
    {
        const text::Glyph* disc = glyphs_->disc(radius);
        if(!disc)
        {
            return false;
        }
        const float texel = 1.0f / static_cast<float>(kAtlasSize);
        const float c = std::min({std::floor(disc->size.x * 0.5f), std::floor(extent.x * 0.5f),
                                  std::floor(extent.y * 0.5f)});
        const glm::vec2 mid = (disc->uv0 + disc->uv1) * 0.5f;
        const glm::vec2 near0 = disc->uv0;
        const glm::vec2 near1 = disc->uv0 + glm::vec2(c * texel);
        const glm::vec2 far0 = disc->uv1 - glm::vec2(c * texel);
        const glm::vec2 far1 = disc->uv1;
        const glm::vec2 corner(c);
        const glm::vec2 bottomRight = topLeft + extent;
        quad(topLeft, corner, near0, near1, color, depth);
        quad({bottomRight.x - c, topLeft.y}, corner, {far0.x, near0.y}, {far1.x, near1.y}, color,
             depth);
        if(roundBottom)
        {
            quad({topLeft.x, bottomRight.y - c}, corner, {near0.x, far0.y}, {near1.x, far1.y},
                 color, depth);
            quad(bottomRight - corner, corner, far0, far1, color, depth);
        }
        else
        {
            quad({topLeft.x, bottomRight.y - c}, corner, mid, mid, color, depth);
            quad(bottomRight - corner, corner, mid, mid, color, depth);
        }
        quad({topLeft.x + c, topLeft.y}, {extent.x - 2.0f * c, c}, mid, mid, color, depth);
        quad({topLeft.x + c, bottomRight.y - c}, {extent.x - 2.0f * c, c}, mid, mid, color, depth);
        quad({topLeft.x, topLeft.y + c}, {extent.x, extent.y - 2.0f * c}, mid, mid, color, depth);
        return true;
    };
    struct Laid
    {
        text::TextLayout layout;
        const LabelLine* line = nullptr;
    };
    // Panels (their boxes, then their text, each block centered where it
    // says, then what's over it), then the pointers' lines; all over the scene.
    // A panel's box: rounded (as name tags), or square.
    auto panelBox = [&](const Panel::Box& b)
    {
        const uint32_t color = packColor(b.color);
        if(b.corner >= 1.0f)
        {
            return box(b.topLeft, b.extent, color, 0.0f, true, b.corner);
        }
        if(const text::Glyph* disc = glyphs_->disc(kTagCorner))
        {
            const glm::vec2 mid = (disc->uv0 + disc->uv1) * 0.5f;
            quad(b.topLeft, b.extent, mid, mid, color, 0.0f);
            return true;
        }
        return false;
    };
    // A piece of a ring (Panel::Wedge): rows from inside out (a softening
    // pixel's fade, the inner edge, the outer, its fade), columns along the
    // arc (the same at each end, unless it goes all the way round).
    auto panelWedge = [&](const Panel::Wedge& w)
    {
        const text::Glyph* disc = glyphs_->disc(kTagCorner);
        if(!disc)
        {
            return false;
        }
        const glm::vec2 mid = (disc->uv0 + disc->uv1) * 0.5f;
        const float span = w.to - w.from;
        if(span <= 0.0f || w.outer <= w.inner)
        {
            return true;
        }
        constexpr float kSoft = 1.0f; // pixels
        const bool round = span >= glm::two_pi<float>() - 1e-4f;
        const int steps =
            std::max(1, static_cast<int>(std::ceil(span / glm::two_pi<float>() * 128.0f)));
        const float radii[4] = {std::max(w.inner - kSoft, 0.0f), w.inner, w.outer, w.outer + kSoft};
        const float rowAlpha[4] = {w.inner >= kSoft ? 0.0f : 1.0f, 1.0f, 1.0f, 0.0f};
        const glm::vec4* rowColor[4] = {&w.innerColor, &w.innerColor, &w.outerColor, &w.outerColor};
        const int columns = round ? steps + 1 : steps + 3;
        std::vector<LabelVertex> grid;
        grid.reserve(static_cast<size_t>(4 * columns));
        for(int row = 0; row < 4; row++)
        {
            const float r = radii[row];
            const float soft = kSoft / std::max(r, kSoft); // the fade's angle there
            for(int column = 0; column < columns; column++)
            {
                float angle = 0.0f;
                float alpha = rowAlpha[row];
                if(round)
                {
                    angle = w.from + span * static_cast<float>(column) / static_cast<float>(steps);
                }
                else if(column == 0)
                {
                    angle = w.from - soft;
                    alpha = 0.0f;
                }
                else if(column == columns - 1)
                {
                    angle = w.to + soft;
                    alpha = 0.0f;
                }
                else
                {
                    angle =
                        w.from + span * static_cast<float>(column - 1) / static_cast<float>(steps);
                }
                glm::vec4 color = *rowColor[row];
                color.a *= alpha;
                const glm::vec2 pixel = w.center + glm::vec2(std::cos(angle), -std::sin(angle)) * r;
                grid.push_back({toClip(pixel, 0.0f), mid, packColor(color), 0});
            }
        }
        for(int row = 0; row < 3; row++)
        {
            for(int column = 0; column + 1 < columns; column++)
            {
                const LabelVertex& a = grid[static_cast<size_t>(row * columns + column)];
                const LabelVertex& b = grid[static_cast<size_t>(row * columns + column + 1)];
                const LabelVertex& c = grid[static_cast<size_t>((row + 1) * columns + column)];
                const LabelVertex& d = grid[static_cast<size_t>((row + 1) * columns + column + 1)];
                vertices.insert(vertices.end(), {a, b, d, a, d, c});
            }
        }
        return true;
    };
    auto drawPanels = [&]
    {
        bool done = true;
        for(const Panel& p : scene.panels)
        {
            panel = &p;
            panelToClip = viewProjection * p.frame;
            if(p.image)
            {
                const uint32_t first = static_cast<uint32_t>(vertices.size());
                quad(glm::vec2(0.0f), p.size, glm::vec2(0.0f), glm::vec2(1.0f), 0xffffffffu, 0.0f);
                labelImages_.push_back({first, 6, p.image});
            }
            for(const Panel::Wedge& w : p.wedges)
            {
                done = panelWedge(w) && done;
            }
            for(const Panel::Box& b : p.boxes)
            {
                done = panelBox(b) && done;
            }
            for(const Panel::Text& t : p.texts)
            {
                text::LayoutOptions options;
                options.pixelSize = t.pixels;
                options.align = text::Align::Center;
                if(t.maxWidth > 0.0f)
                {
                    options.maxWidth = t.maxWidth;
                }
                const text::TextLayout layout = text::layoutText(*glyphs_, fonts_, t.text, options);
                done = done && layout.complete;
                const uint32_t color = packColor(t.color);
                const uint32_t white = packColor(glm::vec4(1.0f, 1.0f, 1.0f, t.color.a));
                const glm::vec2 origin = t.center - layout.size * 0.5f;
                if(t.shadow)
                {
                    // Soft: two steps down and right, each half dark.
                    const uint32_t shade = packColor(glm::vec4(0.0f, 0.0f, 0.0f, t.color.a * 0.5f));
                    for(const float step : {1.0f, 2.0f})
                    {
                        for(const text::PlacedGlyph& g : layout.glyphs)
                        {
                            if(!g.color)
                            {
                                quad(origin + g.position + glm::vec2(step), g.size, g.uv0, g.uv1,
                                     shade, 0.0f);
                            }
                        }
                    }
                }
                for(const text::PlacedGlyph& g : layout.glyphs)
                {
                    quad(origin + g.position, g.size, g.uv0, g.uv1, g.color ? white : color, 0.0f,
                         g.color ? kColorGlyph : 0);
                }
            }
            for(const Panel::Box& b : p.over)
            {
                done = panelBox(b) && done;
            }
        }
        panel = nullptr;
        const text::Glyph* disc = glyphs_->disc(kTagCorner);
        if(!disc)
        {
            return false;
        }
        const glm::vec2 mid = (disc->uv0 + disc->uv1) * 0.5f;
        for(const PointerLine& l : scene.pointerLines)
        {
            glm::vec4 a = viewProjection * glm::vec4(l.from, 1.0f);
            glm::vec4 b = viewProjection * glm::vec4(l.to, 1.0f);
            // Cut at a little in front of the eye.
            constexpr float kNear = 0.01f;
            if(a.w < kNear && b.w < kNear)
            {
                continue;
            }
            const bool endSeen = b.w >= kNear;
            if(a.w < kNear)
            {
                a = glm::mix(a, b, (kNear - a.w) / (b.w - a.w));
            }
            else if(b.w < kNear)
            {
                b = glm::mix(b, a, (kNear - b.w) / (a.w - b.w));
            }
            const glm::vec2 pa = glm::vec2(a) / a.w * size * 0.5f;
            const glm::vec2 pb = glm::vec2(b) / b.w * size * 0.5f;
            const glm::vec2 along = pb - pa;
            const uint32_t color = packColor(l.color);
            if(glm::length(along) > 1e-3f)
            {
                // Across it, half its width, from pixels to clip space (by w).
                const glm::vec2 across = glm::vec2(-along.y, along.x) / glm::length(along) *
                                         l.pixels * 0.5f / size * 2.0f;
                auto at = [&](const glm::vec4& c, float side)
                {
                    return glm::vec4(c.x + across.x * side * c.w, c.y + across.y * side * c.w, 0.0f,
                                     c.w);
                };
                const LabelVertex a0{at(a, -1.0f), mid, color};
                const LabelVertex a1{at(a, 1.0f), mid, color};
                const LabelVertex b0{at(b, -1.0f), mid, color};
                const LabelVertex b1{at(b, 1.0f), mid, color};
                vertices.insert(vertices.end(), {a0, a1, b1, a0, b1, b0});
            }
            if(l.dot > 0.0f && endSeen)
            {
                // A disc, its size in pixels, around the end.
                const text::Glyph* d = glyphs_->disc(std::round(l.dot * 0.5f));
                if(!d)
                {
                    done = false;
                    continue;
                }
                const glm::vec2 half = glm::vec2(l.dot * 0.5f) / size * 2.0f;
                auto corner = [&](float x, float y)
                { return glm::vec4(b.x + half.x * x * b.w, b.y + half.y * y * b.w, 0.0f, b.w); };
                const LabelVertex c00{corner(-1, 1), d->uv0, color};
                const LabelVertex c10{corner(1, 1), {d->uv1.x, d->uv0.y}, color};
                const LabelVertex c01{corner(-1, -1), {d->uv0.x, d->uv1.y}, color};
                const LabelVertex c11{corner(1, -1), d->uv1, color};
                vertices.insert(vertices.end(), {c00, c10, c11, c00, c11, c01});
            }
        }
        return done;
    };
    std::vector<Laid> laid;
    bool complete = true;
    // A line's glyphs (each after its shadow), its block's top left at `origin`.
    auto glyphQuads = [&](const Laid& l, glm::vec2 origin, float depth)
    {
        const glm::vec4& color = l.line->color;
        const float strength = shadowStrength(color);
        const uint32_t textColor = packColor(color);
        const uint32_t white = packColor(glm::vec4(1.0f, 1.0f, 1.0f, color.a));
        const uint32_t shadowColor = packColor(glm::vec4(0.0f, 0.0f, 0.0f, color.a * strength));
        for(const text::PlacedGlyph& g : l.layout.glyphs)
        {
            const glm::vec2 topLeft = origin + g.position;
            if(strength > 0.0f)
            {
                quad(topLeft + glm::vec2(1.0f, 1.0f), g.size, g.uv0, g.uv1, shadowColor, depth);
            }
            quad(topLeft, g.size, g.uv0, g.uv1, g.color ? white : textColor, depth,
                 g.color ? kColorGlyph : 0);
        }
    };
    // Floating text: lines stacked up from the last, whose baseline is
    // kTextBaseline above the point.
    auto floatingText = [&](const Placed& p)
    {
        float baseline = p.pixel.y - kTextBaseline;
        for(auto it = laid.rbegin(); it != laid.rend(); ++it)
        {
            const text::TextLayout& layout = it->layout;
            const float top =
                baseline - layout.ascent - layout.lineHeight * static_cast<float>(layout.lines - 1);
            glyphQuads(*it, {p.pixel.x - std::floor(layout.size.x * 0.5f), top}, p.depth);
            baseline = top + layout.ascent - layout.lineHeight;
        }
    };
    auto voiceMark = [&](const VoiceMark& mark, glm::vec2 middle, float depth)
    {
        // Each piece on a dark one a pixel larger, to show on light too.
        const auto piece = [&](glm::vec2 center, glm::vec2 extent, float radius, float alpha)
        {
            const glm::vec2 topLeft = glm::floor(center - extent * 0.5f);
            const float a = mark.color.a * alpha;
            complete = box(topLeft - 1.0f, extent + 2.0f, packColor({0.0f, 0.0f, 0.0f, a * 0.5f}),
                           depth, true, radius + 1.0f) &&
                       box(topLeft, extent, packColor(glm::vec4(glm::vec3(mark.color), a)), depth,
                           true, radius) &&
                       complete;
        };
        piece(middle, glm::vec2(2.0f * kVoiceDot + 1.0f), kVoiceDot, 1.0f);
        for(int i = 0; i < kVoiceBars; i++)
        {
            const float n = static_cast<float>(i);
            const float on =
                std::clamp(mark.level * static_cast<float>(kVoiceBars) - n, 0.0f, 1.0f);
            if(on <= 0.0f)
            {
                break;
            }
            const float tall = kVoiceBarHeight + kVoiceBarTaller * n;
            const float half = std::round(kVoiceBarWidth + (tall - kVoiceBarWidth) * on) * 0.5f;
            const float odd = 2.0f * std::floor(half) + 1.0f; // centered on a pixel
            const float x = kVoiceDot + kVoiceBarStep * (n + 1.0f);
            for(const float side : {-x, x})
            {
                piece(middle + glm::vec2(side, 0.0f), {kVoiceBarWidth, odd}, 1.0f, on);
            }
        }
    };
    // A name tag: the bubble (and its header band), then lines from the top
    // down (LLHUDNameTag::renderText): a header's baseline a line below the
    // one before, other lines' a line and the gap below.
    auto nameTag = [&](const Placed& p)
    {
        const Label& label = *p.label;
        float widest = 0.0f;
        float headers = 0.0f;
        float textHeight = 0.0f;
        for(const Laid& l : laid)
        {
            widest = std::max(widest, l.layout.size.x);
            if(l.line->header)
            {
                headers += l.layout.size.y;
                textHeight += l.layout.size.y;
            }
            else
            {
                textHeight += l.layout.size.y + kTagLineGap;
            }
        }
        if(textHeight > headers)
        {
            textHeight -= kTagLineGap; // none under the last line
        }
        const glm::vec2 extent(std::ceil(widest + kTagPaddingX),
                               std::round(textHeight + kTagPaddingY));
        const float bottom = p.pixel.y - std::round(label.raise);
        const glm::vec2 topLeft(p.pixel.x - std::floor(extent.x * 0.5f), bottom - extent.y);
        if(label.background.a > 0.0f)
        {
            complete = box(topLeft, extent, packColor(label.background), p.depth, true) && complete;
        }
        if(headers > 0.0f && label.headerBackground.a > 0.0f)
        {
            complete = box(topLeft, {extent.x, std::round(headers + kHeaderPadding)},
                           packColor(label.headerBackground), p.depth, false) &&
                       complete;
        }
        if(label.voice)
        {
            voiceMark(*label.voice, {p.pixel.x + 0.5f, topLeft.y - kVoiceRaise + 0.5f}, p.depth);
        }
        if(label.pickId != 0 && !label.hud)
        {
            labelPicks_.push_back({label.pickId, label.position, topLeft, topLeft + extent});
        }
        float y = topLeft.y; // the latest baseline
        for(const Laid& l : laid)
        {
            const text::TextLayout& layout = l.layout;
            const bool left = label.alignLeft && !l.line->header;
            const float x =
                left ? topLeft.x + kChatIndent : p.pixel.x - std::floor(layout.size.x * 0.5f);
            // Its first baseline (a line's textHeight includes the gap).
            y += layout.lineHeight;
            glyphQuads(l, {x, y - layout.ascent}, p.depth);
            y += layout.lineHeight * static_cast<float>(layout.lines - 1);
        }
    };
    auto build = [&]
    {
        vertices.clear();
        labelPicks_.clear();
        labelImages_.clear();
        std::vector<bool> hudSeen(hudSurfaces, false);
        complete = true;
        for(const auto* list : {&world, &hud})
        {
            size = viewSize;
            for(const Placed& p : *list)
            {
                const Label& label = *p.label;
                turnedAbout = list == &world && std::abs(roll) > 1e-3f ? std::optional(p.pixel)
                                                                       : std::nullopt;
                if(list == &hud)
                {
                    const uint16_t h = label.hudSurface;
                    size = hudSizes[h]; // laid out in its surface's pixels
                    if(!hudSeen[h])
                    {
                        hudSeen[h] = true;
                        hudLabelFirst_[h] = static_cast<uint32_t>(vertices.size());
                    }
                }
                const bool tag = label.style == Label::Style::NameTag;
                laid.clear();
                for(const LabelLine& line : label.lines)
                {
                    if(line.text.empty() || line.color.a <= 0.0f)
                    {
                        continue;
                    }
                    text::LayoutOptions options;
                    options.pixelSize = line.points * (96.0f / 72.0f);
                    options.align =
                        label.alignLeft && !line.header ? text::Align::Left : text::Align::Center;
                    options.skipEmptyLines = true;
                    options.maxWidth = !tag                              ? kTextMaxWidth
                                       : label.alignLeft && !line.header ? kChatMaxWidth
                                                                         : kTagMaxWidth;
                    // Name tag lines (but headers) are a gap apart, even
                    // when one wraps.
                    options.lineGap = tag && !line.header ? kTagLineGap : 0.0f;
                    text::TextLayout layout =
                        text::layoutText(*glyphs_, fonts_, line.text, options);
                    complete = complete && layout.complete;
                    if(layout.lines > 0)
                    {
                        laid.push_back({std::move(layout), &line});
                    }
                }
                if(laid.empty())
                {
                    continue;
                }
                if(tag)
                {
                    nameTag(p);
                }
                else
                {
                    floatingText(p);
                }
                if(list == &hud)
                {
                    hudLabelCount_[label.hudSurface] =
                        static_cast<uint32_t>(vertices.size()) - hudLabelFirst_[label.hudSurface];
                }
            }
            turnedAbout.reset(); // (not the panels, nor the HUD's)
            if(list == &world)
            {
                labelPanelsFirst_ = static_cast<uint32_t>(vertices.size());
                complete = drawPanels() && complete;
                labelVertices_ = static_cast<uint32_t>(vertices.size());
            }
        }
        return complete;
    };
    if(!build())
    {
        glyphs_->clear();
        build();
    }
    if(vertices.empty())
    {
        return;
    }

    const auto bytes = static_cast<uint32_t>(vertices.size() * sizeof(LabelVertex));
    if(!reserve(labelBuffer_, bytes, SDL_GPU_BUFFERUSAGE_VERTEX))
    {
        labelVertices_ = 0;
        std::ranges::fill(hudLabelFirst_, 0u);
        std::ranges::fill(hudLabelCount_, 0u);
        return;
    }
    void* mapped = SDL_MapGPUTransferBuffer(device_, labelBuffer_.transfer, true);
    std::memcpy(mapped, vertices.data(), bytes);
    SDL_UnmapGPUTransferBuffer(device_, labelBuffer_.transfer);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    const SDL_GPUTransferBufferLocation source = {labelBuffer_.transfer, 0};
    const SDL_GPUBufferRegion destination = {labelBuffer_.buffer.get(), 0, bytes};
    SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    // Glyphs new to the atlas: the rows they're in.
    if(const auto rows = glyphs_->takeChanged())
    {
        const uint32_t offset = rows->y * kAtlasSize * 4;
        const uint32_t count = rows->height * kAtlasSize * 4;
        auto* staging =
            static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, glyphTransfer_, true));
        std::memcpy(staging, glyphs_->pixels().data() + offset, count);
        SDL_UnmapGPUTransferBuffer(device_, glyphTransfer_);
        SDL_GPUTextureTransferInfo from = {};
        from.transfer_buffer = glyphTransfer_;
        from.pixels_per_row = kAtlasSize;
        from.rows_per_layer = rows->height;
        SDL_GPUTextureRegion to = {};
        to.texture = glyphTexture_;
        to.y = rows->y;
        to.w = kAtlasSize;
        to.h = rows->height;
        to.d = 1;
        SDL_UploadToGPUTexture(copy, &from, &to, false);
    }
    SDL_EndGPUCopyPass(copy);
}

void Renderer::drawLabels(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target, bool hud,
                          size_t hudSurface, LabelPart part)
{
    if(hud && hudSurface >= hudLabelCount_.size())
    {
        return;
    }
    // The view's: from the start, or its panels'; up to its end, or theirs.
    const uint32_t from = hud || part != LabelPart::Panels ? 0 : labelPanelsFirst_;
    const uint32_t to = hud || part != LabelPart::Labels ? labelVertices_ : labelPanelsFirst_;
    const uint32_t count = hud ? hudLabelCount_[hudSurface] : to - from;
    if(count == 0 || !target || !glyphTexture_)
    {
        return;
    }
    SDL_GPUColorTargetInfo color = {};
    color.texture = target;
    color.load_op = SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depth = {};
    depth.texture = depthTarget_;
    depth.load_op = SDL_GPU_LOADOP_LOAD;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color, 1, hud ? nullptr : &depth);
    const SDL_GPUBufferBinding vertices = {labelBuffer_.buffer.get(), 0};
    SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
    // The glyphs (and boxes) from `first` up to `end`.
    auto glyphRun = [&](uint32_t first, uint32_t end)
    {
        if(end <= first)
        {
            return;
        }
        SDL_BindGPUGraphicsPipeline(pass, hud ? pipelines_->hudLabel : pipelines_->label);
        const SDL_GPUTextureSamplerBinding glyphs = {glyphTexture_, pipelines_->clampSampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &glyphs, 1);
        SDL_DrawGPUPrimitives(pass, end - first, 1, first, 0);
    };
    const uint32_t start = hud ? hudLabelFirst_[hudSurface] : from;
    uint32_t at = start;
    if(!hud)
    {
        // Panels' images (only among the view's), each in its place.
        for(const LabelImage& image : labelImages_)
        {
            if(image.first < from || image.first + image.count > to)
            {
                continue;
            }
            glyphRun(at, image.first);
            SDL_BindGPUGraphicsPipeline(pass, pipelines_->panelImage);
            const SDL_GPUTextureSamplerBinding binding = {image.texture, pipelines_->clampSampler};
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            SDL_DrawGPUPrimitives(pass, image.count, 1, image.first, 0);
            at = image.first + image.count;
        }
    }
    glyphRun(at, start + count);
    SDL_EndGPURenderPass(pass);
}

} // namespace viewer::render
