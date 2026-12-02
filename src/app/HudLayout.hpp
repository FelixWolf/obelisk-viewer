#pragma once

// Where each HUD attachment is shown in a headset, overriding where its
// attachment point puts it (only how it's shown: nothing is moved, in the
// world or on the desktop). Kept by the inventory item it's worn from (the
// attached object's own id is new each time it's rezzed: every login), for
// this account only, in an LLSD file
// (written as notation; any LLSD is read, or JSON of the same shape):
//
//   {
//     '<item id>': {
//       'position': [x, y, z],
//       'rotation': [x, y, z, w],
//       'attachment': <HudAttachment, as an integer>,
//       'size': s,
//       'edge': <HudEdge, as an integer>
//     },
//     ...
//   }
//
// `position` and `rotation`: where its root's point is (HUD space's frame
// there: faced from -X, +Y left, +Z up) relative to what it's attached to
// (meters). A rotation of all zeros: not placed by hand; it's where its
// point puts it on that attachment's screen. `size`: how much bigger than
// that attachment makes HUDs (1 if it's missing). `edge`: snapped to that
// edge of the main menu (0 or missing: not), laid against it however big
// it and the menu are and however its sides fold (vr.hud_menu_fold); then
// only `position`'s along the edge counts (its y below or above, its z
// left or right, of where its middle is), the rest being where it was
// when snapped.

#include "viewer/core/Uuid.hpp"
#include "viewer/llsd/Value.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <unordered_map>

namespace viewer
{

enum class HudAttachment : int32_t
{
    Never = 0,       // hidden
    Always = 1,      // on the panel in front (turning after the head)
    MainMenu = 2,    // with the main menu, while it's open
    AvatarSpace = 3, // at the avatar's center, not turning with it
    LeftArm = 4,     // the left forearm
    RightArm = 5,    // the right forearm
    LeftHand = 6,    // held over the left hand
    RightHand = 7,   // held over the right hand
};

enum class HudEdge : int32_t
{
    None = 0,
    Below = 1,
    Above = 2,
    Left = 3,
    Right = 4,
};

// How small or big a HUD can be made (HudPlace::size).
constexpr float kHudSizeMin = 0.2f;
constexpr float kHudSizeMax = 5.0f;

struct HudPlace
{
    HudAttachment attachment = HudAttachment::Always;
    glm::vec3 position{0.0f};
    glm::quat rotation{0.0f, 0.0f, 0.0f, 0.0f}; // all zeros: where its point puts it
    float size = 1.0f;
    HudEdge edge = HudEdge::None; // (with the main menu)
    // Placed by hand (a pose of its own), not where its point puts it.
    bool posed() const { return glm::length(rotation) > 1e-3f; }
    bool operator==(const HudPlace&) const = default;
};

class HudLayout
{
public:
    // The file's contents, and back (entries it can't read are skipped).
    static llsd::Value toLlsd(const std::unordered_map<Uuid, HudPlace>& places);
    static std::unordered_map<Uuid, HudPlace> fromLlsd(const llsd::Value& value);

    // The places in `file` (none if there's none, or it's empty: nothing
    // is kept).
    void open(std::filesystem::path file);
    void close();

    std::optional<HudPlace> get(const Uuid& object) const;
    // Placed (nothing: back to the default); written out at once.
    void set(const Uuid& object, std::optional<HudPlace> place);

private:
    void save() const;

    std::filesystem::path file_;
    std::unordered_map<Uuid, HudPlace> places_;
};

} // namespace viewer
