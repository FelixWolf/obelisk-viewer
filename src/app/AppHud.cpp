// HUD attachments in a headset (App.hpp's HUD members): each HUD on a panel
// of its own showing its part of a virtual screen, where its attachment
// (HudLayout) puts it; title bars to drag them by (and hide them, or send
// them to the main menu) while the main menu's open. Temporary attachments'
// places last the session only.

#include "App.hpp"
#include "PanelGeometry.hpp"

#include "viewer/avatar/BaseAvatar.hpp"

#include <SDL3/SDL.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace fs = std::filesystem;

namespace viewer
{

namespace
{

// Title bars: this tall and at least this wide (pixels), a pixel this much
// of the view across (radians: the same size to the eye however far they
// are; about 2.5 degrees tall) but no smaller than this (m), this far above
// their HUD (in their pixels); grabbed this far past their edges too.
constexpr float kBarHeight = 40.0f;
constexpr float kBarMinWidth = 300.0f;
constexpr float kBarRadiansPerPixel = 0.0011f;
constexpr float kBarMinMetersPerPixel = 0.0006f;
constexpr float kBarGap = 6.0f;
constexpr glm::vec2 kBarMargin{24.0f, 22.0f};
// Their keys, at the right, each this wide; at least this much room left
// of them for the name, its characters about this wide (at kNamePixels).
constexpr float kKeyWidth = 76.0f;
constexpr float kSizeKeyWidth = 40.0f;
constexpr float kKeyGap = 6.0f;
constexpr float kNameMinWidth = 140.0f;
constexpr float kNamePixels = 19.0f;
constexpr float kNameCharacter = 11.0f;
// Attachment points (avatar_lad.xml): the forearms and hands (what the
// wrists and hands are without tracked controllers), the avatar's center.
constexpr int kLeftForearm = 21;
constexpr int kRightForearm = 19;
constexpr int kLeftHand = 5;
constexpr int kRightHand = 6;
constexpr int kAvatarCenter = 40;
// A HUD let go this near the main menu (across, above and below it, in
// front or behind) is held to it where it is (m).
constexpr float kMenuReachAcross = 0.15f;
constexpr float kMenuReachBelow = 0.4f;
constexpr float kMenuReachDepth = 0.3f;
// HUDs with the main menu where their points put them: on a screen under
// it, this far below, at most this tall (and as wide as the menu). On a
// wrist or hand, on a screen this tall.
constexpr float kMenuScreenGap = 0.03f;
constexpr float kHandScreenHeight = 0.2f;
// Snapping a dragged HUD: to a wrist or hand its ray passes this near; to
// an edge of the main menu its ray meets the menu this near (m), there
// this far out from it.
constexpr float kSnapReach = 0.12f;
constexpr float kMenuSnapReach = 0.15f;
constexpr float kMenuSnapGap = 0.02f;
// On the thumb's side of a wrist: this far out, this far toward the elbow;
// of a hand: this far out, this far toward the fingers.
constexpr float kWatchOut = 0.04f;
constexpr float kWatchBack = 0.05f;
constexpr float kHandOut = 0.07f;
constexpr float kHandAhead = 0.07f;
// A title bar shows while its HUD's pointed at, then this long after
// (seconds), then fades away over this long.
constexpr double kBarLinger = 2.5;
constexpr double kBarFade = 0.4;
// A HUD with a prim covering this much of the screen (its bounds, on the
// screen) is full-screen (a blindfold, a fade, a screen effect): over the
// eyes, stretched to fill the view, unless it's been placed.
constexpr float kFullScreenCover = 0.85f;

// The size keys make a HUD this much bigger or smaller.
constexpr float kSizeStep = 1.25f;
// A controller's stick pushes or pulls what it drags this fast (m/s).
constexpr float kPushSpeed = 1.5f;
// Where a dragged HUD will snap to, and its bar while it would.
constexpr glm::vec4 kSnapColor{0.33f, 0.72f, 1.0f, 0.9f};

// A frame as HUD space has it (faced from -X, +Y left, +Z up) at `center`,
// facing `eye`.
glm::mat4 hudFacing(const glm::vec3& center, const glm::vec3& eye)
{
    // panelFacing's +X right, +Y up, +Z toward the eye.
    const glm::mat4 f = panelFacing(center, eye);
    return glm::mat4(-f[2], -f[0], f[1], f[3]);
}

// A HUD space frame as panelFacing's (for render::Panel and grips).
glm::mat4 panelFrameOf(const glm::mat4& hud)
{
    return glm::mat4(-hud[1], hud[2], -hud[0], hud[3]);
}

glm::mat4 rigid(const glm::vec3& position, const glm::quat& rotation)
{
    glm::mat4 m = glm::mat4_cast(rotation);
    m[3] = glm::vec4(position, 1.0f);
    return m;
}

// Where a HUD's middle goes on the thumb's side (up, holding a
// controller: seen without turning the arm over) of a wrist (vrWrist's
// frame: +X from the little finger to the index, -Z out of the palm, the
// fingers along +Y on the left, -Y on the right), as HUD space's frame (0
// left, 1 right): `out` from it, `ahead` toward the fingers; turned a
// quarter counterclockwise as seen on the left (clockwise on the right)
// from its top toward the fingers.
glm::mat4 thumbSideSlot(size_t side, float out, float ahead)
{
    const float fingers = side == 0 ? 1.0f : -1.0f; // along +Y or -Y
    const glm::mat4 slot(glm::vec4(-1.0f, 0.0f, 0.0f, 0.0f),   // into it
                         glm::vec4(0.0f, 0.0f, fingers, 0.0f), // left: palm or back
                         glm::vec4(0.0f, fingers, 0.0f, 0.0f), // up: to the fingers
                         glm::vec4(out, fingers * ahead, 0.0f, 1.0f));
    // (about +X, into it: positive is clockwise as seen)
    return glm::rotate(slot, -fingers * glm::half_pi<float>(), glm::vec3(1.0f, 0.0f, 0.0f));
}

// On a wrist, like a watch (toward the elbow); over the hand (its fist).
glm::mat4 watchSlot(size_t side)
{
    return thumbSideSlot(side, kWatchOut, -kWatchBack);
}
glm::mat4 handSlot(size_t side)
{
    return thumbSideSlot(side, kHandOut, kHandAhead);
}

// Where a HUD's middle goes beside the main menu (in its frame: X away
// from the eyes, Y left, Z up; `half` its half size), on its left
// (`left`) or right: `out` from its edge, `up` it, turned in toward the
// eyes by `fold` (radians) about that edge.
glm::mat4 menuSideSlot(glm::vec2 half, bool left, float out, float up, float fold)
{
    const float side = left ? 1.0f : -1.0f;
    return glm::translate(glm::mat4(1.0f), glm::vec3(-0.005f, side * half.x, 0.0f)) *
           glm::rotate(glm::mat4(1.0f), side * fold, glm::vec3(0.0f, 0.0f, 1.0f)) *
           glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, side * out, up));
}

// Where a HUD's middle goes against an edge of the main menu (in its
// frame; `half` its half size), the HUD `size` big (m, across and up),
// `along` the edge (Y below or above it, Z beside it) but not past its
// ends (in the middle, if it's longer); the sides turned in by `fold`.
glm::mat4 menuEdgeSlot(HudEdge edge, glm::vec2 half, glm::vec2 size, float along, float fold)
{
    const auto slide = [](float at, float halfEdge, float halfSize)
    { return halfSize >= halfEdge ? 0.0f : std::clamp(at, -halfEdge + halfSize, halfEdge - halfSize); };
    const auto flat = [](float y, float z)
    { return glm::translate(glm::mat4(1.0f), glm::vec3(-0.005f, y, z)); };
    const glm::vec2 out = kMenuSnapGap + 0.5f * size;
    switch(edge)
    {
    case HudEdge::Below:
        return flat(slide(along, half.x, 0.5f * size.x), -half.y - out.y);
    case HudEdge::Above:
        return flat(slide(along, half.x, 0.5f * size.x), half.y + out.y);
    case HudEdge::Left:
    case HudEdge::Right:
        return menuSideSlot(half, edge == HudEdge::Left, out.x, slide(along, half.y, 0.5f * size.y),
                            fold);
    case HudEdge::None:
        break;
    }
    return flat(0.0f, 0.0f);
}

uint64_t gripId(const Uuid& root)
{
    return static_cast<uint64_t>(std::hash<Uuid>{}(root)) | 1u;
}

enum class BarKey
{
    Menu,  // with the main menu (or back in front)
    Hide,
    Reset, // in front, where its point puts it (only when it's elsewhere)
    Smaller,
    Bigger,
};

struct KeyRect
{
    BarKey key;
    glm::vec2 topLeft;
    glm::vec2 extent;
};

// A title bar's keys (pixels from its top left), right to left.
std::vector<KeyRect> barKeys(const HudPlace& place, float width)
{
    std::vector<KeyRect> keys;
    float right = width - kKeyGap;
    auto add = [&](BarKey key, float keyWidth)
    {
        keys.push_back({key, {right - keyWidth, kKeyGap}, {keyWidth, kBarHeight - 2 * kKeyGap}});
        right -= keyWidth + kKeyGap;
    };
    add(BarKey::Hide, kKeyWidth);
    add(BarKey::Menu, kKeyWidth);
    if(place.posed() || place.size != 1.0f ||
       (place.attachment != HudAttachment::Always && place.attachment != HudAttachment::MainMenu))
    {
        add(BarKey::Reset, kKeyWidth);
    }
    add(BarKey::Bigger, kSizeKeyWidth);
    add(BarKey::Smaller, kSizeKeyWidth);
    return keys;
}

// `name` cut to at most `most` characters (UTF-8), the last an ellipsis if
// it's cut; empty if not even that fits.
std::string shortened(const std::string& name, size_t most)
{
    size_t characters = 0;
    size_t cut = 0; // where the (most - 1)th character ends
    for(size_t i = 0; i < name.size(); i++)
    {
        if((static_cast<unsigned char>(name[i]) & 0xC0) != 0x80)
        {
            if(characters == most - 1)
            {
                cut = i;
            }
            characters++;
        }
    }
    if(characters <= most)
    {
        return name;
    }
    return most == 0 ? std::string() : name.substr(0, cut) + "\u2026";
}

} // namespace

float App::hudBaseScale(HudAttachment attachment) const
{
    switch(attachment)
    {
    case HudAttachment::MainMenu:
        return hudMenuScale_;
    case HudAttachment::LeftArm:
    case HudAttachment::RightArm:
    case HudAttachment::LeftHand:
    case HudAttachment::RightHand:
        return hudHandScale_;
    default:
        return hudFrontScale_;
    }
}

std::optional<glm::mat4> App::hudAnchor(HudAttachment attachment) const
{
    switch(attachment)
    {
    case HudAttachment::Never:
        return std::nullopt;
    case HudAttachment::Always:
        return hudFront_;
    case HudAttachment::MainMenu:
        return hudMenu_;
    case HudAttachment::AvatarSpace:
        return hudAvatar_;
    case HudAttachment::LeftArm:
        return hudWrists_[0];
    case HudAttachment::RightArm:
        return hudWrists_[1];
    case HudAttachment::LeftHand:
        return hudHands_[0];
    case HudAttachment::RightHand:
        return hudHands_[1];
    }
    return std::nullopt;
}

std::optional<App::HudSnap> App::hudSnapOf(const HudDrag& drag) const
{
    const VrControls::Pointer& pointer = controls_.pointer(drag.pointer);
    if(!pointer.active)
    {
        return std::nullopt;
    }
    const glm::vec3 from = pointer.origin;
    const glm::vec3 along = glm::normalize(pointer.direction);

    // The other hand's wrist or hand, whichever the ray passes nearest.
    std::optional<HudSnap> snap;
    float nearest = kSnapReach;
    for(size_t side = 0; side < 2; side++)
    {
        if(static_cast<int>(side) == drag.pointer)
        {
            continue; // the dragging hand's own
        }
        const auto offer = [&](const std::optional<glm::mat4>& anchor, const glm::mat4& slot,
                               HudAttachment attachment, const char* name)
        {
            if(!anchor)
            {
                return;
            }
            const glm::mat4 at = *anchor * slot;
            const glm::vec3 p(at[3]);
            const float t = glm::dot(p - from, along);
            const float off = glm::distance(p, from + along * t);
            if(t > 0.0f && off < nearest)
            {
                nearest = off;
                snap = HudSnap{attachment, *anchor, at, hudHandScale_ * drag.place.size, name};
            }
        };
        offer(hudWrists_[side], watchSlot(side),
              side == 0 ? HudAttachment::LeftArm : HudAttachment::RightArm,
              side == 0 ? "Left wrist" : "Right wrist");
        offer(hudHands_[side], handSlot(side),
              side == 0 ? HudAttachment::LeftHand : HudAttachment::RightHand,
              side == 0 ? "Left hand" : "Right hand");
    }
    if(snap || !hudMenu_)
    {
        return snap;
    }

    // An edge of the main menu: where the ray meets its plane, the edge
    // nearest (in its frame: X away from the eyes, Y left, Z up).
    const glm::mat4& menu = *hudMenu_;
    const glm::vec3 normal(menu[0]);
    const float facing = glm::dot(along, normal);
    if(std::abs(facing) < 1e-3f)
    {
        return std::nullopt;
    }
    const float t = glm::dot(glm::vec3(menu[3]) - from, normal) / facing;
    if(t <= 0.0f)
    {
        return std::nullopt;
    }
    const glm::vec3 local(glm::inverse(menu) * glm::vec4(from + along * t, 1.0f));
    const glm::vec2 half = hudMenuSize_ * 0.5f;
    const float scale = hudMenuScale_ * drag.place.size;
    const glm::vec2 size = drag.extent * scale; // across, up
    const float across = std::abs(local.y) <= half.x + kMenuSnapReach ? 0.0f : 1e9f;
    const float upDown = std::abs(local.z) <= half.y + kMenuSnapReach ? 0.0f : 1e9f;
    struct Edge
    {
        HudEdge edge;
        float distance;
        float along;
        const char* name;
    };
    const std::array<Edge, 4> edges = {{
        {HudEdge::Below, std::abs(local.z + half.y) + across, local.y, "Menu, below"},
        {HudEdge::Above, std::abs(local.z - half.y) + across, local.y, "Menu, above"},
        {HudEdge::Left, std::abs(local.y - half.x) + upDown, local.z, "Menu, left"},
        {HudEdge::Right, std::abs(local.y + half.x) + upDown, local.z, "Menu, right"},
    }};
    const Edge& edge = *std::ranges::min_element(edges, {}, &Edge::distance);
    if(edge.distance >= kMenuSnapReach)
    {
        return std::nullopt;
    }
    const glm::mat4 slot = menu * menuEdgeSlot(edge.edge, half, size, edge.along, hudMenuFold_);
    return HudSnap{HudAttachment::MainMenu, menu, slot, scale, edge.name, edge.edge, edge.along};
}

bool App::hudOffWindow() const
{
    return hudAsInVr_ || (headset_ && headset_->running());
}

Uuid App::hudKey(const world::Object& root)
{
    return root.attachItemId.isNull() ? root.id : root.attachItemId;
}

HudPlace App::hudPlaceOf(const Uuid& key) const
{
    if(const auto it = hudTemporary_.find(key); it != hudTemporary_.end())
    {
        return it->second;
    }
    if(const auto place = hudLayout_.get(key))
    {
        return *place;
    }
    HudPlace place;
    place.attachment = hudDefault_;
    return place;
}

void App::setHudPlace(const Uuid& key, bool temporary, std::optional<HudPlace> place)
{
    // Where new HUDs go: nothing to keep.
    HudPlace fresh;
    fresh.attachment = hudDefault_;
    if(place == fresh)
    {
        place.reset();
    }
    if(temporary)
    {
        if(place)
        {
            hudTemporary_[key] = *place;
        }
        else
        {
            hudTemporary_.erase(key);
        }
        return;
    }
    hudLayout_.set(key, place);
}

bool App::hudIsTemporary(const world::Object& root)
{
    return root.attachItemId.isNull() || (root.updateFlags & world::kFlagTemporaryOnRez) != 0;
}

std::vector<const world::Object*> App::ownHuds() const
{
    std::vector<const world::Object*> huds;
    if(!world_ || !agentKey_ || !avatars_)
    {
        return huds;
    }
    for(const auto& [key, object] : world_->objects())
    {
        if(key.region == agentKey_->region && object.parentId == agentKey_->localId &&
           avatars_->isHudPoint(avatar::attachmentPointFromState(object.state)))
        {
            huds.push_back(&object);
        }
    }
    return huds;
}

std::optional<uint16_t> App::hudSurfaceOf(const world::Object& root)
{
    if(!hudOffWindow())
    {
        return 0; // the desktop's: all over the screen
    }
    const HudPlace place = hudPlaceOf(hudKey(root));
    const bool dragged = hudDrag_ && hudDrag_->root == root.id;
    // (one where new ones go, with the main menu while it's closed: drawn
    // only if it's full-screen, which placeHud finds)
    if(!dragged &&
       (place.attachment == HudAttachment::Never ||
        (place.attachment == HudAttachment::MainMenu && !hudBars_ && !hudUnplaced(hudKey(root)))))
    {
        return std::nullopt;
    }
    // Each its own surface (after the desktop's), in the order first seen.
    const auto [it, added] =
        hudSurfaceIndex_.try_emplace(root.id, static_cast<uint16_t>(hudShown_.size() + 1));
    if(added)
    {
        HudShown shown;
        shown.id = root.id;
        shown.key = hudKey(root);
        shown.root = &root;
        shown.temporary = hudIsTemporary(root);
        shown.place = place;
        hudShown_.push_back(std::move(shown));
    }
    return it->second;
}

bool App::hudUnplaced(const Uuid& key) const
{
    const HudPlace place = hudPlaceOf(key);
    HudPlace fresh;
    fresh.attachment = hudDefault_;
    return place.attachment != HudAttachment::Never && (place == fresh || place == HudPlace{});
}

void App::beginHuds()
{
    // The layout: beside the account's chat logs (its folder there).
    const auto* login = session_ ? session_->login() : nullptr;
    std::string file;
    if(login)
    {
        const std::string folder = ChatLogs::accountFolder(login->name.first, login->name.last,
                                                           session_->loginUri());
        file = (ChatLogs::defaultRoot() / fs::path(std::u8string(folder.begin(), folder.end())) /
                "huds.llsd")
                   .string();
    }
    if(file != hudLayoutFile_)
    {
        hudLayoutFile_ = file;
        hudTemporary_.clear();
        if(file.empty())
        {
            hudLayout_.close();
        }
        else
        {
            hudLayout_.open(file);
        }
    }
    hudSurfaceIndex_.clear();
    hudLastShown_ = std::move(hudShown_);
    for(HudShown& shown : hudLastShown_)
    {
        shown.root = nullptr;
    }
    hudShown_.clear();
    hudBars_ = hudOffWindow() && mainMenu_ && mainMenu_->isOpen() && !pageIsLogin_;
}

void App::placeHud(render::Scene& scene)
{
    render::Hud& hud = scene.hud;
    hud.surfaces.resize(1 + hudShown_.size());
    render::HudSurface& main = hud.surfaces[0];
    main.crop.reset();
    if(!hudOffWindow())
    {
        main.placement = render::HudSurface::Placement::Screen;
        controls_.setGrips({});
        return;
    }
    main.placement = render::HudSurface::Placement::Hidden;
    const render::HudSurface::Rect screen = hud.screen();
    // The pick's ray was aimed at last frame's surfaces: the HUD it met is
    // on its surface as numbered this frame (HUDs are numbered as first
    // seen, which changes as their link sets update), or the pick isn't on
    // the HUD if that one isn't shown now.
    if(scene.pick && scene.pick->hudPoint && pickHud_)
    {
        const auto it = std::ranges::find(hudShown_, *pickHud_, &HudShown::id);
        if(it != hudShown_.end())
        {
            scene.pick->hudSurface = static_cast<uint16_t>(it - hudShown_.begin() + 1);
        }
        else
        {
            scene.pick->hudPoint.reset();
        }
    }

    // What HUDs are attached to. In front: ahead, turning after the head
    // (HudFollow), in the headset's own frame (so turning or walking the
    // avatar takes it along), a little below eye level, tilted up at the
    // eyes.
    const render::Camera& camera = scene.camera;
    glm::vec3 head = camera.position;
    glm::vec3 forward = camera.target - camera.position;
    glm::quat toScene(1.0f, 0.0f, 0.0f, 0.0f);
    float vrScale = 1.0f;
    if(headsetFrame_ && headsetFrame_->render && vr_.placed)
    {
        head = headsetFrame_->head.position;
        forward = headsetFrame_->head.orientation * glm::vec3(1.0f, 0.0f, 0.0f);
        toScene = vr_.heading;
        vrScale = vr_.scale;
    }
    const HudFollow::Place follow =
        hudFollow_.update(head, forward, static_cast<double>(SDL_GetTicksNS()) * 1e-9);
    const glm::vec3 pivot = camera.position - toScene * ((head - follow.pivot) * vrScale);
    const glm::vec3 ahead = toScene * follow.ahead();
    const glm::vec3 up(0.0f, 0.0f, 1.0f);
    constexpr float kBelow = 0.1f; // of the distance
    hudFront_ = hudFacing(pivot + ahead * hudDistance_ - up * (kBelow * hudDistance_), pivot);
    hudFrontScale_ = hudHeight_ / screen.extent().y; // meters a unit
    // The main menu, while it's open (its frame as HUD space's), and the
    // screen under it.
    hudMenu_.reset();
    glm::mat4 menuScreen(1.0f);
    hudMenuScale_ = hudFrontScale_;
    if(const auto page = hudBars_ ? controls_.pagePlace() : std::nullopt)
    {
        hudMenu_ = glm::mat4(-page->frame[2], -page->frame[0], page->frame[1], page->frame[3]);
        hudMenuSize_ = page->meters;
        const float height = std::min(hudHeight_, page->meters.x / hud.aspect);
        hudMenuScale_ = height / screen.extent().y;
        menuScreen =
            *hudMenu_ * glm::translate(glm::mat4(1.0f),
                                       glm::vec3(0.0f, 0.0f,
                                                 -(0.5f * page->meters.y + kMenuScreenGap +
                                                   0.5f * height)));
    }
    // The avatar's center (not turning with it). The wrists and hands
    // (both the wrist's frame, the hand's slot further along it): where the
    // controllers put them (turning as they do), else the avatar's.
    hudAvatar_ = glm::translate(glm::mat4(1.0f), camera.position);
    hudWrists_ = {};
    hudHands_ = {};
    if(headsetFrame_ && headsetFrame_->render && vr_.placed)
    {
        for(size_t h = 0; h < 2; h++)
        {
            if(headsetFrame_->hands[h].tracked)
            {
                const xr::Pose wrist = vrWrist(h);
                hudWrists_[h] = rigid(wrist.position, wrist.orientation);
                hudHands_[h] = hudWrists_[h]; // (handSlot: out over the fist)
            }
        }
    }
    if(avatars_ && agentKey_ && world_ && originHandle_)
    {
        if(const world::Object* self = world_->object(agentKey_->region, agentKey_->localId))
        {
            if(const auto center =
                   avatars_->attachmentFrame(*self, *world_, kAvatarCenter, *originHandle_))
            {
                hudAvatar_ = glm::translate(glm::mat4(1.0f), glm::vec3((*center)[3]));
            }
            const std::array<int, 2> forearms = {kLeftForearm, kRightForearm};
            const std::array<int, 2> hands = {kLeftHand, kRightHand};
            for(size_t h = 0; h < 2; h++)
            {
                if(!hudWrists_[h])
                {
                    hudWrists_[h] =
                        avatars_->attachmentFrame(*self, *world_, forearms[h], *originHandle_);
                }
                if(!hudHands_[h])
                {
                    hudHands_[h] = avatars_->attachmentFrame(*self, *world_, hands[h], *originHandle_);
                }
            }
        }
    }
    hudHandScale_ = kHandScreenHeight / screen.extent().y;

    // Each HUD's part of the screen: what it draws, cut off at the edges;
    // and how much of the screen its biggest face covers.
    std::vector<std::optional<render::HudSurface::Rect>> bounds(hudShown_.size());
    std::vector<float> biggest(hudShown_.size(), 0.0f);
    for(const render::ObjectDraw& draw : scene.objects)
    {
        if(!draw.hud || draw.pickOnly || draw.hudSurface == 0 ||
           draw.hudSurface > hudShown_.size() || !draw.mesh || !*draw.mesh)
        {
            continue;
        }
        auto& b = bounds[draw.hudSurface - 1];
        std::optional<render::HudSurface::Rect> face;
        for(int c = 0; c < 8; c++)
        {
            const glm::vec3 corner((c & 1) ? draw.mesh->boundsMax.x : draw.mesh->boundsMin.x,
                                   (c & 2) ? draw.mesh->boundsMax.y : draw.mesh->boundsMin.y,
                                   (c & 4) ? draw.mesh->boundsMax.z : draw.mesh->boundsMin.z);
            const glm::vec4 at = draw.transform * glm::vec4(corner, 1.0f);
            const glm::vec2 point(at.y, at.z);
            if(!b)
            {
                b = render::HudSurface::Rect{point, point};
            }
            b->min = glm::min(b->min, point);
            b->max = glm::max(b->max, point);
            if(!face)
            {
                face = render::HudSurface::Rect{point, point};
            }
            face->min = glm::min(face->min, point);
            face->max = glm::max(face->max, point);
        }
        const glm::vec2 covered =
            glm::max(glm::min(face->max, screen.max) - glm::max(face->min, screen.min), 0.0f);
        float& most = biggest[draw.hudSurface - 1];
        most = std::max(most, covered.x * covered.y);
    }
    const float screenArea = screen.extent().x * screen.extent().y;
    hud.eyesOverscan = vrOverscan_;
    size_t fullScreens = 0; // their title bars, stacked above the main menu

    const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    if(!hudBars_)
    {
        hudPointedAt_.clear();
    }
    std::vector<VrControls::Grip> grips;
    for(size_t i = 0; i < hudShown_.size(); i++)
    {
        HudShown& shown = hudShown_[i];
        render::HudSurface& surface = hud.surfaces[i + 1];
        surface.placement = render::HudSurface::Placement::Hidden;
        shown.frame.reset();
        if(const inventory::Item* item =
               inventory_ && !shown.root->attachItemId.isNull()
                   ? inventory_->item(shown.root->attachItemId)
                   : nullptr)
        {
            shown.name = item->name;
        }
        if(shown.name.empty())
        {
            shown.name = "HUD";
        }
        const auto rootFrame =
            originHandle_ && objects_
                ? objects_->objectFrame(*shown.root, *world_, *originHandle_, avatars_.get())
                : std::nullopt;
        if(!bounds[i] || !rootFrame)
        {
            continue;
        }
        render::HudSurface::Rect seen{glm::max(bounds[i]->min, screen.min),
                                      glm::min(bounds[i]->max, screen.max)};
        if(seen.max.x - seen.min.x < 1e-4f || seen.max.y - seen.min.y < 1e-4f)
        {
            continue; // off the screen (put away)
        }
        const glm::vec2 rootPoint((*rootFrame)[3].y, (*rootFrame)[3].z);
        const glm::vec2 offset = seen.center() - rootPoint;
        const HudPlace& place = shown.place;
        const bool dragged = hudDrag_ && hudDrag_->root == shown.id;
        // The panel it's on (its title bar over it): its frame (its
        // middle), how tall and wide (m).
        glm::mat4 panel(1.0f);
        float panelHeight = 0.0f;
        float panelWidth = 0.0f;
        bool barAlways = false;

        if(!dragged && biggest[i] >= kFullScreenCover * screenArea && hudUnplaced(shown.key))
        {
            // Full-screen: over the eyes, all of the screen (where it is on
            // it counts). Its title bar while the main menu's open, above
            // it (with any others'), always shown: it has no panel to point
            // at. Picked up by it, it's a panel hanging from it.
            surface.placement = render::HudSurface::Placement::Eyes;
            surface.crop.reset();
            if(!hudBars_ || !hudMenu_)
            {
                continue;
            }
            const float scale = hudMenuScale_;
            panelHeight = screen.extent().y * scale;
            const glm::vec3 menuUp = glm::vec3((*hudMenu_)[2]);
            const glm::vec3 menuTop =
                glm::vec3((*hudMenu_)[3]) + menuUp * (0.5f * hudMenuSize_.y + kMenuScreenGap);
            const float metersPerPixel =
                std::max(kBarMinMetersPerPixel,
                         glm::distance(menuTop, camera.position) * kBarRadiansPerPixel);
            const float stack = static_cast<float>(fullScreens++) * (kBarHeight + kBarGap);
            panel = *hudMenu_;
            panel[3] =
                glm::vec4(menuTop + menuUp * (stack * metersPerPixel - 0.5f * panelHeight), 1.0f);
            const glm::mat4 frame =
                panel * glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -offset * scale));
            shown.frame = frame;
            shown.scale = scale;
            shown.offset = offset;
            shown.extent = seen.extent();
            barAlways = true;
        }
        else
        {
            if(place.attachment == HudAttachment::MainMenu && !hudBars_)
            {
                continue; // (where new ones go, but not full-screen)
            }

            // Its root's point in the scene: being dragged, where it's dragged;
            // placed by hand, there relative to what it's attached to; else
            // where its point puts it on that one's screen (in front, if that
            // one isn't there), its size changed about its middle.
            const std::optional<glm::mat4> anchor = hudAnchor(place.attachment);
            float base = hudBaseScale(place.attachment);
            glm::mat4 laidOn = hudFront_; // the screen it's laid out on
            switch(anchor ? place.attachment : HudAttachment::Always)
            {
            case HudAttachment::MainMenu:
                laidOn = menuScreen;
                break;
            case HudAttachment::LeftArm:
                laidOn = *anchor * watchSlot(0);
                break;
            case HudAttachment::RightArm:
                laidOn = *anchor * watchSlot(1);
                break;
            case HudAttachment::LeftHand:
                laidOn = *anchor * handSlot(0);
                break;
            case HudAttachment::RightHand:
                laidOn = *anchor * handSlot(1);
                break;
            default:
                base = hudFrontScale_;
                break;
            }
            float scale = base * place.size;
            glm::mat4 frame(1.0f);
            if(dragged)
            {
                frame = hudDrag_->frame;
                scale = hudDrag_->scale;
                hudDrag_->offset = offset;
                hudDrag_->extent = seen.extent();
            }
            else if(place.attachment == HudAttachment::MainMenu && place.edge != HudEdge::None &&
                    hudMenu_)
            {
                // Against its edge (as big as it is now, the sides folded as
                // they are now), its middle as far along as it was.
                const float along = place.edge == HudEdge::Below || place.edge == HudEdge::Above
                                        ? place.position.y
                                        : place.position.z;
                frame = *hudMenu_ *
                        menuEdgeSlot(place.edge, hudMenuSize_ * 0.5f, seen.extent() * scale, along,
                                     hudMenuFold_) *
                        glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -offset * scale));
            }
            else if(place.posed() && anchor)
            {
                frame = *anchor * rigid(place.position, place.rotation);
            }
            else
            {
                frame =
                    laidOn * glm::translate(glm::mat4(1.0f),
                                            glm::vec3(0.0f, seen.center() * base - offset * scale));
            }
            shown.frame = frame;
            shown.scale = scale;
            shown.offset = offset;
            shown.extent = seen.extent();
            surface.placement = render::HudSurface::Placement::World;
            surface.crop = seen;
            surface.panel =
                frame * glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, offset * scale));
            surface.panelHeight = seen.extent().y * scale;
            panel = surface.panel;
            panelHeight = surface.panelHeight;
            panelWidth = seen.extent().x * scale;
        }

        if(!hudBars_)
        {
            continue;
        }
        // Its title bar: only while it's pointed at (or its bar is, or it's
        // dragged), and a while after, fading away.
        const uint64_t id = gripId(shown.id);
        std::optional<glm::vec2> hovered; // where on its bar
        bool pointed = dragged || barAlways;
        const glm::vec2 halfPanel = 0.5f * glm::vec2(panelWidth, panelHeight);
        const glm::mat4 toPanel = glm::inverse(panel);
        for(int p = 0; p < VrControls::kPointers; p++)
        {
            if(const auto on = controls_.gripPointed(p); on && on->first == id)
            {
                hovered = on->second;
                pointed = true;
            }
            const VrControls::Pointer& pointer = controls_.pointer(p);
            if(!pointer.active)
            {
                continue;
            }
            // (in its frame: X away from the eyes, Y left, Z up)
            const glm::vec3 from(toPanel * glm::vec4(pointer.origin, 1.0f));
            const glm::vec3 along(toPanel * glm::vec4(pointer.direction, 0.0f));
            if(along.x > 1e-4f && from.x < 0.0f)
            {
                const glm::vec3 hit = from + along * (-from.x / along.x);
                pointed = pointed ||
                          (std::abs(hit.y) <= halfPanel.x && std::abs(hit.z) <= halfPanel.y);
            }
        }
        if(pointed)
        {
            hudPointedAt_[shown.id] = now;
        }
        const auto seenAt = hudPointedAt_.find(shown.id);
        const double since = seenAt != hudPointedAt_.end() ? now - seenAt->second : 1e9;
        const auto fade =
            static_cast<float>(std::clamp(1.0 - (since - kBarLinger) / kBarFade, 0.0, 1.0));
        if(fade <= 0.0f)
        {
            continue;
        }
        // Its title bar: over it, at least as wide; its name, then its keys.
        const glm::vec3 panelTop = glm::vec3(panel[3]) + glm::vec3(panel[2]) * (0.5f * panelHeight);
        const float metersPerPixel = std::max(
            kBarMinMetersPerPixel, glm::distance(panelTop, camera.position) * kBarRadiansPerPixel);
        float keysWidth = 0.0f;
        for(const KeyRect& k : barKeys(shown.place, 0.0f))
        {
            keysWidth += k.extent.x + kKeyGap;
        }
        const float width = std::max(
            {kBarMinWidth, keysWidth + kKeyGap + kNameMinWidth, panelWidth / metersPerPixel});
        render::Panel bar;
        bar.frame = panelFrameOf(panel);
        bar.frame[3] = glm::vec4(panelTop + glm::vec3(bar.frame[1]) *
                                                ((kBarGap + 0.5f * kBarHeight) * metersPerPixel),
                                 1.0f);
        bar.size = glm::vec2(width, kBarHeight);
        bar.metersPerPixel = metersPerPixel;
        const HudSnap* snap = dragged && hudDrag_->snap ? &*hudDrag_->snap : nullptr;
        bar.boxes.push_back({{0.0f, 0.0f},
                             bar.size,
                             snap      ? kSnapColor
                             : dragged ? glm::vec4(0.30f, 0.42f, 0.62f, 0.95f)
                                       : glm::vec4(0.12f, 0.13f, 0.16f, 0.92f),
                             10.0f});
        const std::vector<KeyRect> keys = barKeys(shown.place, width);
        for(const KeyRect& k : keys)
        {
            const bool on = k.key == BarKey::Menu && place.attachment == HudAttachment::MainMenu;
            const bool over = hovered && hovered->x >= k.topLeft.x &&
                              hovered->x <= k.topLeft.x + k.extent.x &&
                              hovered->y >= k.topLeft.y && hovered->y <= k.topLeft.y + k.extent.y;
            const glm::vec4 color = on     ? glm::vec4(0.93f, 0.55f, 0.16f, 1.0f)
                                    : over ? glm::vec4(0.36f, 0.39f, 0.46f, 1.0f)
                                           : glm::vec4(0.24f, 0.26f, 0.31f, 1.0f);
            bar.boxes.push_back({k.topLeft, k.extent, color, 7.0f});
            const char* label = k.key == BarKey::Menu      ? "Menu"
                                : k.key == BarKey::Hide    ? "Hide"
                                : k.key == BarKey::Reset   ? "Reset"
                                : k.key == BarKey::Smaller ? "-"
                                                           : "+";
            const bool sign = k.key == BarKey::Smaller || k.key == BarKey::Bigger;
            bar.texts.push_back({label, k.topLeft + k.extent * 0.5f, sign ? 26.0f : 17.0f,
                                 glm::vec4(1.0f), 0.0f, false});
        }
        // The name, cut to fit left of the keys (the "≡ " before it counts).
        const float nameRight = keys.empty() ? width : keys.back().topLeft.x;
        const auto fits =
            static_cast<size_t>(std::max(0.0f, (nameRight - 2.0f * kKeyGap) / kNameCharacter));
        // (dragged to snap somewhere: where)
        const std::string name = snap ? std::string("\u2192 ") + snap->name : "\u2261 " + shown.name;
        bar.texts.push_back({shortened(name, fits),
                             {nameRight * 0.5f, kBarHeight * 0.5f},
                             kNamePixels,
                             glm::vec4(0.92f, 0.93f, 0.96f, 1.0f),
                             0.0f,
                             false});
        shown.bar = bar.frame;
        shown.barSize = bar.size;
        for(render::Panel::Box& box : bar.boxes)
        {
            box.color.a *= fade;
        }
        for(render::Panel::Text& text : bar.texts)
        {
            text.color.a *= fade;
        }
        grips.push_back({id, bar.frame, bar.size, metersPerPixel, kBarMargin});
        scene.panels.push_back(std::move(bar));
    }
    controls_.setGrips(std::move(grips));
    if(hudDrag_ && hudBars_)
    {
        showHudSnaps(scene);
    }
}

void App::showHudSnaps(render::Scene& scene) const
{
    const glm::vec3 eye = controls_.eye();
    // Where it could snap to: a ring at each (facing the eyes, the same
    // size to them however far).
    auto ring = [&](const glm::vec3& at)
    {
        render::Panel panel;
        panel.frame = panelFrameOf(hudFacing(at, eye));
        panel.metersPerPixel = glm::distance(at, eye) * kBarRadiansPerPixel;
        panel.size = glm::vec2(40.0f);
        panel.wedges.push_back({panel.size * 0.5f, 12.0f, 17.0f, 0.0f, glm::two_pi<float>(),
                                kSnapColor, kSnapColor});
        scene.panels.push_back(std::move(panel));
    };
    for(size_t side = 0; side < 2; side++)
    {
        if(static_cast<int>(side) == hudDrag_->pointer)
        {
            continue;
        }
        if(hudWrists_[side])
        {
            ring(glm::vec3((*hudWrists_[side] * watchSlot(side))[3]));
        }
        if(hudHands_[side])
        {
            ring(glm::vec3((*hudHands_[side] * handSlot(side))[3]));
        }
    }
    if(hudMenu_)
    {
        const glm::vec2 half = hudMenuSize_ * 0.5f;
        const float out = kMenuSnapGap + 0.03f;
        for(const float z : {-half.y - out, half.y + out})
        {
            ring(glm::vec3(*hudMenu_ * glm::vec4(-0.005f, 0.0f, z, 1.0f)));
        }
        for(const bool left : {true, false})
        {
            ring(glm::vec3((*hudMenu_ * menuSideSlot(half, left, out, 0.0f, hudMenuFold_))[3]));
        }
    }
    // Where it'll go if let go now: its outline there.
    const auto& snap = hudDrag_->snap;
    const glm::vec2 meters = hudDrag_->extent * (snap ? snap->scale : 0.0f);
    if(!snap || meters.x < 1e-4f || meters.y < 1e-4f)
    {
        return;
    }
    render::Panel ghost;
    ghost.frame = panelFrameOf(snap->slot);
    ghost.metersPerPixel = 0.0005f;
    ghost.size = meters / ghost.metersPerPixel;
    const float line = std::max(3.0f, 0.03f * std::min(ghost.size.x, ghost.size.y));
    const glm::vec4 fill(kSnapColor.r, kSnapColor.g, kSnapColor.b, 0.22f);
    ghost.boxes.push_back({{0.0f, 0.0f}, ghost.size, fill, 2.0f * line});
    ghost.boxes.push_back({{0.0f, 0.0f}, {ghost.size.x, line}, kSnapColor, 0.0f});
    ghost.boxes.push_back({{0.0f, ghost.size.y - line}, {ghost.size.x, line}, kSnapColor, 0.0f});
    ghost.boxes.push_back({{0.0f, 0.0f}, {line, ghost.size.y}, kSnapColor, 0.0f});
    ghost.boxes.push_back({{ghost.size.x - line, 0.0f}, {line, ghost.size.y}, kSnapColor, 0.0f});
    scene.panels.push_back(std::move(ghost));
}

void App::updateHudDrag(double now)
{
    const float seconds = static_cast<float>(std::clamp(now - hudDragAt_, 0.0, 0.1));
    hudDragAt_ = now;

    // A title bar pressed: its key, else it's picked up.
    if(const auto press = controls_.takeGripPress(); press && !hudDrag_)
    {
        const auto shown = std::ranges::find_if(
            hudLastShown_, [&](const HudShown& s) { return gripId(s.id) == press->id && s.frame; });
        if(shown != hudLastShown_.end())
        {
            HudPlace place = shown->place;
            std::optional<BarKey> key;
            for(const KeyRect& k : barKeys(place, shown->barSize.x))
            {
                if(press->pixel.x >= k.topLeft.x && press->pixel.x <= k.topLeft.x + k.extent.x &&
                   press->pixel.y >= k.topLeft.y && press->pixel.y <= k.topLeft.y + k.extent.y)
                {
                    key = k.key;
                }
            }
            if(key)
            {
                // Where its point puts it, on what the key says; or as it
                // is, bigger or smaller about its middle.
                HudPlace next;
                next.size = place.size;
                switch(*key)
                {
                case BarKey::Menu:
                    next.attachment = place.attachment == HudAttachment::MainMenu
                                          ? HudAttachment::Always
                                          : HudAttachment::MainMenu;
                    break;
                case BarKey::Hide:
                    next.attachment = HudAttachment::Never;
                    break;
                case BarKey::Reset:
                    next = HudPlace{};
                    break;
                case BarKey::Smaller:
                case BarKey::Bigger:
                    next = place;
                    next.size = std::clamp(place.size * (*key == BarKey::Bigger ? kSizeStep
                                                                                : 1.0f / kSizeStep),
                                           kHudSizeMin, kHudSizeMax);
                    if(place.posed() && place.edge == HudEdge::None)
                    {
                        // (its root's point moved so its middle stays)
                        const glm::vec2 shift =
                            shown->offset * shown->scale * (1.0f - next.size / place.size);
                        next.position += place.rotation * glm::vec3(0.0f, shift);
                    }
                    break;
                }
                setHudPlace(shown->key, shown->temporary, next);
            }
            else
            {
                const VrControls::Pointer& pointer = controls_.pointer(press->pointer);
                const glm::vec3 at = pointer.origin + pointer.direction * press->distance;
                hudDrag_ = HudDrag{shown->id,
                                   shown->key,
                                   shown->temporary,
                                   press->pointer,
                                   glm::vec3(glm::inverse(*shown->frame) * glm::vec4(at, 1.0f)),
                                   press->distance,
                                   shown->scale, // as big as it is
                                   *shown->frame,
                                   place,
                                   shown->offset,
                                   shown->extent,
                                   std::nullopt};
            }
        }
    }
    if(!hudDrag_)
    {
        return;
    }

    const VrControls::Pointer& pointer = controls_.pointer(hudDrag_->pointer);
    // Following the pointer: the point it was picked up by stays on the
    // ray, as far along it (a controller's stick pushes it away or pulls it
    // nearer), the HUD facing the eyes.
    if(pointer.menuAt && std::abs(pointer.stick.y) > 0.2f)
    {
        hudDrag_->distance =
            std::clamp(hudDrag_->distance + pointer.stick.y * kPushSpeed * seconds, 0.15f, 6.0f);
    }
    const glm::vec3 at = pointer.origin + pointer.direction * hudDrag_->distance;
    glm::mat4 frame = hudFacing(at, controls_.eye());
    frame[3] = glm::vec4(at - glm::mat3(frame) * hudDrag_->grab, 1.0f);
    hudDrag_->frame = frame;
    hudDrag_->snap = hudSnapOf(*hudDrag_);
    if(controls_.holdsGrip(hudDrag_->pointer))
    {
        return;
    }

    // Let go: where it snaps to, its middle there; else held to the main
    // menu if it's near that, else where it is around the avatar (as big
    // as it is).
    HudPlace place = hudDrag_->place;
    place.edge = HudEdge::None;
    glm::mat4 anchor = hudAvatar_;
    if(const auto& snap = hudDrag_->snap)
    {
        place.attachment = snap->attachment;
        place.edge = snap->edge;
        anchor = snap->anchor;
        frame = snap->slot;
        if(snap->edge == HudEdge::None)
        {
            frame = frame * glm::translate(glm::mat4(1.0f),
                                           glm::vec3(0.0f, -hudDrag_->offset * snap->scale));
        }
        else
        {
            // (its middle: kept as far along the edge as it was snapped)
            const glm::vec3 middle(glm::inverse(anchor) * frame[3]);
            const bool across = snap->edge == HudEdge::Below || snap->edge == HudEdge::Above;
            frame[3] = anchor * glm::vec4(middle.x, across ? snap->along : middle.y,
                                          across ? middle.z : snap->along, 1.0f);
        }
    }
    else
    {
        place.attachment = HudAttachment::AvatarSpace;
        if(hudMenu_)
        {
            // In the menu's frame: X away from the eyes, Y left, Z up.
            const glm::vec3 local(glm::inverse(*hudMenu_) * glm::vec4(at, 1.0f));
            const glm::vec2 half = hudMenuSize_ * 0.5f;
            if(std::abs(local.x) < kMenuReachDepth &&
               std::abs(local.y) < half.x + kMenuReachAcross && local.z < half.y + kMenuReachAcross &&
               local.z > -half.y - kMenuReachBelow)
            {
                anchor = *hudMenu_;
                place.attachment = HudAttachment::MainMenu;
            }
        }
        place.size = std::clamp(hudDrag_->scale / hudBaseScale(place.attachment), kHudSizeMin,
                                kHudSizeMax);
    }
    const glm::mat4 local = glm::inverse(anchor) * frame;
    place.position = glm::vec3(local[3]);
    place.rotation = glm::normalize(glm::quat_cast(glm::mat3(local)));
    setHudPlace(hudDrag_->key, hudDrag_->temporary, place);
    hudDrag_.reset();
}

} // namespace viewer
