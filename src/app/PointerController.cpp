#include "PointerController.hpp"

#include "viewer/core/Log.hpp"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>

namespace viewer
{

namespace
{

protocol::Vector3 toVector(const glm::vec3& v)
{
    return {v.x, v.y, v.z};
}

// A region's south-west corner, in global meters.
glm::vec2 cornerOf(uint64_t handle)
{
    return {static_cast<float>(handle >> 32), static_cast<float>(handle & 0xFFFFFFFFu)};
}

// UpdateFlags bits only picking things up needs (object_flags.h).
constexpr uint32_t kFlagObjectMove = 1u << 8;      // we may move it
constexpr uint32_t kFlagAffectsNavmesh = 1u << 12; // "permanent": moved only from its region
constexpr uint32_t kFlagCharacter = 1u << 13;      // a pathfinding character

// The highest a held object is pulled (as objects can be placed).
constexpr float kMaxHeight = 4096.0f;
// Held, it's pulled anew once its target moves this far (meters), at most
// this often (nanoseconds): the region eases it there meanwhile.
constexpr float kCarryStep = 0.01f;
constexpr uint64_t kCarryInterval = 33'000'000u;
// And turned anew once it should be this much further round (radians).
constexpr float kSpinStep = glm::radians(1.0f);

// How far apart two rotations are (radians, the shorter way).
float angleBetween(const glm::quat& a, const glm::quat& b)
{
    return 2.0f * std::acos(std::min(1.0f, std::abs(glm::dot(a, b))));
}

} // namespace

void PointerController::aim(render::Scene& scene, const std::optional<Ray>& ray)
{
    aimed_ = ray.has_value();
    if(ray)
    {
        ray_ = ray; // (kept while it's away: what's held stays put)
    }
    else
    {
        scene.pick.reset();
        hover_.reset();
        transparent_.reset();
        press_.reset();
        return;
    }
    render::PickRequest request;
    request.id = nextRequest_++;
    request.origin = ray->origin;
    request.direction = glm::normalize(ray->direction);
    request.hudPoint = ray->hudPoint;
    request.hudSurface = ray->hudSurface;
    scene.pick = request;
    latestRequest_ = request.id;
}

void PointerController::update(render::Renderer& renderer, const world::World& world,
                               const ObjectView& objects, std::optional<glm::vec3> from)
{
    from_ = from;
    const auto result = renderer.takePick();
    if(!result || !aimed_)
    {
        return;
    }
    auto hoverOf = [&](const render::PickHit& hit) -> std::optional<Hover>
    {
        const auto picked = objects.resolvePick(hit.pickId);
        const world::Object* object =
            picked ? world.object(picked->key.region, picked->key.localId) : nullptr;
        if(!object)
        {
            return std::nullopt;
        }
        Hover hover;
        hover.key = picked->key;
        hover.face = picked->face;
        if(!hit.hud && from && glm::length(hit.position - *from) > selectDistance_)
        {
            // Too far: only someone (what they wear is them), as far as
            // they're seen.
            for(int depth = 0; object->type != world::ObjectType::Avatar; depth++)
            {
                object = object->parentId != 0 && depth < 16
                             ? world.object(object->region, object->parentId)
                             : nullptr;
                if(!object)
                {
                    return std::nullopt;
                }
            }
            hover.key = {object->region, object->localId};
            hover.face = 0;
        }
        hover.hud = hit.hud;
        hover.hit = hit;
        if(object->type == world::ObjectType::Avatar)
        {
            // Someone (their body, name tag or impostor): not their seat's.
            return hover;
        }
        const world::Object& root = ObjectView::linkRoot(*object, world);
        hover.touchable = ObjectView::touchable(*object, root);
        hover.clickAction = ObjectView::clickAction(*object, root);
        hover.attachment = root.parentId != 0; // its root sits on an avatar
        hover.movable = !hover.hud && !hover.attachment &&
                        ((object->updateFlags | root.updateFlags) & world::kFlagUsePhysics) &&
                        (root.updateFlags & kFlagObjectMove) &&
                        !((object->updateFlags | root.updateFlags) & kFlagCharacter);
        return hover;
    };
    hover_ = hoverOf(*result);
    transparent_ = hoverOf(result->transparent);

    // What a press would touch, as the official left click chooses.
    const auto& t = transparent_;
    const auto& v = hover_;
    auto actionable = [](const Hover& h)
    { return h.touchable || h.clickAction != world::ClickAction::Touch; };
    if(!t || !v || t->key == v->key || t->attachment || actionable(*t))
    {
        press_ = t ? t : v;
    }
    else if(v->attachment || actionable(*v))
    {
        press_ = v;
    }
    else
    {
        press_ = t;
    }
}

void PointerController::press(session::Session& session, const world::World& world,
                              const ObjectView& objects, const AvatarView* avatars,
                              uint64_t originHandle, uint64_t agentRegion)
{
    release(session);
    if(!press_)
    {
        return;
    }
    if(press_->clickAction != world::ClickAction::Touch &&
       press_->clickAction != world::ClickAction::Sit)
    {
        // Pay, buy, open, play, zoom: not yet; a touch meanwhile. (Sit is
        // the app's: here only when it can't sit, seated already.)
        log::info("click action {} isn't supported yet: touching instead", press_->clickAction);
    }
    grab(session, world, objects, avatars, originHandle, agentRegion, *press_);
}

void PointerController::touch(session::Session& session, const world::World& world,
                              const ObjectView& objects, const AvatarView* avatars,
                              uint64_t originHandle, uint64_t agentRegion, const Hover& target)
{
    release(session);
    grab(session, world, objects, avatars, originHandle, agentRegion, target);
    release(session);
}

void PointerController::grab(session::Session& session, const world::World& world,
                             const ObjectView& objects, const AvatarView* avatars,
                             uint64_t originHandle, uint64_t agentRegion, const Hover& target)
{
    if(!target.touchable && !target.movable)
    {
        return;
    }
    const world::Object* object = world.object(target.key.region, target.key.localId);
    if(!object)
    {
        return;
    }
    // From the prim to its root, in the root's frame (lltoolgrab.cpp).
    const world::Object& root = ObjectView::linkRoot(*object, world);
    const auto frame = objects.objectFrame(*object, world, originHandle, avatars);
    const auto rootFrame = objects.objectFrame(root, world, originHandle, avatars);
    glm::vec3 grabOffset(0.0f);
    if(frame && rootFrame)
    {
        const glm::mat3 rootRotation(*rootFrame);
        grabOffset =
            glm::transpose(rootRotation) * (glm::vec3((*rootFrame)[3]) - glm::vec3((*frame)[3]));
    }
    const session::Session::TouchSurface surface = surfaceOf(target, originHandle, agentRegion);
    // Picked up: a physical object we may move, near enough (a permanent
    // one only from its own region), along a ray that's there.
    std::optional<Grab::Carry> carry;
    const bool permanentElsewhere =
        (root.updateFlags & kFlagAffectsNavmesh) && root.region != agentRegion;
    const float reach = std::min(grabDistance_, selectDistance_);
    const bool near = from_ && glm::length(target.hit.position - *from_) <= reach;
    if(target.movable && !permanentElsewhere && near && ray_ && rootFrame)
    {
        Grab::Carry c;
        c.direction = glm::normalize(ray_->direction);
        c.distance = glm::length(target.hit.position - ray_->origin);
        // From where it's held on the ray (not quite the hit, which an
        // older ray found) to the root: it doesn't jump when picked up.
        c.target = glm::vec3((*rootFrame)[3]);
        c.rootOffset = c.target - (ray_->origin + c.direction * c.distance);
        carry = c;
        log::info("picked {} up, {:.1f} m along the ray", object->id.toString(), c.distance);
    }
    else
    {
        // Why not (touched instead, if a script listens).
        const uint32_t flags = object->updateFlags | root.updateFlags;
        log::info("not picking {} up:{}{}{}{}{}{}", object->id.toString(),
                  (flags & world::kFlagUsePhysics) ? "" : " not physical",
                  (root.updateFlags & kFlagObjectMove) ? "" : " no move permission",
                  (flags & kFlagCharacter) ? " a pathfinding character" : "",
                  target.attachment || target.hud ? " worn" : "",
                  target.movable && !near ? " too far" : "",
                  target.movable && permanentElsewhere ? " permanent, in another region" : "");
        if(!target.touchable)
        {
            return;
        }
    }
    session.touchObject(object->region, object->localId, toVector(grabOffset), surface);
    grabbed_ = Grab{object->region,   object->localId, target.key, object->id, toVector(grabOffset),
                    surface.position, surface,         0,          carry};
    log::info("touched {} (face {}{}): uv {:.3f} {:.3f}, st {:.3f} {:.3f}, at {:.3f} {:.3f} {:.3f}",
              object->id.toString(), target.face, target.hud ? ", HUD" : "", surface.uv.x,
              surface.uv.y, surface.st.x, surface.st.y, surface.position.x, surface.position.y,
              surface.position.z);
}

session::Session::TouchSurface
PointerController::surfaceOf(const Hover& hover, uint64_t originHandle, uint64_t agentRegion)
{
    const render::PickHit& hit = hover.hit;
    glm::vec3 position = hit.position;
    if(!hit.hud)
    {
        position += glm::vec3(cornerOf(originHandle) - cornerOf(agentRegion), 0.0f);
    }
    session::Session::TouchSurface surface;
    surface.uv = {hit.uv.x, hit.uv.y, 0.0f};
    surface.st = {hit.st.x, hit.st.y, 0.0f};
    surface.face = hover.face;
    surface.position = toVector(position);
    surface.normal = toVector(hit.normal);
    surface.binormal = toVector(hit.binormal);
    return surface;
}

void PointerController::drag(session::Session& session, const world::World& world,
                             uint64_t originHandle, uint64_t agentRegion, uint64_t now)
{
    if(!grabbed_)
    {
        return;
    }
    if(grabbed_->sentAt == 0)
    {
        grabbed_->sentAt = now; // pressed this frame: the grab said where
        return;
    }
    if(auto& carry = grabbed_->carry)
    {
        if(!ray_)
        {
            return;
        }
        const glm::vec3 direction = glm::normalize(ray_->direction);
        // Turning it (asked for, with a controller's orientation to turn
        // by), or moving it: one or the other, never both at once.
        const bool turning = turning_ && ray_->orientation;
        if(turning != carry->turning)
        {
            carry->turning = turning;
            log::info("{} turning {}", turning ? "started" : "stopped",
                      grabbed_->object.toString());
            if(turning)
            {
                // From the hand and the object as they are now.
                const world::Object* held = world.object(grabbed_->region, grabbed_->localId);
                carry->hand = glm::normalize(*ray_->orientation);
                carry->rootRotation =
                    held ? glm::normalize(ObjectView::linkRoot(*held, world).rotation)
                         : carry->spun;
                carry->spun = carry->rootRotation;
                carry->spunAt = 0;
                session.startSpin(grabbed_->region, grabbed_->object);
            }
            else
            {
                session.stopSpin(grabbed_->region, grabbed_->object);
                // Moving again from where it was left, on the ray as it
                // points now (the wrist turned it some).
                carry->direction = direction;
                carry->rootOffset = carry->target - (ray_->origin + direction * carry->distance);
            }
        }
        if(turning)
        {
            // As the hand has turned since: round the world's axes, from the
            // rotation it had then.
            const glm::quat turn = glm::normalize(*ray_->orientation * glm::inverse(carry->hand));
            const glm::quat rotation = glm::normalize(turn * carry->rootRotation);
            if(angleBetween(rotation, carry->spun) >= kSpinStep &&
               now - carry->spunAt >= kCarryInterval)
            {
                session.spinObject(grabbed_->region, grabbed_->object,
                                   {rotation.x, rotation.y, rotation.z, rotation.w});
                carry->spun = rotation;
                carry->spunAt = now;
            }
            return; // held where it is meanwhile
        }
        // Held the same way on the ray as it swings: the offset to the root
        // swings with it.
        const glm::quat turn(carry->direction, direction); // from one to the other
        glm::vec3 target = ray_->origin + direction * carry->distance + turn * carry->rootOffset;
        // No further from us than it could be picked up from.
        if(from_)
        {
            const float reach = std::min(grabDistance_, selectDistance_);
            const glm::vec3 away = target - *from_;
            if(glm::length(away) > reach)
            {
                target = *from_ + glm::normalize(away) * reach;
            }
        }
        // In its region's coordinates, above the ground, not too high.
        glm::vec3 inRegion =
            target + glm::vec3(cornerOf(originHandle) - cornerOf(grabbed_->region), 0.0f);
        if(const world::RegionTerrain* terrain = world.terrain(grabbed_->region))
        {
            inRegion.z = std::max(inRegion.z, terrain->heightAt(inRegion.x, inRegion.y));
        }
        inRegion.z = std::min(inRegion.z, kMaxHeight);
        target = inRegion - glm::vec3(cornerOf(originHandle) - cornerOf(grabbed_->region), 0.0f);
        if(glm::length(target - carry->target) < kCarryStep ||
           now - grabbed_->sentAt < kCarryInterval)
        {
            return;
        }
        const auto sinceLast = static_cast<uint32_t>((now - grabbed_->sentAt) / 1'000'000u);
        session.dragObject(grabbed_->region, grabbed_->object, grabbed_->offset, toVector(inRegion),
                           sinceLast, grabbed_->surface);
        carry->target = target;
        grabbed_->sentAt = now;
        return;
    }
    // On the prim it holds: where; off it, nowhere on it (as the official
    // pick of that object alone finds no surface).
    session::Session::TouchSurface surface;
    // (Through the transparent pick first: the grab came from it, mostly.)
    if(transparent_ && transparent_->key == grabbed_->key)
    {
        surface = surfaceOf(*transparent_, originHandle, agentRegion);
    }
    else if(hover_ && hover_->key == grabbed_->key)
    {
        surface = surfaceOf(*hover_, originHandle, agentRegion);
    }
    else
    {
        surface.uv = {-1.0f, -1.0f, 0.0f};
        surface.st = {-1.0f, -1.0f, 0.0f};
        surface.face = -1;
    }
    if(surface == grabbed_->surface)
    {
        return;
    }
    const auto sinceLast = static_cast<uint32_t>((now - grabbed_->sentAt) / 1'000'000u);
    session.dragObject(grabbed_->region, grabbed_->object, grabbed_->offset, grabbed_->position,
                       sinceLast, surface);
    grabbed_->surface = surface;
    grabbed_->sentAt = now;
}

void PointerController::release(session::Session& session)
{
    if(!grabbed_)
    {
        return;
    }
    if(grabbed_->carry && grabbed_->carry->turning)
    {
        session.stopSpin(grabbed_->region, grabbed_->object);
    }
    session.releaseObject(grabbed_->region, grabbed_->localId, grabbed_->surface);
    grabbed_.reset();
}

} // namespace viewer
