#pragma once

// Draws avatars with the default body (head, upper and lower body, hair,
// skirt, eyes, eyelashes), shaped by their visual parameters, posed by the
// animations they play and textured with their server-side bakes; and tells
// ObjectView where attachment points are.
//
// Each avatar's body is morphed on the CPU when its appearance changes and
// skinned on the GPU every frame to its animated skeleton.
//
// Placement as the official viewer (llvoavatar.cpp updateCharacter): the
// avatar's root (where the pelvis is) sits `pelvisToFoot` above the feet,
// and the feet half a body height below the object's position, plus the
// hover offset.
//
// The body's facing isn't the object's rotation as it comes: as in the
// official viewer (LLVOAvatar::updateOrientation), the body turns toward
// where it's going once it walks (backward walking stays backward), and
// eases there rather than snapping to each update. Ours faces where we
// turned it, without waiting for the simulator to say so.
//
// Body parts whose bake an attachment shows (Bake on Mesh) are hidden, as
// llvoavatar.cpp updateMeshVisibility does.
//
// Until an avatar has loaded (AvatarLoading) neither its body nor what it
// wears is drawn; ObjectView draws a cloud of particles in its place.
//
// Animated objects get a skeleton of their own (the default shape, no
// body), posed by their animations; their rigged mesh is skinned to it.
//
// Not yet: the official viewer's procedural motions (head and eye movement,
// breathing, hand poses).

#include "AnimationManager.hpp"
#include "AvatarLoading.hpp"
#include "BodySteps.hpp"
#include "MeshManager.hpp"
#include "ObjectMotion.hpp"
#include "TextureManager.hpp"

#include "viewer/avatar/Animation.hpp"
#include "viewer/avatar/BaseAvatar.hpp"
#include "viewer/avatar/Ik.hpp"
#include "viewer/avatar/Physics.hpp"
#include "viewer/avatar/Shape.hpp"
#include "viewer/core/Uuid.hpp"
#include "viewer/render/Renderer.hpp"
#include "viewer/render/Scene.hpp"
#include "viewer/world/World.hpp"

#include <array>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace viewer
{

// The avatar an object is attached to (through its link parents), if any.
const world::Object* attachedAvatar(const world::World& world, const world::Object& object);

// Whose skeleton an object's rigged mesh follows: its animated link set's
// root (worn or not), else the avatar it's attached to; and its link set's
// root (the prim attached to the avatar, if worn).
struct SkeletonOwner
{
    const world::Object* owner = nullptr;
    const world::Object* root = nullptr;
    bool animated = false; // owner is an animated object, not an avatar
};
SkeletonOwner skeletonOwner(const world::World& world, const world::Object& object);

class AvatarView
{
public:
    // `motion` (where avatars are this frame) must outlive the view.
    AvatarView(avatar::BaseAvatar base, render::Renderer& renderer, const ObjectMotion& motion);

    const avatar::BaseAvatar& base() const { return base_; }

    // Viewer-made motion for an avatar (ours, and others' look-at and
    // point-at): IK goals in scene coordinates (positions, and rotations
    // for VR), applied on top of its animation from the next pose; none:
    // just the animation.
    void setIk(const Uuid& avatar, std::optional<avatar::IkGoals> goals);
    // Morphs set for an avatar (ours: eye tracking's eyelids), by parameter
    // id, over what its animations' expressions set; empty: none.
    void setMorphs(const Uuid& avatar, std::map<int, float> weights);
    // First person for an avatar (ours; none: nobody): its head (and every
    // joint below it) scaled to nothing from the next pose, which shrinks
    // the body's head and rigged mesh on it alike, and the attachments on
    // points not visible in first person hidden.
    void setFirstPerson(std::optional<Uuid> avatar) { firstPerson_ = avatar; }
    bool hiddenInFirstPerson(const world::Object& avatar, int point) const;
    bool anyFirstPerson() const { return firstPerson_.has_value(); }
    // Between the avatar's eyes as posed (before the head shrinks), scene
    // coordinates: where a first person camera goes. Steady: where they'd
    // be on the animated pelvis without the rest of the animation or IK
    // moving the head (for a headset, which moves the view itself: the
    // head's sway, or its IK following the view, would shake it).
    std::optional<glm::vec3> eyePosition(const world::Object& avatar, const world::World& world,
                                         uint64_t originHandle, bool steady = false) const;
    // Unanimated, from its head joint to between its eyes (avatar axes):
    // where to put the head for the eyes to be somewhere.
    std::optional<glm::vec3> eyesFromHead(const world::Object& avatar) const;
    // Unanimated, how far ahead of the pelvis the eyes are (the steady
    // eyePosition is straight above it).
    float eyesForward(const world::Object& avatar) const;
    // Unanimated, how high its eyes are above its feet (standing); known
    // in first person only, as the eyes are.
    std::optional<float> eyeHeight(const world::Object& avatar) const;
    // Unanimated, how far it reaches: from between its eyes to its wrist,
    // the arm straight out from there (the longer arm's); known when its
    // eye height is.
    std::optional<float> reach(const world::Object& avatar) const;
    // Unanimated, where the index fingertip is from the wrist (0 left, 1
    // right), in the wrist's axes: a finger an animation curls still gives
    // the straight one's. Known when its eye height is, and it has the
    // index finger's bones.
    std::optional<glm::vec3> indexTip(const world::Object& avatar, size_t hand) const;
    // A joint's position as posed (scene coordinates); nothing for an
    // avatar not posed yet or an unknown joint.
    std::optional<glm::vec3> jointPosition(const world::Object& avatar, const world::World& world,
                                           std::string_view joint, uint64_t originHandle) const;
    // A joint's frame as posed, in avatar space (from the avatar's root:
    // +X forward, +Y left, +Z up); nothing as above.
    std::optional<glm::mat4> jointInAvatar(const Uuid& avatar, std::string_view joint) const;

    // Avatar physics (bounce and sway), for those whose physics wearable
    // asks for it.
    void setPhysics(bool on) { physicsOn_ = on; }
    // What physics makes of an avatar, as text (--dump-avatar): what it
    // asks for, how far each driven parameter is now, and the collision
    // volumes moved that a rigged mesh it wears is weighted to.
    std::string physicsText(const world::World& world, const world::Object& avatar,
                            MeshManager& meshes) const;

    // Where baked textures come from (the login reply's
    // agent_appearance_service); empty while logged out.
    void setAppearanceServiceUrl(std::string url) { appearanceUrl_ = std::move(url); }

    // Which avatar is ours (null: none): once loaded, it stays so wherever
    // it goes, until clear().
    void setSelf(const Uuid& self) { self_ = self; }
    // Where ours faces, degrees counter-clockwise from east (the yaw we
    // send); `quick`: it follows closely (first person, a headset).
    void setSelfFacing(float yawDegrees, bool quick)
    {
        selfYaw_ = yawDegrees;
        selfQuickTurn_ = quick;
    }
    // Whether an avatar has loaded (as of addTo): until then it's a cloud.
    bool loaded(const Uuid& avatar) const
    {
        const auto it = loading_.find(avatar);
        return it != loading_.end() && it->second.state.loaded();
    }

    // Jelly dolls (AvatarComplexity): their bodies are drawn in one flat
    // color (with no bakes to wait for), and nothing they wear is drawn.
    void setJellyDolls(const std::unordered_set<Uuid>& avatars, glm::vec3 color)
    {
        jelly_ = avatars;
        jellyColor_ = color;
    }
    // Silhouettes (RLV's @camavdist): drawn as jelly dolls are, in black.
    void setSilhouettes(std::unordered_set<Uuid> avatars) { silhouettes_ = std::move(avatars); }
    bool jelly(const Uuid& avatar) const
    {
        return jelly_.contains(avatar) || silhouettes_.contains(avatar);
    }
    // An avatar's distance from its pelvis to its feet, by its shape.
    float pelvisToFoot(const world::Object& avatar) const
    {
        return bodyOf(avatar).shape.pelvisToFoot;
    }
    // Whether an object is worn by a jelly doll (or linked to something that
    // is).
    bool wornByJelly(const world::World& world, const world::Object& object) const;

    // Impostors (ImpostorPlanner): an avatar drawn as a picture on a card.
    // Its body and what it wears are drawn only when the picture is taken
    // (`capture`), into its slot (ObjectDraw::impostor); posed less often
    // otherwise.
    struct ImpostorUse
    {
        uint32_t slot = 0;
        bool capture = false;
    };
    void setImpostors(std::unordered_map<Uuid, ImpostorUse> impostors)
    {
        impostors_ = std::move(impostors);
    }
    const ImpostorUse* impostor(const Uuid& avatar) const
    {
        const auto it = impostors_.find(avatar);
        return it == impostors_.end() ? nullptr : &it->second;
    }

    // Whether an avatar can be placed: not sitting on something that isn't
    // known yet (its seat, or a link parent of it).
    bool placed(const world::Object& avatar, const world::World& world, uint64_t originHandle) const
    {
        return avatar.parentId == 0 || seatFrame(avatar, world, originHandle).has_value();
    }
    // The avatar root's frame (no scale), in scene coordinates.
    glm::mat4 rootFrame(const world::Object& avatar, const world::World& world,
                        uint64_t originHandle) const;
    // An attachment point's frame on an avatar (as posed this frame);
    // nothing for unknown points. HUD points' frames are in HUD space
    // (render::Hud), not the scene's.
    std::optional<glm::mat4> attachmentFrame(const world::Object& avatar, const world::World& world,
                                             int point, uint64_t originHandle) const;
    bool isHudPoint(int point) const;
    // An attachment point's name (avatar_lad.xml's: "Top Right"; empty if
    // there's no such point).
    std::string attachmentPointName(int point) const;
    // HUD points spread sideways with the HUD's width over its height, as
    // the official mScreen joint is scaled (1, aspect, 1).
    void setHudAspect(float aspect) { hudAspect_ = aspect; }

    // Bake on Mesh: if `texture` is one of the placeholders that stand for
    // an avatar's bakes, that bake of this avatar (nullptr while it loads
    // or if it has none); nothing for other textures. Any of a worn face's
    // maps may be one: `linear` samples it as plain data (a normal or
    // metallic-roughness map). `texels`: how many across it's shown at
    // (TextureManager::texelsFor).
    std::optional<const render::GpuTexture*> bakeFor(const world::World& world,
                                                     const world::Object& avatar,
                                                     const Uuid& texture, TextureManager& textures,
                                                     float texels, bool linear = false) const;
    // The bake a placeholder stands for (its own id, for what its alpha
    // is), or nothing.
    std::optional<Uuid> bakeId(const world::World& world, const world::Object& avatar,
                               const Uuid& texture) const;

    // Joint transforms (relative to the root) as posed this frame.
    const std::vector<glm::mat4>& posedJoints(const world::Object& avatar) const;
    // First person: the joints as posed, the head not shrunk, for the
    // avatar's shadow (which keeps its head); nullptr for an avatar not in
    // first person.
    const std::vector<glm::mat4>* shadowJoints(const world::Object& avatar) const;

    // A rigged mesh's skin resolved against the skeleton, once per skin:
    // per skin joint, the skeleton's joint (-1 if it has none) and the
    // inverse bind matrix times the bind shape matrix. A skin joint's
    // matrix this frame is then posedJoints()[joint] * bind.
    struct SkinBinding
    {
        std::vector<int> joints;
        std::vector<glm::mat4> bind;
    };
    const SkinBinding& binding(const std::shared_ptr<const assets::MeshSkin>& skin) const;
    // How large the avatar is as posed this frame (the diagonal of its
    // joints' box), for choosing its rigged mesh's level of detail.
    float extent(const world::Object& avatar) const;

    // Reshapes avatars whose appearance changed, advances their animations
    // to `now` (seconds), applies the joint positions their rigged
    // attachments ask for, and draws them.
    // `pickId` gives the id an avatar's body is picked as (ObjectDraw::
    // pickId; nothing: not picked).
    void addTo(render::Scene& scene, const world::World& world, uint64_t originHandle,
               TextureManager& textures, AnimationManager& animations, MeshManager& meshes,
               double now, float drawDistance,
               const std::function<uint64_t(const world::ObjectKey&)>& pickId = {});

    // Forgets every avatar (a session ended).
    void clear();

    size_t drawn() const { return drawn_; }
    size_t animatedObjects() const { return animatedObjects_; }

private:
    // Joint position (and scale lock) overrides from rigged attachments, by
    // avatar: per joint, the one from the mesh with the highest id (as the
    // official viewer picks among conflicting ones); and the pelvis offset
    // that raises the whole avatar, chosen the same way.
    struct Override
    {
        Uuid mesh;
        glm::vec3 position{0.0f};
        bool lockScale = false;
        bool operator==(const Override&) const = default;
    };
    struct Overrides
    {
        std::unordered_map<int, Override> joints;
        Uuid pelvisOffsetMesh;
        float pelvisOffset = 0.0f;
        bool operator==(const Overrides&) const = default;
    };
    // A shaped body: shared by every avatar with the same appearance (all
    // without one use the default).
    struct Body
    {
        avatar::Shape shape;
        std::vector<render::Mesh> meshes; // one per kBodyParts entry
        avatar::ParamWeights weights;
    };
    // A body part morphed by a hand pose, facial expression or physics.
    struct ExpressedPart
    {
        std::shared_ptr<const Body> body; // made from
        std::map<int, float> weights;     // the parameters, rounded to steps
        render::Mesh mesh;                // none: the body's own
    };
    struct Avatar
    {
        std::shared_ptr<const Body> body;
        uint64_t appearanceSerial = 0;
        // The head, upper and lower bakes' morph masks the body was built
        // with (rebuilt as they arrive).
        std::array<std::shared_ptr<const image::Plane>, 3> masks;
        avatar::Animator animator;
        avatar::BodyPhysics physics;
        // Its size as it stands (LLAvatarAppearance::mBodySize): found again
        // when its shape, its rigged mesh's joints or what it plays changes,
        // not every frame (animations would make it bob), and once more
        // when that has settled.
        std::optional<avatar::BodySize> size;
        std::shared_ptr<const Body> sizedBody;
        Overrides sizedOverrides;
        uint64_t sizedCollection = 0;
        bool resize = false;
        std::optional<double> resizeAt;
        std::unordered_map<Uuid, int32_t> started; // animation -> sequence
        std::vector<avatar::JointPose> pose;
        std::array<ExpressedPart, std::size(avatar::kBodyParts)> expressed;
        std::map<int, float> morphs;   // setMorphs', copied as it's posed
        std::vector<glm::mat4> joints; // posed this frame, relative to the root
        std::array<std::vector<glm::mat4>, std::size(avatar::kBodyParts)> palettes;
        // First person: as above, the head not shrunk (for the shadow).
        std::vector<glm::mat4> shadowJoints;
        std::array<std::vector<glm::mat4>, std::size(avatar::kBodyParts)> shadowPalettes;
        float extent = 0.0f;
        glm::vec3 eyes{0.0f};         // between the eyes, avatar space (before first person)
        glm::vec3 steadyEyes{0.0f};   // as eyePosition's steady ones, avatar space
        // First person: the animations' joint positions (a deformer's), as
        // animated before IK, eased (so a bob of the head doesn't shake the
        // view): what the steady eyes' rest pose takes from the animation.
        std::vector<std::optional<glm::vec3>> deformed;
        double deformedAt = 0.0;
        // VR: the body stepping after the headset (IkGoals::steps), and how
        // far it's shifted from where it stands (avatar space): left out of
        // the steady eyes, which the view goes from.
        BodySteps steps;
        double stepsAt = 0.0;
        glm::mat4 stepsRoot{1.0f}; // the root last frame (the feet planted in the world)
        glm::vec3 bodyShift{0.0f};
        glm::vec3 eyesFromHead{0.0f}; // unanimated: between the eyes, from mHead
        float eyesForward = 0.0f;     // unanimated: how far the eyes are ahead of the pelvis
        std::optional<glm::vec3> restEyes; // unanimated: between the eyes, from the pelvis
        float eyeHeight = 0.0f;       // unanimated: how high the eyes are above the feet
        float reach = 0.0f;           // unanimated: eyes to shoulder, and the arm to the wrist
        std::array<std::optional<glm::vec3>, 2> indexTips; // unanimated: from the wrists
        bool hasEyes = false;
        uint64_t seen = 0; // frame last updated
        world::ObjectKey key;
        // Footsteps: whether each foot was on the ground last frame.
        bool leftDown = false;
        bool rightDown = false;
        // The way the body faces (about +Z, region axes) and when it was
        // last turned; none while sitting.
        std::optional<glm::quat> facing;
        double facedAt = 0.0;
    };

public:
    // A foot coming down while walking, running or landing
    // (LLVOAvatar::updateFootstepSounds): where (scene coordinates), and on
    // what: an object's physical material, or nothing for land.
    struct Footstep
    {
        Uuid avatar;
        glm::vec3 position{0.0f};
        std::optional<uint8_t> material;
    };
    // What's under a point, looking from `top` down `depth` meters (scene
    // coordinates): the surface's height, and its material (nothing: land);
    // nothing if neither is within reach.
    struct Ground
    {
        float height = 0.0f;
        std::optional<uint8_t> material;
    };
    using GroundBelow = std::function<std::optional<Ground>(const glm::vec3& top, float depth)>;
    // An avatar's animations that came to their end this frame (after
    // addTo): for ours, the simulator is told. Told once.
    std::vector<Uuid> takeEndedAnimations(const Uuid& avatar);
    // "Reset skeleton" (LLVOAvatar::resetSkeleton): the joints go back to the
    // avatar's shape and rigged mesh, then whatever its animations move.
    // Ours with animations stops them too (but not a ground sit, which says
    // we're sitting), and returns those for the simulator to stop; others'
    // drop what's easing out.
    std::vector<Uuid> resetSkeleton(const Uuid& avatar, bool animations, bool ours);
    // The footsteps of avatars drawn this frame (after addTo).
    std::vector<Footstep> footsteps(const world::World& world, uint64_t originHandle,
                                    const GroundBelow& ground);

private:
    // One of the avatar's bakes (texture entry index `slot`), nullptr while
    // it loads or if it has none.
    const render::GpuTexture* bake(const world::World& world, const world::Object& avatar, int slot,
                                   const char* name, TextureManager& textures, float texels,
                                   bool linear = false) const;
    // A bake's morph mask (head, upper or lower), nullptr until it's here or
    // if it has none.
    std::shared_ptr<const image::Plane> bakeMask(const world::World& world,
                                                 const world::Object& avatar, int slot,
                                                 const char* name, TextureManager& textures) const;
    std::shared_ptr<const Body> build(const avatar::ParamWeights& weights,
                                      std::span<const avatar::MorphMask> masks = {}) const;
    // A body part as a hand pose, expression or (if asked) physics has it,
    // made again when that changes; nullptr: as the body's.
    const render::Mesh* expressedPart(Avatar& a, const std::shared_ptr<const Body>& body,
                                      size_t part, bool physics);
    // Its physics, from the joints posed this frame; moves their volumes.
    void simulate(Avatar& a, const Body& body, const glm::mat4& root, uint64_t originHandle,
                  double now);
    render::Mesh partMesh(const avatar::ShapedMesh& shaped, size_t part) const;
    const Body& bodyOf(const world::Object& avatar) const;
    // What each avatar's attachments change about it: joint positions, and
    // the bakes they use (Bake on Mesh), whose body parts are then hidden.
    void collectAttachments(const world::World& world, MeshManager& meshes);

    void updateLoading(const world::World& world, const world::Object& avatar,
                       TextureManager& textures, MeshManager& meshes, double now);

    // Turns the body toward where it should face (see the top).
    void updateFacing(Avatar& a, const world::Object& avatar, double now) const;
    void updateSize(Avatar& a, const std::shared_ptr<const Body>& body, const Uuid& id, double now);
    // Rigged mesh's joint positions and scales, for joints not animated.
    void applyOverrides(const Uuid& id, std::vector<avatar::JointPose>& pose) const;
    void animate(Avatar& a, const world::World& world, const Uuid& id, AnimationManager& animations,
                 double now);
    // Animates and poses a skeleton (an avatar's or an animated object's).
    // `root` is the avatar's frame (rootFrame), for IK goals.
    void pose(Avatar& a, const avatar::Shape& shape, const world::World& world, const Uuid& id,
              AnimationManager& animations, double now, const glm::mat4& root,
              uint64_t originHandle, const world::Object* standing);

    avatar::BaseAvatar base_;
    avatar::IkJoints ikJoints_;
    std::array<int, 2> ankles_{-1, -1}; // mAnkleLeft, mAnkleRight (BodySteps' feet)
    avatar::PhysicsRig physicsRig_;
    bool physicsOn_ = true;
    std::unordered_map<Uuid, avatar::IkGoals> ikGoals_; // scene coordinates
    std::unordered_map<Uuid, std::map<int, float>> morphs_;
    std::optional<Uuid> firstPerson_;
    std::vector<int> headJoints_; // mHead and below
    render::Renderer& renderer_;
    const ObjectMotion& motion_;
    std::shared_ptr<const Body> defaultBody_; // until an avatar's appearance arrives
    std::vector<glm::mat4> defaultJoints_;    // its rest pose
    std::unordered_map<Uuid, Avatar> avatars_;
    std::unordered_map<Uuid, Overrides> overrides_; // by skeleton owner
    // What overrides_ and bakesInUse_ were collected from: redone when the
    // world's objects or the mesh skins change.
    std::optional<std::pair<uint64_t, uint64_t>> collectedAt_;
    std::chrono::steady_clock::time_point collectedTime_{};
    uint64_t collection_ = 0; // bumped by each
    static constexpr auto kCollectInterval = std::chrono::milliseconds(250);
    std::unordered_map<Uuid, std::vector<Uuid>>
        animatedParts_;                             // animated objects' other prims, by root
    std::unordered_map<Uuid, uint64_t> bakesInUse_; // bit per texture entry index, by avatar
    // What avatars still loading wear.
    struct Worn
    {
        size_t attachments = 0;   // (their roots)
        std::vector<Uuid> meshes; // every prim's
    };
    std::unordered_map<Uuid, Worn> worn_;
    // Apart from avatars_: kept a moment for those out of the world (as
    // when they cross into another region).
    struct Loading
    {
        AvatarLoading state;
        double seen = 0.0;
    };
    std::unordered_map<Uuid, Loading> loading_;
    static constexpr double kForgetLoaded = 2.0; // seconds
    Uuid self_{};
    std::optional<float> selfYaw_;
    bool selfQuickTurn_ = false;
    // By skin; holds the skin, so its address isn't reused.
    mutable std::unordered_map<const assets::MeshSkin*,
                               std::pair<std::shared_ptr<const assets::MeshSkin>, SkinBinding>>
        bindings_;
    std::string appearanceUrl_;
    float hudAspect_ = 1.0f;
    std::unordered_set<Uuid> jelly_;
    std::unordered_map<Uuid, ImpostorUse> impostors_;
    glm::vec3 jellyColor_{0.3f};
    std::unordered_set<Uuid> silhouettes_;
    // Avatars out of sight are posed once in this many frames.
    static constexpr uint64_t kUnseenPosePeriod = 8;
    // This frame's avatar root and attachment point frames (once posed),
    // kept: every attachment asks for its avatar's.
    struct PointKey
    {
        Uuid avatar;
        int point = 0;
        bool operator==(const PointKey&) const = default;
    };
    struct PointKeyHash
    {
        size_t operator()(const PointKey& k) const
        {
            return std::hash<Uuid>()(k.avatar) ^
                   (static_cast<size_t>(k.point) * 0x9E3779B97F4A7C15ull);
        }
    };
    mutable std::unordered_map<Uuid, glm::mat4> rootFrames_;
    mutable std::unordered_map<PointKey, std::optional<glm::mat4>, PointKeyHash> attachmentFrames_;
    // The motion's time the two above are of: once it moves on they're
    // last frame's (anything asking after the avatars were drawn, sounds
    // say, mustn't leave the next frame's first askers, the camera, a
    // frame behind).
    mutable ObjectMotion::Clock::time_point framesAt_{};
    void forgetStaleFrames() const;
    // The frame of the prim an avatar sits on, in the scene; nothing if the
    // seat (or one of its link parents) isn't known yet.
    std::optional<glm::mat4> seatFrame(const world::Object& avatar, const world::World& world,
                                       uint64_t originHandle) const;
    glm::mat4 computeRootFrame(const world::Object& avatar, const world::World& world,
                               uint64_t originHandle) const;
    std::optional<glm::mat4> computeAttachmentFrame(const world::Object& avatar,
                                                    const world::World& world, int point,
                                                    uint64_t originHandle) const;
    uint64_t frame_ = 0;
    size_t drawn_ = 0;
    size_t animatedObjects_ = 0; // skeletons posed for animated objects last frame
};

} // namespace viewer
