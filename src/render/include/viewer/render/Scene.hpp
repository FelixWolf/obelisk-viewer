#pragma once

// What to draw this frame. Built by the caller every frame (cheap: it only
// refers to meshes, textures and materials owned elsewhere).
//
// Coordinates follow Second Life: right-handed, X east, Y north, Z up, meters.

#include "viewer/render/Frustum.hpp"
#include "viewer/render/Material.hpp"
#include "viewer/render/Mesh.hpp"
#include "viewer/render/OcclusionMap.hpp"

#include <SDL3/SDL_gpu.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace viewer::render
{

struct Camera
{
    glm::vec3 position{0.0f, -10.0f, 5.0f};
    glm::vec3 target{0.0f};
    glm::vec3 up{0.0f, 0.0f, 1.0f};
    float verticalFov = 1.0472f; // radians
    // As the official viewer's (MIN_NEAR_PLANE): nearer cuts the avatar
    // open when the camera's close to it (a hand held in front of the body
    // sinks into it as its near side is cut away).
    float nearPlane = 0.1f;
    float farPlane = 1024.0f;
    // A headset's eye sees an off-center view: its edges, as the tangents of
    // their angles from the view axis (left, right, down, up; left and down
    // negative), stand in for verticalFov and the image's aspect.
    std::optional<glm::vec4> edges;

    glm::vec3 forward() const { return glm::normalize(target - position); }
    glm::mat4 view() const;
    // The edges' tangents for an image of this aspect (width / height).
    glm::vec4 tangents(float aspect) const;
    // Depth 0..1, near to far.
    glm::mat4 projection(float aspect) const;
};

// Second Life's atmosphere model ("windlight"): the sky is drawn from it,
// and surfaces are hazed by it with distance. Values are in the sky
// settings' own (roughly sRGB) units; see environment::SkySettings.
struct Atmosphere
{
    bool enabled = false;                       // off: a plain skyColor background, no haze
    glm::vec3 lightDirection{0.0f, 0.0f, 1.0f}; // towards the sun (or moon)
    glm::vec3 sunlight{0.73f, 0.78f, 0.9f};     // the settings' light color
    glm::vec3 ambient{0.25f};
    glm::vec3 blueHorizon{0.5f, 0.5f, 0.64f};
    glm::vec3 blueDensity{0.24f, 0.45f, 0.76f};
    float hazeHorizon = 0.19f;
    float hazeDensity = 0.7f;
    float densityMultiplier = 0.0001f;
    float distanceMultiplier = 0.8f;
    float maxY = 1605.0f;
    glm::vec3 glow{5.0f, 0.001f, -0.48f};
    float cloudShadow = 0.27f;
    float sunMoonGlow = 1.0f; // 1 while the sun is up
    bool sunUp = true;
    // The discs and stars.
    glm::vec3 sunDirection{0.0f, 0.0f, 1.0f};
    glm::vec3 moonDirection{0.0f, 0.0f, -1.0f};
    // Their textures (as the official viewer, a sun only with one: none by
    // default) and sizes (the settings' scales).
    const GpuTexture* sunTexture = nullptr;
    const GpuTexture* moonTexture = nullptr;
    float sunScale = 1.0f;
    float moonScale = 1.0f;
    float moonBrightness = 0.5f;
    // The sky's and the haze's brightness in linear light (the official
    // viewer's sky_hdr_scale): sqrt(gamma) x 2 for skies made for PBR (with a
    // probe ambiance), 1 for older ones.
    float skyHdrScale = 1.0f;
    float starBrightness = 0.0f; // 0..500ish, as the settings
    // Clouds: a noise texture (none: no clouds) and how it's used.
    const GpuTexture* clouds = nullptr;
    glm::vec3 cloudColor{0.41f};
    float cloudScale = 0.42f;
    glm::vec3 cloudPosDensity1{1.0f, 0.526f, 1.0f}; // xy: offset (scrolling), z: density
    float cloudVariance = 0.0f;
    glm::vec3 cloudPosDensity2{1.0f, 0.526f, 1.0f};
    float domeRadius = 15000.0f;
    float domeOffset = 0.96f;
};

struct Lighting
{
    // The light surfaces are lit by: the sun, or the moon at night.
    glm::vec3 sunDirection = glm::normalize(glm::vec3(0.4f, 0.3f, 0.8f)); // towards it
    glm::vec3 sunColor{3.0f, 2.85f, 2.6f};                                // linear
    glm::vec3 skyAmbient{0.35f, 0.45f, 0.6f};                             // linear
    glm::vec3 groundAmbient{0.15f, 0.13f, 0.1f};
    glm::vec3 skyColor{0.45f, 0.6f, 0.85f}; // background when there's no atmosphere
    // Exposure: this setting times the dynamic exposure, which goes from
    // exposureMax for a dark view to exposureMin for a bright one.
    float exposure = 1.0f;
    float exposureMin = 1.0f;
    float exposureMax = 1.0f;
    // How much of the tonemapped color, the rest linear (the official viewer's
    // RenderTonemapMix).
    float tonemapMix = 0.7f;
    // The sky's reflection probe ambiance: how much of the ambient light
    // comes from the reflection probes. 0 for skies made before PBR, which
    // keep `skyAmbient` and `groundAmbient` ("classic mode").
    float probeAmbiance = 0.0f;
    // Shaded as before PBR ("classic mode", for skies made before it):
    // `sunColor` and the ambients are then the sky's sRGB colors, mixed in
    // sRGB by the shaders (atmosphere.glsl classicMode).
    bool classic = false;
    Atmosphere atmosphere;
};

// The depth (0 near, 1 far) in-front draws (ObjectDraw::inFront) are drawn
// within, from the eye; panels are just behind it (kPanelDepth), over the
// rest of the world.
inline constexpr float kInFrontDepth = 1e-4f;
inline constexpr float kPanelDepth = 2e-4f;

struct ObjectDraw
{
    const Mesh* mesh = nullptr;
    glm::mat4 transform{1.0f};
    std::variant<BlinnPhongMaterial, PbrMaterial> material;
    // Texture coordinate transform, rows of a 2x3 matrix applied to (u, v, 1).
    glm::vec3 uvRow0{1.0f, 0.0f, 0.0f};
    glm::vec3 uvRow1{0.0f, 1.0f, 0.0f};
    // Planar mapping: (u, v) from the vertex's position in meters on the
    // face's plane (llface.cpp planarProjection), not the mesh's own, before
    // the transform above. Unskinned draws only.
    bool planar = false;
    // Skinned meshes: joint matrices (relative to `transform`) the vertices'
    // joint indices refer to. Must stay valid until the frame is drawn.
    std::span<const glm::mat4> joints{};
    // Transparent rigged mesh is drawn after other transparent faces, worn
    // mesh grouped by the skeleton's owner (whatever identifies it; nearer
    // owners later) and, within one, by `layer` (higher first), then in
    // scene order: the official viewer's attachment draw order, since
    // distance can't tell layers of clothing apart.
    const void* wearer = nullptr;
    uint64_t layer = 0;
    // Out of view: drawn only into shadow maps and reflection probes.
    bool shadowOnly = false;
    // Not drawn into shadow maps (a shadowOnly draw casts its shadow
    // instead: our avatar in first person, its head shrunk in view only).
    bool castsShadow = true;
    // The snapshot camera (Scene::snapshot) sees our avatar whole in first
    // person: it draws a shadowOnly draw that's this (the whole avatar,
    // what's worn at the eyes), and not one that's firstPersonShrunk (the
    // avatar with its head shrunk, as the view sees it).
    bool cameraSees = false;
    bool firstPersonShrunk = false;
    // In front of everything in the view (VR's controllers: over the world
    // and the panels, which are over the world themselves): drawn in a
    // sliver of depth nearest the eye (kInFrontDepth). The snapshot camera
    // sees it where it is.
    bool inFront = false;
    // A HUD attachment: in HUD space (render::Hud), drawn only into its
    // surface's HUD image.
    bool hud = false;
    uint16_t hudSurface = 0; // the first: the main one
    // Worn by an avatar (a HUD attachment too).
    bool worn = false;
    // Picking (Scene::pick): what the pick reports for this draw; 0: rays
    // go through it. Pick-only draws are drawn nowhere else: faces that are
    // invisible but can still be clicked.
    uint64_t pickId = 0;
    bool pickOnly = false;
    // Only the transparent pick counts it (PickResult::transparent): a face
    // nothing of shows that isn't an invisible button.
    bool pickTransparentOnly = false;
    // A water exclusion surface (pickOnly too): not drawn, but where it's
    // in front of the water (above it) there's no water (RendererWater.cpp).
    bool waterExclusion = false;
    // Glow (the texture entry's): how much the face glows, a blurred halo
    // added over the view (RendererGlow.cpp).
    float glow = 0.0f;
    // >= 0: drawn only into that impostor slot's picture (Scene::impostors,
    // one being taken this frame), nowhere else.
    int32_t impostor = -1;
};

// Impostors (as the official viewer's, for avatars past the nearest few):
// a picture of the avatar, taken now and then from where the camera is,
// shown on a card where it stands. Pictures go in slots: kImpostorBigSlots
// of kImpostorBigSize square, then kImpostorSmallSlots of kImpostorSmallSize.
inline constexpr uint32_t kImpostorBigSlots = 16;
inline constexpr uint32_t kImpostorSmallSlots = 64;
inline constexpr uint32_t kImpostorBigSize = 320;
inline constexpr uint32_t kImpostorSmallSize = 160;
inline constexpr uint32_t kImpostorSlots = kImpostorBigSlots + kImpostorSmallSlots;
inline constexpr uint32_t impostorSlotSize(uint32_t slot)
{
    return slot < kImpostorBigSlots ? kImpostorBigSize : kImpostorSmallSize;
}

struct Impostor
{
    uint32_t slot = 0;
    // Its picture is taken again this frame, from the draws whose impostor
    // is this slot.
    bool capture = false;
    // The picture's camera (as taken, or to take): it frames a sphere
    // around the avatar from where the camera was.
    glm::mat4 captureViewProjection{1.0f};
    glm::vec3 eye{0.0f}; // where it's taken from
    // The card: where the picture's sphere center was, and the card's half
    // extents (right, up) there, facing where it was taken from. Shown at
    // `center` + `offset` (where the avatar is now).
    glm::vec3 center{0.0f};
    glm::vec3 right{0.0f};
    glm::vec3 up{0.0f};
    glm::vec3 offset{0.0f};
    // Picked (Scene::pick) as this where the card is, if it's nearer than
    // what's hit (0: not picked).
    uint64_t pickId = 0;
};

// What's along a ray: the nearest pickable draw (ObjectDraw::pickId) it
// meets, and where. A HUD point is tried first (HUDs are in front of
// everything). The answer comes a frame or two later (Renderer::takePick),
// tagged with the request's id; a request made while one is still on its way
// is skipped.
struct PickRequest
{
    uint64_t id = 0;
    glm::vec3 origin{0.0f};
    glm::vec3 direction{1.0f, 0.0f, 0.0f}; // unit length
    float maxDistance = 256.0f;
    std::optional<glm::vec2> hudPoint; // HUD space Y and Z (render::Hud)
    uint16_t hudSurface = 0;           // only that surface's HUDs (Hud::surfaces) count
};

struct PickHit
{
    uint64_t pickId = 0; // 0: nothing was hit
    bool hud = false;    // a HUD draw (positions in HUD space)
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f};
    glm::vec3 binormal{0.0f};
    glm::vec2 uv{0.0f}; // texture coordinates, after the face's transform
    glm::vec2 st{0.0f}; // the face's own coordinates
};

// What the ray hits as it's seen (see-through texels and wholly transparent
// faces let it through, but invisible buttons), and, as the official left
// click's transparent pick, counting every face whatever its alpha
// (ObjectDraw::pickTransparentOnly faces too): a press chooses between
// them (lltoolpie.cpp handleMouseDown).
struct PickResult : PickHit
{
    uint64_t request = 0;
    PickHit transparent;
};

struct TerrainDraw
{
    const Mesh* mesh = nullptr;
    glm::mat4 transform{1.0f};
    std::variant<TerrainBlinnPhongMaterial, TerrainPbrMaterial> material;
    bool shadowOnly = false; // out of view, but casts shadows
};

// Shadows from the sun (or moon): cascaded shadow maps, each covering a
// wider slice of the view (the renderer works them out from the camera).
struct Shadows
{
    bool enabled = false;
    glm::vec3 towardLight{0.0f, 0.0f, 1.0f};
    float distance = 128.0f; // shadows end this far from the camera
};

// Reflections (and, on skies made for PBR, ambient light) from reflection
// probes, as the official viewer's: a default probe (the sky and terrain,
// captured above the camera) and local probes (Scene::probes), cubes of
// everything around them, which surfaces inside take their light from.
struct Reflections
{
    bool enabled = true;
    float updateSeconds = 2.0f;   // the default probe's (RenderDefaultProbeUpdatePeriod)
    float refreshSeconds = 10.0f; // a local probe's, at the soonest
    float nearClip = 1.0f;        // meters; the default probe's (getNearClip)
    float aboveCamera = 64.0f;    // the default probe's height over the camera
    float drawDistance = 64.0f;   // captures reach this far (RenderReflectionProbeDrawDistance)
    // The probe face captured this frame (Renderer::nextProbeFace), if any:
    // out of view, what's in it is still listed (as shadowOnly draws).
    std::optional<Frustum> probeFace;
};

// HUD attachments: drawn into images of their own (as the official viewer
// draws them, unlit and alpha blended, through an orthographic camera), one
// for each surface they're shown on (ObjectDraw::hudSurface): over the
// screen, or on a panel in the world (in a headset, each HUD on a panel of
// its own). A surface sees all of HUD space, or only a rectangle of it
// (`crop`: a HUD's part of the screen), with only its own HUDs in it.
//
// HUD space is the official one: the camera looks along +X (nearer is
// smaller X), +Y is left and +Z up; the screen is 1 unit tall and `aspect`
// wide at zoom 1, centered on the origin.
struct HudSurface
{
    enum class Placement : uint8_t
    {
        Screen, // over the view, as the official viewer
        World,  // on a panel in the scene
        Hidden, // not drawn (nor pointed at)
        // Over a headset's whole view (each eye's), the screen stretched to
        // fill it: under the panels (menus), over the world and its labels.
        // Not pointed at.
        Eyes,
    };
    Placement placement = Placement::Hidden;
    // The rectangle of HUD space it sees (Y and Z, low to high; nothing:
    // the whole screen).
    struct Rect
    {
        glm::vec2 min{0.0f};
        glm::vec2 max{0.0f};
        glm::vec2 center() const { return (min + max) * 0.5f; }
        glm::vec2 extent() const { return max - min; }
    };
    std::optional<Rect> crop;
    // Placement::World: the panel's frame (its center; +Y left, +Z up, faced
    // from -X, as HUD space) and its height in meters (as wide as what it
    // sees is, for that).
    glm::mat4 panel{1.0f};
    float panelHeight = 0.3f;
};

struct Hud
{
    float aspect = 1.0f; // width over height of the screen
    float zoom = 1.0f;
    float pixelHeight = 1080.0f; // the screen's height in pixels (for texture sizes)
    // Placement::Eyes: how much wider than the headset's display each eye
    // is drawn, a side (a fraction of the display; Headset::prepare's
    // overscan), so the screen fills what's shown, not what's drawn.
    float eyesOverscan = 0.0f;
    // The first is the main one (over the screen on the desktop).
    std::vector<HudSurface> surfaces{
        HudSurface{HudSurface::Placement::Screen, std::nullopt, glm::mat4(1.0f), 0.3f}};

    // The screen in HUD space (Y and Z, low to high).
    HudSurface::Rect screen() const
    {
        const float half = 0.5f / std::max(zoom, 0.01f);
        return {{-half * aspect, -half}, {half * aspect, half}};
    }
    // What a surface sees (its crop, or the screen).
    HudSurface::Rect seen(const HudSurface& surface) const
    {
        return surface.crop ? *surface.crop : screen();
    }
    // The screen's size in pixels: `pixelHeight` tall, `aspect` wide. Over
    // the window, the view's; elsewhere, a virtual screen's (so HUDs lay
    // out, and are cut off at its edges, as on a monitor that size).
    glm::uvec2 imageSize() const
    {
        const float height = std::max(pixelHeight, 1.0f);
        return {static_cast<uint32_t>(std::max(std::round(height * aspect), 1.0f)),
                static_cast<uint32_t>(std::round(height))};
    }
    // A surface's image: what it sees at the screen's pixels.
    glm::uvec2 imageSize(const HudSurface& surface) const
    {
        if(!surface.crop)
        {
            return imageSize();
        }
        const glm::vec2 pixels =
            surface.crop->extent() / screen().extent().y * std::max(pixelHeight, 1.0f);
        return {static_cast<uint32_t>(std::clamp(std::round(pixels.x), 1.0f, 8192.0f)),
                static_cast<uint32_t>(std::clamp(std::round(pixels.y), 1.0f, 8192.0f))};
    }
};

// A local reflection probe: inside its sphere (or box), surfaces reflect
// the cube captured at its origin (with parallax: rays are followed to the
// volume's edge), and on skies made for PBR take ambient light from it.
// Manual probes are prims set to be probes; automatic ones are placed where
// objects are dense (as the official viewer's octree).
struct ReflectionProbe
{
    uint64_t id = 0; // stays the same while the probe does
    glm::vec3 origin{0.0f};
    float radius = 16.0f; // the sphere's (a box's: its half diagonal)
    // Box probes: scene -> the box as a cube from -1 to 1.
    std::optional<glm::mat4> box;
    float ambiance = 0.0f; // its own (at least the sky's is used)
    float nearClip = 0.1f; // nothing nearer shows in its cube
    bool manual = false;
};

// A local light (a prim set to give light), as the official viewer draws
// it: it reaches `range` (1.5 times the prim's light radius), fading by
// (1 - clamp((d + falloff) / (1 + falloff)))^2 * 2 with d the distance over
// the range. Spotlights (projectors) light a cone along `direction`.
struct LocalLight
{
    glm::vec3 position{0.0f};
    float range = 0.0f;
    glm::vec3 color{0.0f}; // linear, times the light's intensity
    float falloff = 0.0f;
    // A projector shines its texture through a frustum instead of all
    // around (see projectorFor).
    struct Projector
    {
        glm::mat4 matrix{1.0f}; // scene -> texture: xy in 0..1 after the divide, z >= 0 in front
        glm::vec3 origin{0.0f}; // the frustum's apex
        glm::vec3 axis{0.0f, 0.0f, -1.0f}; // the way it shines
        float focus = 0.0f;    // sharp this far along the axis (from the light), blurrier beyond
        float depth = 1.0f;    // near to far plane: blurring reaches its most over this
        float ambiance = 0.0f; // diffuse fill, from the blurred texture
        const GpuTexture* texture = nullptr; // nothing yet: gray (lights.glsl)
    };
    std::optional<Projector> projector;
};

// The projector of a light at `position`, turned by `rotation`, of a prim
// sized `scale`, reaching `range`: as the official viewer's (pipeline.cpp
// setupSpotLight), its near plane is the prim's -Z face, its field of view
// `fov` spans the prim's Y size there, and its aspect is the prim's X/Y.
LocalLight::Projector projectorFor(const glm::vec3& position, const glm::quat& rotation,
                                   const glm::vec3& scale, float range, float fov, float focus,
                                   float ambiance);

enum class Visibility : uint8_t
{
    Hidden,     // not drawn
    ShadowOnly, // out of view, but its shadow can fall into it, or reflection probes see it
    Visible,
};

// One line of a label (it may wrap): its text, color (sRGB, and alpha) and
// size (points, at 96 dpi).
struct LabelLine
{
    std::string text;
    glm::vec4 color{1.0f};
    float points = 10.0f;
    bool header = false; // NameTag: in the band across the bubble's top
};

// Water (RendererWater.cpp), as the official viewer draws it
// (lldrawpoolwater.cpp, waterF.glsl): the regions' water planes and the
// water beyond them, with the day's water settings.
struct Water
{
    bool enabled = false;
    // Its fog's plane: the camera's region's water height. Under it,
    // surfaces get the water's fog, not the air's haze.
    float height = 20.0f;
    glm::vec3 fogColor{0.0156f, 0.149f, 0.2509f}; // as the settings (roughly sRGB)
    float fogDensity = 2.0f;                      // seen from above
    float fogDensityBelow = 2.0f;                 // with the camera under it
    float fresnelScale = 0.4f;
    float fresnelOffset = 0.5f;
    float roughness = 0.08f;  // the reflection's blur (blur multiplier, twice)
    float scaleAbove = 0.03f; // how far waves bend what's seen through them
    float scaleBelow = 0.2f;
    glm::vec3 normalScale{2.0f};
    glm::vec2 wave1{1.05f, -0.42f}; // directions (and speeds) the waves move
    glm::vec2 wave2{1.11f, -1.16f};
    // The waves' normal maps (cross-fading between keyframes); null while
    // they load (flat).
    const GpuTexture* normalMap = nullptr;
    const GpuTexture* nextNormalMap = nullptr;
    float normalBlend = 0.0f;
    float time = 0.0f; // seconds, for the waves' drift
    // Squares of water: each region's, at its height, and those around
    // the known regions to the horizon.
    struct Patch
    {
        glm::vec2 corner{0.0f}; // scene coordinates
        float size = 256.0f;
        float height = 20.0f;
    };
    std::vector<Patch> patches;
};

// A particle (app's ParticleView simulates them), as the official viewer
// draws it (llvopartgroup.cpp): a quad facing the camera (or, following
// its velocity, turned to point along it), or a ribbon segment from it to
// the particle emitted after it (or its source).
struct ParticleDraw
{
    glm::vec3 position{0.0f}; // its center (a ribbon: this end's middle)
    glm::vec2 size{0.0f};     // meters across and up (a ribbon: x its width)
    glm::vec4 color{1.0f};
    float glow = 0.0f;
    const GpuTexture* texture = nullptr; // null: a soft white dot
    // Blend factors (world::ParticleSystem::Blend: the official order).
    uint8_t blendSource = 7;
    uint8_t blendDest = 9;
    bool fullbright = false; // emissive: unlit
    // Facing its velocity (FOLLOW_VELOCITY): the velocity, else zero.
    glm::vec3 velocity{0.0f};
    // A ribbon segment: this end's width direction (scaled by size.x) and
    // the other end's middle, width direction, width, color and glow.
    bool ribbon = false;
    glm::vec3 axis{0.0f};
    glm::vec3 otherPosition{0.0f};
    glm::vec3 otherAxis{0.0f};
    float otherWidth = 0.0f;
    glm::vec4 otherColor{1.0f};
    float otherGlow = 0.0f;
};

// Text over a point, the same size on screen at any distance, centered
// above it, with a drop shadow. Hidden where the scene is in front of the
// point; HUD labels are drawn into the HUD image, never hidden. As the
// official viewer draws them (llhudtext.cpp, llhudnametag.cpp):
//   FloatingText (llSetText): the last baseline 12 pixels above the point.
//   NameTag: in a rounded bubble whose bottom is `raise` pixels above the
//   point, lines 3 pixels apart; header lines (a chat bubble's name) in a
//   band across its top, the rest centered or (chat) left aligned.
// A name tag's voice indicator: a dot over the bubble, with bars to its
// sides by the level (0..1).
struct VoiceMark
{
    float level = 0.0f;
    glm::vec4 color{1.0f}; // sRGB, and alpha
};

struct Label
{
    enum class Style : uint8_t
    {
        FloatingText,
        NameTag,
    };
    Style style = Style::FloatingText;
    glm::vec3 position{0.0f}; // scene coordinates (HUD space for HUD labels)
    std::vector<LabelLine> lines;
    glm::vec4 background{0.0f};       // NameTag: the bubble's color (sRGB, and alpha)
    glm::vec4 headerBackground{0.0f}; // and its header band's
    bool alignLeft = false;           // NameTag: lines other than headers
    float raise = 0.0f;
    std::optional<VoiceMark> voice{}; // NameTag
    bool hud = false;
    uint16_t hudSurface = 0; // a HUD label: into that surface's image (Hud::surfaces)
    // Over everything, the other labels too (a tooltip): not hidden by
    // what's in front of its point.
    bool overAll = false;
    // NameTag: picked (Scene::pick) as this, where its bubble shows, if
    // it's nearer than what's hit (0: not picked).
    uint64_t pickId = 0;
};

// A flat panel in the scene (the VR controls: menus, the keyboard): boxes
// and text laid out in its own pixels (y down from its top left), placed by
// `frame` (its middle; x right, y up, facing +Z) at `metersPerPixel`. Drawn
// over everything, after the labels, in list order.
struct Panel
{
    glm::mat4 frame{1.0f};
    glm::vec2 size{0.0f}; // pixels
    float metersPerPixel = 0.001f;
    struct Box
    {
        glm::vec2 topLeft{0.0f};
        glm::vec2 extent{0.0f};
        glm::vec4 color{1.0f}; // sRGB, and alpha
        float corner = 0.0f;   // its corners' radius (pixels)
    };
    struct Text
    {
        std::string text;
        glm::vec2 center{0.0f}; // the middle of its block
        float pixels = 24.0f;   // pixels per em
        glm::vec4 color{1.0f};
        float maxWidth = 0.0f; // wraps wider lines (0: never)
        bool shadow = false;   // a soft drop shadow under it
    };
    // A piece of a ring (all of it from 0 to 2 pi): between two radii round
    // `center`, from one angle to another (radians, counterclockwise from
    // the right as seen), its color going from the inner edge's to the
    // outer's. Its edges are softened over a pixel.
    struct Wedge
    {
        glm::vec2 center{0.0f};
        float inner = 0.0f;
        float outer = 0.0f;
        float from = 0.0f;
        float to = 0.0f;
        glm::vec4 innerColor{1.0f};
        glm::vec4 outerColor{1.0f};
    };
    std::vector<Wedge> wedges; // under the boxes, in list order
    std::vector<Box> boxes;
    std::vector<Text> texts; // over the boxes
    std::vector<Box> over;   // over the text (a cursor)
    // An image filling the panel, under its boxes (an interface page:
    // premultiplied, sRGB-encoded values); its owner keeps it.
    SDL_GPUTexture* image = nullptr;
};

// A pointer's ray (a VR controller's): a line `pixels` wide on screen from
// one point to another, with a dot at its end if it's on something. Over
// everything, as panels.
struct PointerLine
{
    glm::vec3 from{0.0f};
    glm::vec3 to{0.0f};
    glm::vec4 color{1.0f};
    float pixels = 2.0f;
    float dot = 0.0f; // the end's dot across (pixels; 0: none)
};

// How far can be seen (RLV's @camdraw*): spheres of fog around a point,
// none nearer than `minDistance`, `minAlpha` at it rising to `maxAlpha` at
// `maxDistance` and beyond (the sky too). Drawn over the view after it's
// tonemapped, under labels and the HUD.
struct SightLimit
{
    bool enabled = false;
    glm::vec3 center{0.0f}; // scene coordinates
    float minDistance = 0.0f;
    float maxDistance = 0.0f;
    float minAlpha = 0.0f;
    float maxAlpha = 1.0f;
    glm::vec3 color{0.0f}; // as displayed (sRGB)
};

// The snapshot camera's view (Scene::snapshot): drawn after the view's
// into an image of its own (Renderer::snapshotImage), without what's drawn
// over the view (labels, panels, HUDs, outlines), at its own size.
struct SnapshotView
{
    Camera camera;
    uint32_t width = 0;
    uint32_t height = 0;
    // Also kept as a photo: copied (Renderer::photoImage) and read back
    // (Renderer::takePhoto).
    bool photo = false;
};

struct Scene
{
    // Global position (meters) of the scene's origin. Terrain textures are
    // laid out in global coordinates, so they line up across regions and
    // don't shift when the origin moves.
    glm::dvec2 worldOrigin{0.0};
    Camera camera;
    // What the camera sees: whoever fills the lists leaves out what's
    // entirely outside it.
    Frustum frustum;
    Lighting lighting;
    SightLimit sight;
    // The view drawn as if at 1/N of its resolution (blurry: RLV's
    // RenderResolutionDivisor); labels, panels and the HUD stay sharp.
    uint32_t resolutionDivisor = 1;
    Shadows shadows;
    Reflections reflections;
    Hud hud;
    std::optional<PickRequest> pick;
    // The snapshot camera's view this frame, if it's drawn; and what it
    // sees (snapshotFrustum), which counts as in view too (visibility):
    // the views draw only what's in their own frustum then.
    std::optional<SnapshotView> snapshot;
    std::optional<Frustum> snapshotFrustum;
    // The prim to outline (any of its draws' pickId; 0: none), such as the
    // one the pointer is on when clicking it does something.
    uint64_t highlight = 0;
    // A face to outline too, in another color (its draw's pickId: that face
    // alone; 0: none): the page with the keyboard.
    uint64_t focusHighlight = 0;
    std::vector<ReflectionProbe> probes;
    std::vector<TerrainDraw> terrain;
    std::vector<ObjectDraw> objects;
    // Every light that may reach the view; the renderer uses the nearest
    // (Renderer::kMaxLights).
    std::vector<LocalLight> lights;
    std::vector<Label> labels;
    std::vector<Panel> panels;
    std::vector<PointerLine> pointerLines;
    std::vector<ParticleDraw> particles;
    std::vector<Impostor> impostors;
    Water water;
    // Passes that can be left out (for measuring what they cost): glow,
    // measuring the view for dynamic exposure (the last exposure stays), and
    // the clusters (every pixel then looks at every light and probe).
    bool glow = true;
    bool dynamicExposure = true;
    bool clusters = true;

    // What a recent frame hid (Renderer::occlusion); null: nothing known.
    // Only used if drawn at this scene's origin.
    std::shared_ptr<const OcclusionMap> occlusion;
    // Hidden things this big (radius, meters) still cast shadows: smaller
    // ones behind a wall rarely cast one into view.
    static constexpr float kHiddenShadowRadius = 8.0f;

    // Whether a recent frame hid this sphere.
    bool occluded(const glm::vec3& center, float radius) const
    {
        return occlusion && occlusion->origin() == worldOrigin && occlusion->hidden(center, radius);
    }

    // Whether the snapshot camera sees this sphere (not if it isn't drawn).
    bool inSnapshot(const glm::vec3& center, float radius) const
    {
        return snapshotFrustum && snapshotFrustum->containsSphere(center, radius);
    }
    bool inSnapshot(const glm::vec3& min, const glm::vec3& max) const
    {
        return snapshotFrustum && snapshotFrustum->containsBox(min, max);
    }

    // Whatever is within this sphere: in view, only its shadow in view (or
    // near enough for reflection probes), or neither (frustum, shadows and
    // reflections must be set). In view but hidden behind something counts
    // as out of view, its shadow only if it's big.
    Visibility visibility(const glm::vec3& center, float radius) const
    {
        const bool inView = frustum.containsSphere(center, radius);
        const bool hidden = inView && occluded(center, radius);
        if((inView && !hidden) || inSnapshot(center, radius))
        {
            return Visibility::Visible;
        }
        if(shadows.enabled && (!hidden || radius >= kHiddenShadowRadius) &&
           glm::length(center - camera.position) - radius < shadows.distance + 64.0f &&
           frustum.containsShadowOf(center, radius, shadows.towardLight))
        {
            return Visibility::ShadowOnly;
        }
        if(reflections.enabled && reflections.probeFace &&
           reflections.probeFace->containsSphere(center, radius))
        {
            return Visibility::ShadowOnly;
        }
        return Visibility::Hidden;
    }
};

} // namespace viewer::render
