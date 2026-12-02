#pragma once

// The pointer: a ray into the scene (from the mouse now, from a VR
// controller later) and what it's on. Each frame it asks the renderer to
// pick along the ray (Scene::pick); the answer, a frame or two later, says
// which prim and face it's on and where. Pressing the button on something a
// script listens to touches it (ObjectGrab), letting go releases it
// (ObjectDeGrab), as the official viewer's left click (lltoolpie.cpp).
// A physical object we may move is picked up instead (touched too): held
// where the ray hit it, at that distance along the ray as it turns, the
// region pulling it there (ObjectGrabUpdate's grab position), as the
// official viewer's physical grab (lltoolgrab.cpp). Only within the grab
// distance of our avatar, and held no further. Held with a controller and
// turning (its grip squeezed), it turns as the hand does instead of moving
// (ObjectSpinUpdate), as the official viewer spins with Ctrl+Shift held.

#include "ObjectView.hpp"

#include "viewer/render/Renderer.hpp"
#include "viewer/render/Scene.hpp"
#include "viewer/session/Session.hpp"
#include "viewer/world/World.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <optional>

namespace viewer
{

class PointerController
{
public:
    struct Ray
    {
        glm::vec3 origin{0.0f}; // scene coordinates
        glm::vec3 direction{1.0f, 0.0f, 0.0f};
        // Where it meets the HUD (HUD space Y and Z), if it does.
        std::optional<glm::vec2> hudPoint;
        uint16_t hudSurface = 0; // the HUD surface it meets (render::Hud::surfaces)
        // The controller's orientation (scene), if a controller casts it
        // (not the mouse): what's held up turns with it.
        std::optional<glm::quat> orientation;
    };

    // What the pointer is on.
    struct Hover
    {
        world::ObjectKey key;
        int face = 0;
        bool hud = false;
        bool touchable = false;  // a script listens for touches
        uint8_t clickAction = 0; // world::ClickAction
        bool attachment = false; // worn (a HUD's too)
        // Physical, ours to move (move permission, not a pathfinding
        // character, not worn): pressing picks it up.
        bool movable = false;
        render::PickHit hit;
    };

    // This frame's ray (nothing: the pointer is elsewhere, over the UI say):
    // asks the renderer to pick along it.
    void aim(render::Scene& scene, const std::optional<Ray>& ray);
    // Takes the renderer's answer, if one came back. Further than the
    // select distance from `from` (our avatar; nothing: no limit), it's
    // only on people: what they wear is them (so it isn't clicked), other
    // things aren't on it. The HUD is never too far.
    void update(render::Renderer& renderer, const world::World& world, const ObjectView& objects,
                std::optional<glm::vec3> from = std::nullopt);
    // Meters (as the official MaxSelectDistance, from our avatar).
    void setSelectDistance(float meters) { selectDistance_ = meters; }
    // Meters from our avatar a physical object can be picked up and held
    // at (no further than the select distance, whatever this says).
    void setGrabDistance(float meters) { grabDistance_ = meters; }
    // Holding a physical object up (not only touching it).
    bool carrying() const { return grabbed_ && grabbed_->carry.has_value(); }
    // What's held turns with the controller (Ray::orientation) rather than
    // moving, while this is on.
    void setTurning(bool on) { turning_ = on; }
    // What it's on as seen (the hand cursor, the tooltip: the official
    // hover's pick).
    const std::optional<Hover>& hover() const { return hover_; }
    // What a press would touch: as seen, or what the transparent pick hits
    // (every face, whatever its alpha), as the official left click chooses
    // (lltoolpie.cpp handleMouseDown): the transparent one if both are the
    // same prim or either is nothing, if it's worn, or if clicking it does
    // something; else the seen one if it's worn or clickable; else the
    // transparent one. An invisible button in front of what shows is
    // pressed, not what's behind it.
    const std::optional<Hover>& pressed() const { return press_; }

    // The main button: touches what's hovered, if a script listens to it.
    // `originHandle` is the scene's origin region, `agentRegion` the one
    // touch positions are given in.
    void press(session::Session& session, const world::World& world, const ObjectView& objects,
               const AvatarView* avatars, uint64_t originHandle, uint64_t agentRegion);
    // Touches `target` (as seen earlier: the radial menu's "Touch") and lets
    // go at once, as the official pie menu's touch (handle_object_touch).
    void touch(session::Session& session, const world::World& world, const ObjectView& objects,
               const AvatarView* avatars, uint64_t originHandle, uint64_t agentRegion,
               const Hover& target);
    void release(session::Session& session);
    // Once a frame while pressed: where on the touched prim the pointer is
    // now, sent when it changes (ObjectGrabUpdate; off the prim: face -1),
    // as the official viewer's non-physical grab (lltoolgrab.cpp); or, held
    // up, where the region should pull it (above the ground). `now` in
    // nanoseconds.
    void drag(session::Session& session, const world::World& world, uint64_t originHandle,
              uint64_t agentRegion, uint64_t now);

private:
    void grab(session::Session& session, const world::World& world, const ObjectView& objects,
              const AvatarView* avatars, uint64_t originHandle, uint64_t agentRegion,
              const Hover& target);
    uint64_t nextRequest_ = 1;
    uint64_t latestRequest_ = 0;
    bool aimed_ = false;
    float selectDistance_ = 8.0f;
    float grabDistance_ = 5.0f;
    bool turning_ = false;
    std::optional<glm::vec3> from_; // our avatar, as update() was told
    std::optional<Ray> ray_;        // the latest aimed
    std::optional<Hover> hover_;
    std::optional<Hover> transparent_; // the transparent pick's
    std::optional<Hover> press_;
    // Where on the hovered prim the pointer is (positions in the agent's
    // region's coordinates; HUD hits stay in HUD space).
    static session::Session::TouchSurface surfaceOf(const Hover& hover, uint64_t originHandle,
                                                    uint64_t agentRegion);

    struct Grab
    {
        uint64_t region = 0;
        uint32_t localId = 0;
        world::ObjectKey key;
        Uuid object;
        protocol::Vector3 offset{};             // as ObjectGrab's
        protocol::Vector3 position{};           // the first touch's (region coordinates)
        session::Session::TouchSurface surface; // the last sent
        uint64_t sentAt = 0;                    // nanoseconds
        // Held up (a physical object): where along the ray, in the scene.
        struct Carry
        {
            glm::vec3 direction{1.0f, 0.0f, 0.0f}; // the ray's, picked up
            float distance = 0.0f;                 // along it, from its origin
            glm::vec3 rootOffset{0.0f};            // from there to the link set's root
            glm::vec3 target{0.0f};                // last sent (scene)
            // Turning it by hand: the controller's and the root's rotations
            // when that began, the root's last sent and when.
            bool turning = false;
            glm::quat hand{1.0f, 0.0f, 0.0f, 0.0f};
            glm::quat rootRotation{1.0f, 0.0f, 0.0f, 0.0f};
            glm::quat spun{1.0f, 0.0f, 0.0f, 0.0f};
            uint64_t spunAt = 0; // nanoseconds
        };
        std::optional<Carry> carry;
    };
    std::optional<Grab> grabbed_;
};

} // namespace viewer
