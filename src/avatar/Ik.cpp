#include "viewer/avatar/Ik.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace viewer::avatar
{

namespace
{

constexpr float kHeadLimit = glm::half_pi<float>() * 0.8f; // HEAD_ROTATION_CONSTRAINT
constexpr float kTorsoShare = 0.35f;                       // TORSO_LAG
constexpr float kNeckShare = 0.5f;                         // NECK_LAG
constexpr float kMinLookDistance = 0.3f;                   // MIN_HEAD_LOOKAT_DISTANCE
constexpr float kEyeLimit = glm::half_pi<float>() * 0.3f;  // EYE_ROT_LIMIT_ANGLE

// The shortest rotation taking direction `from` to `to`.
glm::quat arc(const glm::vec3& from, const glm::vec3& to)
{
    const float lf = glm::length(from);
    const float lt = glm::length(to);
    if(lf < 1e-6f || lt < 1e-6f)
    {
        return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    const glm::vec3 a = from / lf;
    const glm::vec3 b = to / lt;
    const float c = glm::dot(a, b);
    if(c < -0.99999f)
    {
        // Opposite: half a turn about any perpendicular.
        glm::vec3 axis = glm::cross(glm::vec3(1.0f, 0.0f, 0.0f), a);
        if(glm::dot(axis, axis) < 1e-6f)
        {
            axis = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), a);
        }
        return glm::angleAxis(glm::pi<float>(), glm::normalize(axis));
    }
    const glm::vec3 axis = glm::cross(a, b);
    return glm::normalize(glm::quat(1.0f + c, axis.x, axis.y, axis.z));
}

// `q` limited to `limit` radians from no rotation.
glm::quat constrain(const glm::quat& q, float limit)
{
    glm::quat r = q.w < 0.0f ? -q : q;
    const float angle = 2.0f * std::acos(std::clamp(r.w, -1.0f, 1.0f));
    if(angle <= limit || angle < 1e-6f)
    {
        return r;
    }
    return glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), r, limit / angle);
}

glm::quat nlerp(const glm::quat& a, const glm::quat& b, float t)
{
    const glm::quat bb = glm::dot(a, b) < 0.0f ? -b : b;
    return glm::normalize(a * (1.0f - t) + bb * t);
}

glm::quat localOf(const std::vector<JointPose>& pose, const Skeleton& skeleton, int joint)
{
    return pose[static_cast<size_t>(joint)].rotation.value_or(
        skeleton.joints[static_cast<size_t>(joint)].rotation);
}

glm::quat parentRotation(const std::vector<JointFrame>& frames, const Skeleton& skeleton, int joint)
{
    const int parent = skeleton.joints[static_cast<size_t>(joint)].parent;
    return parent < 0 ? glm::quat(1.0f, 0.0f, 0.0f, 0.0f)
                      : frames[static_cast<size_t>(parent)].rotation;
}

const JointLimit* limitOf(const BaseAvatar& base, int joint)
{
    const size_t i = static_cast<size_t>(joint);
    return joint >= 0 && i < base.jointLimits.size() && base.jointLimits[i]
               ? &*base.jointLimits[i]
               : nullptr;
}

// `q` kept within the joint's limits, if it has any (and `clamp`).
glm::quat limited(const BaseAvatar& base, int joint, const glm::quat& q, bool clamp = true)
{
    const JointLimit* l = clamp ? limitOf(base, joint) : nullptr;
    return l ? l->clamp(q) : q;
}

// The signed angle turning `from` to `to` about `axis`, both seen across it.
float angleAbout(const glm::vec3& axis, const glm::vec3& from, const glm::vec3& to)
{
    const glm::vec3 a = from - axis * glm::dot(from, axis);
    const glm::vec3 b = to - axis * glm::dot(to, axis);
    if(glm::dot(a, a) < 1e-12f || glm::dot(b, b) < 1e-12f)
    {
        return 0.0f;
    }
    return std::atan2(glm::dot(glm::cross(a, b), axis), glm::dot(a, b));
}

// Sets a chain's rotations so its joints lie on `targets` (FABRIK's
// result), each turned the least from where it was, then kept within its
// limits (the next joint aimed from where that left it). A hinge (an elbow,
// a knee) turns about its own axis only, its parent first twisted so that
// axis is across the bend. The last joint gets `endRotation` if given.
// Without `clamp`, hinges still bend about their axes, but nothing is held
// within its range.
void poseChain(const BaseAvatar& base, const Shape& shape, std::span<const int> chain,
               std::span<const glm::vec3> targets, const std::optional<glm::quat>& endRotation,
               std::vector<JointPose>& pose, bool clamp)
{
    const Skeleton& skeleton = base.skeleton;
    for(size_t i = 0; i + 1 < chain.size(); i++)
    {
        const int j = chain[i];
        const glm::vec3 wanted = targets[i + 1] - targets[i];
        const JointLimit* limit = limitOf(base, j);
        const int hinge = limit ? limit->hingeAxis() : -1;
        std::vector<JointFrame> frames = poseFrames(base, shape, pose);
        glm::quat local;
        if(hinge >= 0 && glm::dot(wanted, wanted) > 1e-12f)
        {
            // From no turn, about the hinge alone: as far round as the bone
            // must go, seen across the axis.
            pose[static_cast<size_t>(j)].rotation = skeleton.joints[static_cast<size_t>(j)].rotation;
            frames = poseFrames(base, shape, pose);
            const glm::vec3 straight = frames[static_cast<size_t>(chain[i + 1])].position -
                                       frames[static_cast<size_t>(j)].position;
            const glm::quat parent = parentRotation(frames, skeleton, j);
            const glm::vec3 axis = glm::normalize(limit->frame[hinge]);
            const float angle = angleAbout(parent * axis, straight, wanted);
            local = glm::angleAxis(angle, axis) * skeleton.joints[static_cast<size_t>(j)].rotation;
        }
        else
        {
            const JointFrame& joint = frames[static_cast<size_t>(j)];
            const glm::vec3 now = frames[static_cast<size_t>(chain[i + 1])].position - joint.position;
            glm::quat world = arc(now, wanted) * joint.rotation;
            // The next joint a hinge: twist this one about its bone so the
            // hinge's axis is across the bend, turned the way it bends.
            const JointLimit* next = limitOf(base, chain[i + 1]);
            const int nextHinge = next ? next->hingeAxis() : -1;
            if(nextHinge >= 0 && i + 2 < targets.size())
            {
                const glm::vec3 after = targets[i + 2] - targets[i + 1];
                const glm::vec3 bend = glm::cross(wanted, after);
                const float lengths = glm::length(wanted) * glm::length(after);
                if(glm::length(bend) > 1e-3f * lengths)
                {
                    const auto& range = nextHinge == 0 ? next->swingX : next->swingZ;
                    const float side = !range || range->max >= -range->min ? 1.0f : -1.0f;
                    const glm::vec3 along = glm::normalize(wanted);
                    // The next joint's frame is this one's at rest.
                    const glm::vec3 hingeNow = world * next->frame[nextHinge];
                    world = glm::angleAxis(angleAbout(along, hingeNow, glm::normalize(bend) * side),
                                           along) *
                            world;
                }
            }
            local = glm::inverse(parentRotation(frames, skeleton, j)) * world;
        }
        pose[static_cast<size_t>(j)].rotation = glm::normalize(limited(base, j, local, clamp));
    }
    if(endRotation)
    {
        const std::vector<JointFrame> frames = poseFrames(base, shape, pose);
        const glm::quat local =
            glm::inverse(parentRotation(frames, skeleton, chain.back())) * *endRotation;
        pose[static_cast<size_t>(chain.back())].rotation =
            glm::normalize(limited(base, chain.back(), local, clamp));
    }
}

// FABRIK on a chain of joints to an effector's position, blended with the
// animation by the goal's weight. With joint limits, a few rounds: each
// FABRIK starting from where the limits left the chain. Without `clamp`,
// the limits only give the hinges' axes.
void reach(const BaseAvatar& base, const Shape& shape, std::span<const int> chain,
           const IkGoals::Effector& goal, const std::optional<glm::vec3>& pole,
           std::vector<JointPose>& pose, bool clamp = true)
{
    if(goal.weight <= 0.0f || std::ranges::any_of(chain, [](int j) { return j < 0; }))
    {
        return;
    }
    std::vector<glm::quat> animated;
    for(const int j : chain)
    {
        animated.push_back(localOf(pose, base.skeleton, j));
    }
    const bool limits =
        clamp && std::ranges::any_of(chain, [&](int j) { return limitOf(base, j); });
    constexpr int kRounds = 4;
    constexpr float kClose = 1e-3f; // meters
    for(int round = 0; round < (limits ? kRounds : 1); round++)
    {
        const std::vector<JointFrame> frames = poseFrames(base, shape, pose);
        std::vector<glm::vec3> points;
        for(const int j : chain)
        {
            points.push_back(frames[static_cast<size_t>(j)].position);
        }
        fabrik(points, goal.position, pole);
        poseChain(base, shape, chain, points, goal.rotation, pose, clamp);
        if(limits)
        {
            const glm::vec3 end =
                poseFrames(base, shape, pose)[static_cast<size_t>(chain.back())].position;
            if(glm::length(end - goal.position) < kClose)
            {
                break;
            }
        }
    }
    if(limits)
    {
        // Still short: FABRIK keeps the joints near the root where they are,
        // so what a joint at its limit can't take, they never do. CCD hands
        // it to them: from the end back, each joint turns (within its
        // limits) to point the end at the goal.
        constexpr int kPasses = 8;
        for(int pass = 0; pass < kPasses; pass++)
        {
            std::vector<JointFrame> frames = poseFrames(base, shape, pose);
            if(glm::length(frames[static_cast<size_t>(chain.back())].position - goal.position) <
               kClose)
            {
                break;
            }
            for(size_t i = chain.size() - 1; i-- > 0;)
            {
                const int j = chain[i];
                const JointFrame& joint = frames[static_cast<size_t>(j)];
                const glm::vec3 toEnd =
                    frames[static_cast<size_t>(chain.back())].position - joint.position;
                const glm::quat world = arc(toEnd, goal.position - joint.position) * joint.rotation;
                pose[static_cast<size_t>(j)].rotation = glm::normalize(limited(
                    base, j, glm::inverse(parentRotation(frames, base.skeleton, j)) * world));
                frames = poseFrames(base, shape, pose);
            }
            if(goal.rotation)
            {
                const int end = chain.back();
                pose[static_cast<size_t>(end)].rotation = glm::normalize(limited(
                    base, end,
                    glm::inverse(parentRotation(frames, base.skeleton, end)) * *goal.rotation));
            }
        }
    }
    const float weight = std::clamp(goal.weight, 0.0f, 1.0f);
    if(weight < 1.0f)
    {
        for(size_t i = 0; i < chain.size(); i++)
        {
            JointPose& p = pose[static_cast<size_t>(chain[i])];
            p.rotation = glm::slerp(animated[i], *p.rotation, weight);
        }
    }
}

// A chain goal: the joints from `length` up to the bone, by FABRIK (or,
// one long, the bone turned, and the pelvis moved too).
void solveChain(const BaseAvatar& base, const Shape& shape, const IkJoints& joints,
                const IkGoals::Chain& c, std::vector<JointPose>& pose)
{
    const Skeleton& skeleton = base.skeleton;
    if(c.joint < 0 || static_cast<size_t>(c.joint) >= skeleton.joints.size() ||
       c.goal.weight <= 0.0f)
    {
        return;
    }
    std::vector<int> chain;
    for(int j = c.joint; j >= 0 && static_cast<int>(chain.size()) < std::max(c.length, 1);
        j = skeleton.joints[static_cast<size_t>(j)].parent)
    {
        chain.insert(chain.begin(), j);
    }
    const float weight = std::clamp(c.goal.weight, 0.0f, 1.0f);
    if(chain.size() == 1)
    {
        const std::vector<JointFrame> frames = poseFrames(base, shape, pose);
        JointPose& p = pose[static_cast<size_t>(c.joint)];
        if(c.goal.rotation)
        {
            const glm::quat local = glm::normalize(limited(
                base, c.joint,
                glm::inverse(parentRotation(frames, skeleton, c.joint)) * *c.goal.rotation,
                c.limits));
            p.rotation = glm::slerp(localOf(pose, skeleton, c.joint), local, weight);
        }
        const int parent = skeleton.joints[static_cast<size_t>(c.joint)].parent;
        const bool isRoot = c.joint == joints.pelvis && parent < 0;
        if(!c.move.value_or(isRoot))
        {
            return;
        }
        if(parent < 0)
        {
            const glm::vec3 now = frames[static_cast<size_t>(c.joint)].position;
            const glm::vec3 animated =
                p.position.value_or(skeleton.joints[static_cast<size_t>(c.joint)].position);
            p.position = animated + (c.goal.position - now) * weight;
            return;
        }
        // The offset from its parent that puts it there.
        const JointFrame& up = frames[static_cast<size_t>(parent)];
        const glm::vec3 scale = glm::max(up.scale, glm::vec3(1e-4f));
        const glm::vec3 offset =
            (glm::inverse(up.rotation) * (c.goal.position - up.position)) / scale;
        const glm::vec3 animated =
            p.position.value_or(shape.jointPositions[static_cast<size_t>(c.joint)]);
        p.position = glm::mix(animated, offset, weight);
        return;
    }
    const std::vector<JointFrame> frames = poseFrames(base, shape, pose);
    reach(base, shape, chain, c.goal, chainPole(joints, chain, frames), pose, c.limits);
}

// The desktop look-at (LLHeadRotMotion, LLEyeMotion): the rotations it
// sets, each joint getting what animations of priority 1 or more leave
// of it (`claims`).
void lookAt(const BaseAvatar& base, const Shape& shape, const IkJoints& j, const glm::vec3& target,
            float weight, std::span<const float> claims, std::vector<JointPose>& pose)
{
    const Skeleton& skeleton = base.skeleton;
    if(weight <= 0.0f || j.torso < 0 || j.chest < 0 || j.neck < 0 || j.head < 0)
    {
        return;
    }
    const glm::quat identity(1.0f, 0.0f, 0.0f, 0.0f);
    // As LLJointStateBlender: the animations' share first, the look-at's
    // filling the rest.
    auto set = [&](int joint, const glm::quat& look)
    {
        const size_t i = static_cast<size_t>(joint);
        const float claim = i < claims.size() ? claims[i] : 0.0f;
        const glm::quat animated = pose[i].rotation.value_or(identity);
        pose[i].rotation = glm::normalize(nlerp(look, animated, claim));
    };

    std::vector<JointFrame> frames = poseFrames(base, shape, pose);
    glm::vec3 look = target - frames[static_cast<size_t>(j.head)].position;
    const float distance = glm::length(look);
    if(distance < kMinLookDistance)
    {
        return;
    }
    look /= distance;
    // The head's rotation looking that way, upright: x forward, y left, z up.
    const glm::vec3 up(0.0f, 0.0f, 1.0f);
    glm::vec3 left = glm::cross(up, look);
    if(glm::dot(left, left) < 0.15f)
    {
        // Nearly straight up or down: towards the front a little.
        look = glm::normalize(glm::mix(look, glm::vec3(1.0f, 0.0f, 0.0f), 0.4f));
        left = glm::cross(up, look);
    }
    left = glm::normalize(left);
    const glm::vec3 headUp = glm::cross(look, left);
    const glm::quat target_ = constrain(glm::quat_cast(glm::mat3(look, left, headUp)), kHeadLimit);
    const glm::quat headWorld = nlerp(identity, target_, weight);

    // The torso a part of the way (its own rotation, in avatar space), then
    // the neck and head the rest, from the neck's parent as it's posed.
    set(j.torso, nlerp(identity, headWorld, kTorsoShare));
    frames = poseFrames(base, shape, pose);
    const glm::quat rest =
        glm::normalize(glm::inverse(parentRotation(frames, skeleton, j.neck)) * headWorld);
    set(j.neck, nlerp(identity, rest, kNeckShare));
    set(j.head, nlerp(identity, rest, 1.0f - kNeckShare));

    // The eyes the rest of the way, a little, from where the head faces.
    frames = poseFrames(base, shape, pose);
    const glm::quat head = frames[static_cast<size_t>(j.head)].rotation;
    for(const int eye : {j.eyeLeft, j.eyeRight, j.eyeAltLeft, j.eyeAltRight})
    {
        if(eye < 0)
        {
            continue;
        }
        const JointFrame& e = frames[static_cast<size_t>(eye)];
        const glm::vec3 forward = head * glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::quat turn = constrain(arc(forward, target - e.position), kEyeLimit);
        const glm::quat world = nlerp(identity, turn, weight) * head;
        set(eye, glm::normalize(glm::inverse(parentRotation(frames, skeleton, eye)) * world));
    }
}

// Eye tracking's gaze: the eyes turned from where the head faces, each
// towards its direction (or the point they meet at), as far as eyes go.
void gaze(const BaseAvatar& base, const Shape& shape, const IkJoints& j, const IkGoals::Gaze& g,
          std::vector<JointPose>& pose)
{
    const Skeleton& skeleton = base.skeleton;
    const float weight = std::clamp(g.weight, 0.0f, 1.0f);
    if(j.head < 0 || j.eyeLeft < 0 || j.eyeRight < 0 || weight <= 0.0f)
    {
        return;
    }
    // Further than eyes turn (about 50 degrees) looks wrong on an avatar's.
    constexpr float kTrackedEyeLimit = glm::radians(45.0f);
    const std::vector<JointFrame> frames = poseFrames(base, shape, pose);
    const glm::quat head = frames[static_cast<size_t>(j.head)].rotation;
    const glm::vec3 forward = head * glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 between = (frames[static_cast<size_t>(j.eyeLeft)].position +
                               frames[static_cast<size_t>(j.eyeRight)].position) *
                              0.5f;
    const glm::vec3 average = g.left + g.right;
    const std::optional<glm::vec3> point =
        g.distance && glm::length(average) > 1e-4f
            ? std::optional(between + head * glm::normalize(average) * std::max(*g.distance, 0.05f))
            : std::nullopt;
    for(const auto& [eye, direction] :
        {std::pair{j.eyeLeft, g.left}, std::pair{j.eyeRight, g.right},
         std::pair{j.eyeAltLeft, g.left}, std::pair{j.eyeAltRight, g.right}})
    {
        if(eye < 0)
        {
            continue;
        }
        const JointFrame& e = frames[static_cast<size_t>(eye)];
        const glm::vec3 toward = point ? *point - e.position : head * direction;
        if(glm::length(toward) < 1e-4f)
        {
            continue;
        }
        const glm::quat world = constrain(arc(forward, toward), kTrackedEyeLimit) * head;
        const glm::quat local =
            glm::normalize(glm::inverse(parentRotation(frames, skeleton, eye)) * world);
        JointPose& p = pose[static_cast<size_t>(eye)];
        p.rotation = glm::slerp(localOf(pose, skeleton, eye), local, weight);
    }
}

// Eye tracking's eyelids: Bento's lid bones turned shut.
void lids(const BaseAvatar& base, const IkJoints& j, const IkGoals::Lids& l,
          std::vector<JointPose>& pose)
{
    const Skeleton& skeleton = base.skeleton;
    const float weight = std::clamp(l.weight, 0.0f, 1.0f);
    const float closed = l.closed; // past 1 (or below 0): further, as asked
    if(weight <= 0.0f)
    {
        return;
    }
    // About +Y (left): positive turns forward down (the upper lid shutting),
    // negative up (the lower).
    const glm::vec3 left(0.0f, 1.0f, 0.0f);
    for(const auto& [lid, angle] :
        {std::pair{j.lidUpperLeft, l.upper}, std::pair{j.lidUpperRight, l.upper},
         std::pair{j.lidLowerLeft, -l.lower}, std::pair{j.lidLowerRight, -l.lower}})
    {
        if(lid < 0)
        {
            continue;
        }
        const glm::quat local = skeleton.joints[static_cast<size_t>(lid)].rotation *
                                glm::angleAxis(angle * closed, left);
        JointPose& p = pose[static_cast<size_t>(lid)];
        p.rotation = glm::normalize(glm::slerp(localOf(pose, skeleton, lid), local, weight));
    }
}

} // namespace

float fabrik(std::span<glm::vec3> points, const glm::vec3& target,
             const std::optional<glm::vec3>& pole, int iterations, float tolerance)
{
    const size_t n = points.size();
    if(n < 2)
    {
        return n == 1 ? glm::length(points[0] - target) : 0.0f;
    }
    std::vector<float> lengths(n - 1);
    float total = 0.0f;
    for(size_t i = 0; i + 1 < n; i++)
    {
        lengths[i] = glm::length(points[i + 1] - points[i]);
        total += lengths[i];
    }
    const glm::vec3 root = points[0];
    if(glm::length(target - root) >= total)
    {
        // Out of reach: straight at it.
        const glm::vec3 dir = glm::normalize(target - root);
        for(size_t i = 1; i < n; i++)
        {
            points[i] = points[i - 1] + dir * lengths[i - 1];
        }
        return glm::length(points[n - 1] - target);
    }
    // Bend towards the pole first, so the solution settles on that side.
    if(pole && n >= 3)
    {
        const glm::vec3 axis = glm::normalize(target - root);
        for(size_t i = 1; i + 1 < n; i++)
        {
            glm::vec3 side = *pole - root;
            side -= axis * glm::dot(side, axis);
            if(glm::dot(side, side) > 1e-8f)
            {
                points[i] += glm::normalize(side) * lengths[i - 1] * 0.5f;
            }
        }
    }
    for(int k = 0; k < iterations; k++)
    {
        // Backward: the end on the target, each joint towards the next.
        points[n - 1] = target;
        for(size_t i = n - 1; i-- > 0;)
        {
            const glm::vec3 d = points[i] - points[i + 1];
            const float l = glm::length(d);
            points[i] = points[i + 1] + (l > 1e-8f ? d / l : glm::vec3(0.0f)) * lengths[i];
        }
        // Forward: the root back in place, each joint towards the previous.
        points[0] = root;
        for(size_t i = 0; i + 1 < n; i++)
        {
            const glm::vec3 d = points[i + 1] - points[i];
            const float l = glm::length(d);
            points[i + 1] = points[i] + (l > 1e-8f ? d / l : glm::vec3(0.0f)) * lengths[i];
        }
        // Keep the middle joints on the pole's side of the root-to-end line.
        if(pole)
        {
            for(size_t i = 1; i + 1 < n; i++)
            {
                const glm::vec3 a = points[i - 1];
                const glm::vec3 b = points[i + 1];
                const glm::vec3 axis = b - a;
                const float al = glm::length(axis);
                if(al < 1e-6f)
                {
                    continue;
                }
                const glm::vec3 u = axis / al;
                const glm::vec3 center = a + u * glm::dot(points[i] - a, u);
                glm::vec3 now = points[i] - center;
                glm::vec3 want = *pole - center;
                want -= u * glm::dot(want, u);
                const float radius = glm::length(now);
                if(radius > 1e-6f && glm::dot(want, want) > 1e-8f)
                {
                    points[i] = center + glm::normalize(want) * radius;
                }
            }
        }
        if(glm::length(points[n - 1] - target) <= tolerance)
        {
            break;
        }
    }
    return glm::length(points[n - 1] - target);
}

IkJoints IkJoints::find(const Skeleton& skeleton)
{
    IkJoints j;
    j.pelvis = skeleton.find("mPelvis");
    j.torso = skeleton.find("mTorso");
    j.chest = skeleton.find("mChest");
    j.neck = skeleton.find("mNeck");
    j.head = skeleton.find("mHead");
    j.eyeLeft = skeleton.find("mEyeLeft");
    j.eyeRight = skeleton.find("mEyeRight");
    j.eyeAltLeft = skeleton.find("mFaceEyeAltLeft");
    j.eyeAltRight = skeleton.find("mFaceEyeAltRight");
    j.lidUpperLeft = skeleton.find("mFaceEyeLidUpperLeft");
    j.lidLowerLeft = skeleton.find("mFaceEyeLidLowerLeft");
    j.lidUpperRight = skeleton.find("mFaceEyeLidUpperRight");
    j.lidLowerRight = skeleton.find("mFaceEyeLidLowerRight");
    j.leftArm = {skeleton.find("mShoulderLeft"), skeleton.find("mElbowLeft"),
                 skeleton.find("mWristLeft")};
    j.rightArm = {skeleton.find("mShoulderRight"), skeleton.find("mElbowRight"),
                  skeleton.find("mWristRight")};
    j.leftLeg = {skeleton.find("mHipLeft"), skeleton.find("mKneeLeft"),
                 skeleton.find("mAnkleLeft")};
    j.rightLeg = {skeleton.find("mHipRight"), skeleton.find("mKneeRight"),
                  skeleton.find("mAnkleRight")};
    return j;
}

void applyIk(const BaseAvatar& base, const Shape& shape, const IkJoints& joints,
             const IkGoals& goals, std::vector<JointPose>& pose, std::span<const float> claims)
{
    if(pose.size() != base.skeleton.joints.size())
    {
        pose.resize(base.skeleton.joints.size());
    }
    if(goals.head)
    {
        // VR: the spine reaching for the headset.
        const std::array<int, 4> spine{joints.torso, joints.chest, joints.neck, joints.head};
        reach(base, shape, spine, *goals.head, std::nullopt, pose);
    }
    else if(goals.lookAt)
    {
        lookAt(base, shape, joints, *goals.lookAt, goals.lookAtWeight, claims, pose);
    }
    if(goals.leftHand && joints.leftArm[0] >= 0)
    {
        const auto frames = poseFrames(base, shape, pose);
        reach(base, shape, joints.leftArm, *goals.leftHand,
              chainPole(joints, joints.leftArm, frames), pose);
    }
    if(goals.rightHand && joints.rightArm[0] >= 0)
    {
        const auto frames = poseFrames(base, shape, pose);
        reach(base, shape, joints.rightArm, *goals.rightHand,
              chainPole(joints, joints.rightArm, frames), pose);
    }
    for(const IkGoals::Turn& t : goals.turns)
    {
        if(t.joint >= 0 && static_cast<size_t>(t.joint) < pose.size())
        {
            pose[static_cast<size_t>(t.joint)].rotation =
                nlerp(localOf(pose, base.skeleton, t.joint), t.rotation, t.weight);
        }
    }
    for(const IkGoals::Chain& c : goals.chains)
    {
        solveChain(base, shape, joints, c, pose);
    }
    if(goals.gaze)
    {
        gaze(base, shape, joints, *goals.gaze, pose);
    }
    if(goals.lids)
    {
        lids(base, joints, *goals.lids, pose);
    }
}

std::optional<glm::vec3> chainPole(const IkJoints& joints, std::span<const int> chain,
                                   std::span<const JointFrame> frames)
{
    if(chain.size() < 3)
    {
        return std::nullopt;
    }
    const int end = chain.back();
    const glm::vec3 root = frames[static_cast<size_t>(chain.front())].position;
    // (Avatar space: +X forward, +Y left, +Z up.)
    if(end == joints.leftArm[2])
    {
        return root + glm::vec3(-0.3f, 0.4f, -1.0f);
    }
    if(end == joints.rightArm[2])
    {
        return root + glm::vec3(-0.3f, -0.4f, -1.0f);
    }
    if(end == joints.leftLeg[2] || end == joints.rightLeg[2])
    {
        return root + glm::vec3(1.0f, 0.0f, -0.5f);
    }
    return std::nullopt;
}

} // namespace viewer::avatar
