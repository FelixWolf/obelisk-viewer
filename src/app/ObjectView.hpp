#pragma once

// Draws the world's prims. Geometry is generated on worker threads from each
// prim's shape parameters and cached per (shape, level of detail), so the many
// identical boxes and cylinders of a region share one mesh. Each face is drawn
// with its texture entry: texture, color, texture transform, fullbright and
// transparency.
//
// Mesh objects get their geometry from the MeshManager instead.
//
// Attachments ride on their avatar's attachment point (rest pose for now).
//
// Not drawn yet: sculpted prims, rigged mesh, trees and grass.

#include "AutomaticProbes.hpp"
#include "AvatarView.hpp"
#include "FlexibleView.hpp"
#include "LegacyMaterialManager.hpp"
#include "MaterialManager.hpp"
#include "MediaTextures.hpp"
#include "MeshManager.hpp"
#include "ObjectIndex.hpp"
#include "ObjectMotion.hpp"
#include "ParticleView.hpp"
#include "TextureManager.hpp"

#include "viewer/core/JobSystem.hpp"
#include "viewer/core/MessageQueue.hpp"
#include "viewer/render/Renderer.hpp"
#include "viewer/render/Scene.hpp"
#include "viewer/volume/Volume.hpp"
#include "viewer/world/World.hpp"

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace viewer
{

class ObjectView
{
public:
    // `motion` (where objects are this frame) must outlive the view.
    ObjectView(JobSystem& jobs, render::Renderer& renderer, const ObjectMotion& motion);
    // Waits for this view's geometry jobs.
    ~ObjectView();

    ObjectView(const ObjectView&) = delete;
    ObjectView& operator=(const ObjectView&) = delete;

    // Uploads finished geometry.
    void update();

    // Adds the prims within `drawDistance` of the camera.
    void addTo(render::Scene& scene, const world::World& world, uint64_t originHandle,
               TextureManager& textures, MeshManager& meshes, MaterialManager& materials,
               LegacyMaterialManager& legacyMaterials, const AvatarView* avatars,
               float drawDistance);

    // What faces with media show while it plays (null: none).
    void setMedia(MediaTextures* media) { media_ = media; }
    // Which HUD surface (render::Hud::surfaces) a HUD attachment's prims go
    // on, by its root; nothing: not drawn at all. Unset: the main one.
    using HudSurfaceOf = std::function<std::optional<uint16_t>(const world::Object& root)>;
    void setHudSurfaces(HudSurfaceOf surfaceOf) { hudSurfaceOf_ = std::move(surfaceOf); }

    // Drops cached geometry (e.g. on logout).
    void clear();

    struct Stats
    {
        size_t meshes = 0;      // cached (shape, detail) meshes
        size_t pending = 0;     // being generated
        size_t drawn = 0;       // prims drawn last frame
        size_t faces = 0;       // faces drawn last frame
        size_t meshObjects = 0; // of drawn, how many are mesh
        size_t skipped = 0;     // sculpted/attached prims not drawn
        size_t palettes = 0;    // rigged meshes skinned last frame
        size_t particles = 0;   // alive
        size_t particleSources = 0;
        size_t culled = 0;   // in range but out of view last frame
        size_t pbrFaces = 0; // faces drawn with their PBR material
        size_t reused = 0;   // prims drawn from their kept draws last frame
    };
    Stats stats() const { return stats_; }
    // Particles simulated and drawn (off: --without particles).
    void setParticles(bool on) { particlesOn_ = on; }

    // What the particles of avatars still loading are drawn with
    // (kCloudTexture).
    void setCloudTexture(render::GpuTexture texture) { cloudTexture_ = std::move(texture); }

    // Every prim placed last frame (its center and half its size), for
    // automatic reflection probes (placeAutomaticProbes).
    std::span<const ProbeObject> probeObjects() const { return probeObjects_; }

    // Picking: the prim and face a draw's pickId stands for.
    struct PickedFace
    {
        world::ObjectKey key;
        int face = 0;
    };
    std::optional<PickedFace> resolvePick(uint64_t pickId) const;
    // The pick id that stands for an object (its face 0): for what's drawn
    // elsewhere and picked as it (avatars' bodies, name tags, impostors).
    uint64_t pickIdOf(const world::ObjectKey& key);
    // An object's frame (position and rotation) in the scene, or in HUD
    // space for HUD attachments.
    std::optional<glm::mat4> objectFrame(const world::Object& object, const world::World& world,
                                         uint64_t originHandle, const AvatarView* avatars) const;
    // The highest still prim surface straight down from `top` within
    // `depth` meters (global coordinates; prims as their boxes).
    std::optional<ObjectIndex::Ground> groundBelow(const glm::dvec3& top, double depth) const
    {
        return index_.groundBelow(top, depth);
    }
    // Prims with media on a face, for ObjectMedia.
    const std::unordered_set<world::ObjectKey, world::ObjectKeyHash>& mediaSources() const
    {
        return index_.mediaSources();
    }
    // Prims playing a sound (or set to), for SoundManager.
    const std::unordered_set<world::ObjectKey, world::ObjectKeyHash>& soundSources() const
    {
        return index_.soundSources();
    }
    // Whether the object is attached at a HUD point (its link set's root is).
    bool onHud(const world::Object& object, const world::World& world,
               const AvatarView* avatars) const;
    // The HUD surface its draws go on (render::Hud::surfaces; nothing: none,
    // it's hidden), if it's on a HUD.
    std::optional<uint16_t> hudSurface(const world::Object& object,
                                      const world::World& world) const
    {
        return hudSurfaceOf_ ? hudSurfaceOf_(linkRoot(object, world)) : std::optional<uint16_t>(0);
    }
    // Its link set's root (itself if it's one; attachments stop below the
    // avatar).
    static const world::Object& linkRoot(const world::Object& object, const world::World& world);
    // Whether a script listens for its touches, and what a click does
    // (world::ClickAction), as the official viewer decides (lltoolpie.cpp).
    static bool touchable(const world::Object& object, const world::Object& root);
    static uint8_t clickAction(const world::Object& object, const world::Object& root);

    // Developer (the "Worn mesh" window): what was decided for the rigged
    // mesh worn by one avatar (animated objects too), recorded as it's
    // drawn, each frame (its draws aren't kept from frame to frame then).
    struct FaceReport
    {
        int face = 0;
        std::string skipped; // why it isn't drawn (empty: it is)
        bool pbr = false;
        Uuid texture;
        std::optional<image::AlphaMode> textureAlpha; // none: not loaded yet
        Uuid legacy;                                  // the legacy material (null: none)
        std::string_view legacyState;
        std::optional<assets::DiffuseAlphaMode> alphaMode; // the legacy material's
        float maskCutoff = 0.0f;
        float tintAlpha = 1.0f;
        float glow = 0.0f;
        // As drawn.
        bool blend = false;
        bool opaque = false; // the diffuse alpha ignored
        float alphaCutoff = -1.0f;
        bool doubleSided = false;
    };
    struct RiggedReport
    {
        world::ObjectKey key;
        world::ObjectKey root; // the prim attached to the avatar
        Uuid mesh;
        bool animated = false; // part of an animated object (its own skeleton)
        int detail = 0;
        float rootDeterminant = 1.0f;      // of the skeleton's frame
        float bindShapeDeterminant = 1.0f; // of the mesh's bind shape
        // Joints whose final matrix (frame, pose and bind) mirrors: their
        // triangles face the other way, and the wrong sides are culled.
        size_t mirroredJoints = 0;
        size_t joints = 0;
        std::vector<FaceReport> faces;
    };
    void inspectWorn(std::optional<world::ObjectKey> avatar) { inspect_ = avatar; }
    std::span<const RiggedReport> wornReports() const { return reports_; }

private:
    struct Key
    {
        volume::VolumeParams params;
        int detail = 0; // index into volume::kDetailScales
        // Sculpted prims: the sculpt map and its type (stitching and flags).
        Uuid sculpt{};
        uint8_t sculptType = 0;
        bool operator==(const Key&) const = default;
    };
    struct KeyHash
    {
        size_t operator()(const Key& key) const;
    };
    struct Geometry
    {
        bool ready = false;
        std::vector<render::Mesh> faces; // one per volume face (may be empty)
        // Largest |coordinate| on each axis, before scaling (prims can reach
        // past their half-unit box: tori, twists, radius offsets).
        glm::vec3 extent{0.5f};
    };
    struct Generated
    {
        Key key;
        std::vector<volume::VolumeFace> faces;
        glm::vec3 extent{0.0f};
    };

    // A prim's geometry, generated on a worker the first time (a sculpted
    // prim's from `sculptMap`).
    Geometry& geometry(const Key& key, const image::TextureData* sculptMap = nullptr);
    // A light-giving prim's light (it may light the view while out of it).
    void addLight(render::Scene& scene, const world::World& world, const world::Object& object,
                  uint64_t originHandle, TextureManager& textures, const AvatarView* avatars,
                  float drawDistance) const;
    // Fills in `extent` from the faces.
    static Generated withExtent(Generated g);
    // A face's material; for faces worn by `wearer` showing a Bake on Mesh
    // placeholder, its bake instead. Nothing while that bake loads.
    // `texels`: how many across the object needs, at one repeat
    // (TextureManager::texelsFor); its maps' sizes go by their repeats, or
    // by the texture animation's (which they all follow).
    // With a legacy material (normal and specular maps, alpha mode) once it
    // has arrived.
    static std::optional<render::BlinnPhongMaterial>
    material(const world::TextureFace& face, TextureManager& textures,
             LegacyMaterialManager& legacyMaterials, const world::World& world,
             const world::Object* wearer, const AvatarView* avatars, float texels,
             const world::AnimatedTransform* animation = nullptr, bool rigged = false,
             const render::GpuTexture* media = nullptr);
    // What a skeleton's owner is to this frame, for its rigged meshes:
    // where its skeleton stands, how big it is, how far, whether it's seen.
    struct RiggedOwner
    {
        bool known = false; // its frame is (its parents are known)
        glm::mat4 root{1.0f};
        float radius = 0.0f;
        float distance = 0.0f;
        render::Visibility seen = render::Visibility::Hidden;
    };
    RiggedOwner riggedOwner(const render::Scene& scene, const world::World& world,
                            const SkeletonOwner& owner, uint64_t originHandle, MeshManager& meshes,
                            const AvatarView* avatars, float drawDistance) const;
    // This frame's, by owner.
    std::unordered_map<const world::Object*, RiggedOwner> riggedOwners_;
    // A rigged mesh, skinned to the posed skeleton it follows (its avatar's
    // or its animated object's).
    // Its draws are kept in `record` as a still prim's are (all but where
    // it is and its joints).
    struct CachedDraws;
    void addRigged(render::Scene& scene, const world::World& world, const world::ObjectKey& key,
                   const world::Object& object, CachedDraws& record, uint64_t originHandle,
                   TextureManager& textures, MeshManager& meshes, MaterialManager& materials,
                   LegacyMaterialManager& legacyMaterials, const AvatarView* avatars,
                   float drawDistance);
    // A face's PBR material, with its override, and its texture transform,
    // into `draw`. False if the face has none, or it hasn't loaded yet (the
    // legacy texture stands in).
    // Worn by `wearer` (not an animated object's), its maps may be bakes.
    static bool pbrMaterial(render::ObjectDraw& draw, const world::Object& object, size_t face,
                            const world::World& world, TextureManager& textures,
                            MaterialManager& materials, float texels,
                            const world::AnimatedTransform* animation = nullptr,
                            const world::Object* wearer = nullptr,
                            const AvatarView* avatars = nullptr);
    // One of a face's textures (its material's maps too): if it's worn
    // (`wearer`) and `id` stands for one of the wearer's bakes, that bake
    // (null while it loads); otherwise the texture. `linear`: sampled as
    // plain data (normal, metallic-roughness maps).
    static const render::GpuTexture*
    faceTexture(const Uuid& id, float texels, bool linear, TextureManager& textures,
                const world::World& world, const world::Object* wearer, const AvatarView* avatars);
    // An object's frame (position and rotation, no scale) in scene
    // coordinates, through its linkset root and, for attachments, its
    // avatar's attachment point. Nothing if a parent isn't known yet.
    // A prim set to be a reflection probe, at `frame` (its position and rotation).
    void addProbe(render::Scene& scene, const world::Object& object, const glm::mat4& frame) const;
    std::optional<glm::mat4> frameOf(const world::Object& object, const world::World& world,
                                     uint64_t originHandle, const AvatarView* avatars,
                                     int depth = 0) const;

    JobSystem& jobs_;
    render::Renderer& renderer_;
    const ObjectMotion& motion_;
    std::unordered_map<Key, Geometry, KeyHash> cache_;
    MessageQueue<Generated> generated_;
    std::vector<Generated> drained_;
    std::atomic<int> running_{0};
    Stats stats_;
    std::vector<ProbeObject> probeObjects_;
    FlexibleView flexible_; // flexible prims' bent geometry
    bool particlesOn_ = true;
    render::GpuTexture cloudTexture_; // before the particles drawn with it
    ParticleView particles_;
    std::chrono::steady_clock::time_point lastParticles_{};
    // Particle targets by id, found by looking through the world (at most
    // once a second for one not found).
    std::unordered_map<Uuid, world::ObjectKey> targetKeys_;
    std::unordered_map<Uuid, std::chrono::steady_clock::time_point> targetRetry_;
    ObjectIndex index_; // where prims are, to skip hidden ones a cell at a time
    // A prim's face draws as last built, reused while nothing they depend on
    // has changed and everything in them had loaded: each frame only their
    // transform, whether they only cast shadows, and their textures' use
    // (the size wanted at this distance) are redone. Prims whose draws change
    // every frame (texture animation, flexible) aren't kept.
    struct CachedDraws
    {
        // What it is, until it changes: whether it's on a HUD, whether it's
        // rigged mesh (asked of the mesh once it's known).
        bool known = false;
        uint32_t infoRevision = 0;
        uint64_t infoMeshRevision = 0;
        bool onHud = false;
        bool rigged = false;
        // Its draws, if kept (drawsValid), and what they depend on.
        bool drawsValid = false;
        uint32_t contentRevision = 0;
        world::ObjectKey root;
        uint32_t rootRevision = 0;
        int detail = -1;
        bool hud = false;
        bool worn = false; // on an avatar: Bake on Mesh follows its appearance
        uint64_t meshRevision = 0;
        uint64_t materialRevision = 0;
        uint64_t legacyRevision = 0;
        uint64_t appearanceRevision = 0;
        uint64_t mediaRevision = 0;
        bool media = false; // a face shows a page
        const void* overrides = nullptr;
        float radius = 0.0f; // of its geometry, for culling
        float texels = 0.0f; // the object's, when its textures were asked for
        std::vector<render::ObjectDraw> draws;
        std::vector<TextureManager::TextureUse> uses;
        size_t faces = 0;
        size_t pbrFaces = 0;
        bool mesh = false;
        uint64_t usedFrame = 0;
        // Rigged mesh: its skin.
        std::shared_ptr<const assets::MeshSkin> skin;
    };
    std::unordered_map<world::ObjectKey, CachedDraws, world::ObjectKeyHash> drawCache_;
    std::vector<TextureManager::TextureUse> recordedUses_;
    uint64_t frame_ = 0;
    // Regions by the index pick ids carry (index + 1).
    std::vector<uint64_t> pickRegions_;
    uint64_t pickRegion(uint64_t region);
    // This frame's joint matrices for rigged draws (the scene refers to them
    // until it's drawn; a deque keeps them in place as it grows).
    std::deque<std::vector<glm::mat4>> palettes_;
    size_t palettesUsed_ = 0; // this frame's
    std::optional<world::ObjectKey> inspect_;
    MediaTextures* media_ = nullptr;
    HudSurfaceOf hudSurfaceOf_;
    std::vector<RiggedReport> reports_;
};

} // namespace viewer
