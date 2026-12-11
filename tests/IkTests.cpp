#include "viewer/avatar/BaseAvatar.hpp"
#include "viewer/avatar/Hands.hpp"
#include "viewer/avatar/Ik.hpp"
#include "viewer/avatar/Shape.hpp"

#include <doctest/doctest.h>

#include <vector>

using namespace viewer::avatar;

TEST_CASE("IK: FABRIK reaches what it can, keeping the bones' lengths")
{
    std::vector<glm::vec3> chain{{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
    CHECK(fabrik(chain, glm::vec3(1.0f, 1.0f, 0.0f)) < 1e-3f);
    CHECK(chain[0] == glm::vec3(0.0f)); // the root stays
    CHECK(glm::length(chain[1] - chain[0]) == doctest::Approx(1.0f).epsilon(1e-3));
    CHECK(glm::length(chain[2] - chain[1]) == doctest::Approx(1.0f).epsilon(1e-3));

    // Out of reach: straight at it.
    std::vector<glm::vec3> far{{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
    fabrik(far, glm::vec3(0.0f, 10.0f, 0.0f));
    CHECK(far[2].y == doctest::Approx(2.0f));
    CHECK(far[1].y == doctest::Approx(1.0f));

    // A pole decides which way the middle bends.
    for(const float side : {1.0f, -1.0f})
    {
        std::vector<glm::vec3> arm{{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
        CHECK(fabrik(arm, glm::vec3(1.5f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, side)) < 1e-3f);
        CHECK(arm[1].z * side > 0.1f);
    }
}

namespace
{

struct Rig
{
    std::unique_ptr<BaseAvatar> base;
    Shape shape;
    IkJoints joints;
};

Rig rig()
{
    auto loaded = BaseAvatar::load(VIEWER_CHARACTER_DIR);
    REQUIRE(loaded);
    Rig r{std::make_unique<BaseAvatar>(std::move(*loaded)), {}, {}};
    r.shape = shapeSkeleton(*r.base, ParamWeights(*r.base));
    r.joints = IkJoints::find(r.base->skeleton);
    return r;
}

glm::vec3 at(const Rig& r, const std::vector<JointPose>& pose, int joint)
{
    return poseFrames(*r.base, r.shape, pose)[static_cast<size_t>(joint)].position;
}

} // namespace

TEST_CASE("IK: a hand reaches for a point, the elbow bending down; weight eases it")
{
    const Rig r = rig();
    REQUIRE(r.joints.rightArm[2] >= 0);
    std::vector<JointPose> rest(r.base->skeleton.joints.size());
    const glm::vec3 shoulder = at(r, rest, r.joints.rightArm[0]);
    const glm::vec3 wrist = at(r, rest, r.joints.rightArm[2]);
    // In front of the right shoulder, within reach.
    const glm::vec3 target = shoulder + glm::vec3(0.3f, -0.1f, 0.0f);

    std::vector<JointPose> pose = rest;
    IkGoals goals;
    goals.rightHand = IkGoals::Effector{target, std::nullopt, 1.0f};
    applyIk(*r.base, r.shape, r.joints, goals, pose);
    CHECK(glm::length(at(r, pose, r.joints.rightArm[2]) - target) < 0.01f);
    CHECK(at(r, pose, r.joints.rightArm[1]).z < shoulder.z); // the elbow below the shoulder
    CHECK(glm::length(at(r, pose, r.joints.rightArm[0]) - shoulder) < 1e-4f);
    // The left arm is as it was.
    CHECK(glm::length(at(r, pose, r.joints.leftArm[2]) - at(r, rest, r.joints.leftArm[2])) < 1e-5f);

    // Half weight: somewhere between.
    std::vector<JointPose> half = rest;
    goals.rightHand->weight = 0.5f;
    applyIk(*r.base, r.shape, r.joints, goals, half);
    const glm::vec3 between = at(r, half, r.joints.rightArm[2]);
    CHECK(glm::length(between - target) > 0.01f);
    CHECK(glm::length(between - wrist) > 0.01f);

    // A rotation for the hand (VR): the wrist takes it, as far as it bends
    // (here, the hand flexed 30 degrees from the forearm; past 70, no
    // further).
    const size_t wristJoint = static_cast<size_t>(r.joints.rightArm[2]);
    goals.rightHand = IkGoals::Effector{target, std::nullopt, 1.0f};
    std::vector<JointPose> straight = rest;
    applyIk(*r.base, r.shape, r.joints, goals, straight);
    const glm::quat forearm = poseFrames(*r.base, r.shape, straight)[wristJoint].rotation;
    const glm::vec3 flex(1.0f, 0.0f, 0.0f); // the right hand's down, at rest
    for(const float degrees : {30.0f, 120.0f})
    {
        std::vector<JointPose> turned = rest;
        const glm::quat palm = forearm * glm::angleAxis(glm::radians(degrees), flex);
        goals.rightHand = IkGoals::Effector{target, palm, 1.0f};
        applyIk(*r.base, r.shape, r.joints, goals, turned);
        const glm::quat wristWorld = poseFrames(*r.base, r.shape, turned)[wristJoint].rotation;
        const glm::quat local = *turned[wristJoint].rotation;
        if(degrees < 70.0f)
        {
            CHECK(std::abs(glm::dot(wristWorld, palm)) > 0.9999f);
        }
        else
        {
            CHECK(std::abs(glm::dot(wristWorld, palm)) < 0.99f);
            CHECK(glm::degrees(glm::angle(local)) == doctest::Approx(70.0f).epsilon(0.02));
        }
    }
}

TEST_CASE("IK: the head looks at a point, up to a limit; the eyes follow")
{
    const Rig r = rig();
    std::vector<JointPose> rest(r.base->skeleton.joints.size());
    const glm::vec3 head = at(r, rest, r.joints.head);
    auto facing = [&](const std::vector<JointPose>& pose, int joint)
    {
        return poseFrames(*r.base, r.shape, pose)[static_cast<size_t>(joint)].rotation *
               glm::vec3(1.0f, 0.0f, 0.0f);
    };

    // To the left and a little down: the head turns that way, the torso
    // some of it.
    std::vector<JointPose> pose = rest;
    IkGoals goals;
    goals.lookAt = head + glm::vec3(2.0f, 2.0f, -0.5f);
    applyIk(*r.base, r.shape, r.joints, goals, pose);
    const glm::vec3 look = facing(pose, r.joints.head);
    CHECK(glm::dot(look, glm::normalize(glm::vec3(2.0f, 2.0f, -0.5f))) > 0.99f);
    const glm::vec3 torso = facing(pose, r.joints.torso);
    CHECK(torso.y > 0.05f);
    CHECK(torso.y < look.y);
    CHECK(facing(pose, r.joints.eyeLeft).y > 0.5f);

    // Straight behind: no more than 72 degrees round.
    std::vector<JointPose> behind = rest;
    goals.lookAt = head + glm::vec3(-3.0f, 0.5f, 0.0f);
    applyIk(*r.base, r.shape, r.joints, goals, behind);
    const glm::vec3 turned = facing(behind, r.joints.head);
    CHECK(std::acos(std::clamp(turned.x, -1.0f, 1.0f)) <= glm::radians(72.0f) + 0.01f);

    // Too near (inside the head): nothing.
    std::vector<JointPose> near = rest;
    goals.lookAt = head + glm::vec3(0.1f, 0.0f, 0.0f);
    applyIk(*r.base, r.shape, r.joints, goals, near);
    CHECK(glm::length(facing(near, r.joints.head) - facing(rest, r.joints.head)) < 1e-5f);
}

TEST_CASE("IK: the look-at only gets what animations of priority 1 or more leave")
{
    const Rig r = rig();
    std::vector<JointPose> animated(r.base->skeleton.joints.size());
    // A stand holding the torso bent forward (a quadruped's), at a priority
    // above the look-at's: the torso stays as animated, the neck and head
    // turn to look.
    const glm::quat bent = glm::angleAxis(glm::radians(60.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    animated[static_cast<size_t>(r.joints.torso)].rotation = bent;
    std::vector<float> claims(animated.size(), 0.0f);
    claims[static_cast<size_t>(r.joints.torso)] = 1.0f;
    const glm::vec3 head = at(r, animated, r.joints.head);

    std::vector<JointPose> pose = animated;
    IkGoals goals;
    goals.lookAt = head + glm::vec3(1.0f, 2.0f, 0.0f);
    applyIk(*r.base, r.shape, r.joints, goals, pose, claims);
    const glm::quat torso = *pose[static_cast<size_t>(r.joints.torso)].rotation;
    CHECK(std::abs(glm::dot(torso, bent)) > 0.9999f);
    const glm::vec3 look =
        poseFrames(*r.base, r.shape, pose)[static_cast<size_t>(r.joints.head)].rotation *
        glm::vec3(1.0f, 0.0f, 0.0f);
    CHECK(look.y > 0.5f);

    // Half held (easing out): halfway between.
    claims[static_cast<size_t>(r.joints.torso)] = 0.5f;
    std::vector<JointPose> half = animated;
    applyIk(*r.base, r.shape, r.joints, goals, half, claims);
    const float halfDot =
        std::abs(glm::dot(*half[static_cast<size_t>(r.joints.torso)].rotation, bent));
    CHECK(halfDot < 0.9999f);
    CHECK(halfDot > 0.5f);

    // Held by nothing (or priority 0 alone): the look-at's own rotation
    // replaces the animated one.
    claims.assign(claims.size(), 0.0f);
    std::vector<JointPose> free = animated;
    applyIk(*r.base, r.shape, r.joints, goals, free, claims);
    CHECK(std::abs(glm::dot(*free[static_cast<size_t>(r.joints.torso)].rotation, bent)) < 0.9f);
}

TEST_CASE("IK: in VR the spine reaches for the headset, the head taking its rotation")
{
    const Rig r = rig();
    std::vector<JointPose> rest(r.base->skeleton.joints.size());
    const glm::vec3 head = at(r, rest, r.joints.head);
    IkGoals goals;
    const glm::quat turn = glm::angleAxis(0.4f, glm::vec3(0.0f, 0.0f, 1.0f));
    // Turned where it is: the head takes the turn.
    std::vector<JointPose> turned = rest;
    goals.head = IkGoals::Effector{head, turn, 1.0f};
    applyIk(*r.base, r.shape, r.joints, goals, turned);
    const glm::quat headWorld =
        poseFrames(*r.base, r.shape, turned)[static_cast<size_t>(r.joints.head)].rotation;
    CHECK(std::abs(glm::dot(headWorld, turn)) > 0.9999f);

    // Leaning forward, left and down: the head gets there, and the spine
    // stays within its joints' limits.
    std::vector<JointPose> pose = rest;
    goals.head = IkGoals::Effector{head + glm::vec3(0.06f, 0.03f, -0.02f), turn, 1.0f};
    applyIk(*r.base, r.shape, r.joints, goals, pose);
    CHECK(glm::length(at(r, pose, r.joints.head) - goals.head->position) < 0.01f);
    for(const int joint : {r.joints.torso, r.joints.chest, r.joints.neck, r.joints.head})
    {
        const auto& limit = r.base->jointLimits[static_cast<size_t>(joint)];
        if(!limit)
        {
            continue;
        }
        const glm::quat q = *pose[static_cast<size_t>(joint)].rotation;
        CHECK(std::abs(glm::dot(limit->clamp(q), q)) > 0.9999f);
    }
}

TEST_CASE("IK: bone numbers as the official viewer's, and chain goals by them")
{
    const Rig r = rig();
    const Skeleton& s = r.base->skeleton;
    // Bones in avatar_skeleton.xml's order from the pelvis, volumes left out.
    CHECK(s.boneNumber(s.find("mPelvis")) == 0);
    CHECK(s.boneNumber(s.find("PELVIS")) == -1); // a collision volume
    for(const char* name : {"mHead", "mWristLeft", "mAnkleRight", "mFaceRoot"})
    {
        const int joint = s.find(name);
        REQUIRE(joint >= 0);
        CHECK(s.jointOfBone(s.boneNumber(joint)) == joint);
    }

    // A wrist's chain of 3 (shoulder, elbow, wrist) reaching, the elbow
    // bending down (the pole), the wrist taking the rotation.
    std::vector<JointPose> rest(s.joints.size());
    const int wrist = r.joints.leftArm[2];
    const glm::vec3 shoulder = at(r, rest, r.joints.leftArm[0]);
    IkGoals goals;
    goals.avatarSpace = true;
    const glm::vec3 reachFor = shoulder + glm::vec3(0.3f, 0.25f, -0.1f);
    goals.chains.push_back({wrist, 3, {reachFor, std::nullopt, 1.0f}});
    std::vector<JointPose> plain = rest;
    applyIk(*r.base, r.shape, r.joints, goals, plain);
    // The hand flexed down 30 degrees from the forearm (within the wrist's
    // limits).
    const glm::quat turn = poseFrames(*r.base, r.shape, plain)[static_cast<size_t>(wrist)].rotation *
                           glm::angleAxis(glm::radians(-30.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    goals.chains[0].goal.rotation = turn;
    std::vector<JointPose> pose = rest;
    applyIk(*r.base, r.shape, r.joints, goals, pose);
    CHECK(glm::length(at(r, pose, wrist) - goals.chains[0].goal.position) < 0.01f);
    CHECK(at(r, pose, r.joints.leftArm[1]).z < shoulder.z);
    const glm::quat wristWorld =
        poseFrames(*r.base, r.shape, pose)[static_cast<size_t>(wrist)].rotation;
    CHECK(std::abs(glm::dot(wristWorld, turn)) > 0.9999f);
    // The collar above the chain stays as it was.
    const int collar = s.joints[static_cast<size_t>(r.joints.leftArm[0])].parent;
    CHECK(!pose[static_cast<size_t>(collar)].rotation);
}

TEST_CASE("IK: a chain without limits turns the wrist past them")
{
    const Rig r = rig();
    const Skeleton& s = r.base->skeleton;
    std::vector<JointPose> rest(s.joints.size());
    const int wrist = r.joints.leftArm[2];
    const glm::vec3 shoulder = at(r, rest, r.joints.leftArm[0]);
    IkGoals goals;
    goals.avatarSpace = true;
    goals.chains.push_back({wrist, 3, {shoulder + glm::vec3(0.3f, 0.25f, -0.1f), std::nullopt, 1.0f}});
    std::vector<JointPose> plain = rest;
    applyIk(*r.base, r.shape, r.joints, goals, plain);
    // Flexed down 100 degrees: past the wrist's limits (-70 to 60).
    const glm::quat turn = poseFrames(*r.base, r.shape, plain)[static_cast<size_t>(wrist)].rotation *
                           glm::angleAxis(glm::radians(-100.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    goals.chains[0].goal.rotation = turn;

    std::vector<JointPose> held = rest;
    applyIk(*r.base, r.shape, r.joints, goals, held);
    CHECK(std::abs(glm::dot(poseFrames(*r.base, r.shape, held)[static_cast<size_t>(wrist)].rotation,
                            turn)) < 0.999f);

    goals.chains[0].limits = false;
    std::vector<JointPose> free = rest;
    applyIk(*r.base, r.shape, r.joints, goals, free);
    CHECK(glm::length(at(r, free, wrist) - goals.chains[0].goal.position) < 0.01f);
    CHECK(std::abs(glm::dot(poseFrames(*r.base, r.shape, free)[static_cast<size_t>(wrist)].rotation,
                            turn)) > 0.9999f);
}

TEST_CASE("IK: a lone joint moved to its goal, or only turned")
{
    const Rig r = rig();
    const Skeleton& s = r.base->skeleton;
    const int head = s.find("mHead");
    std::vector<JointPose> rest(s.joints.size());
    const glm::vec3 was = at(r, rest, head);

    IkGoals goals;
    goals.avatarSpace = true;
    IkGoals::Chain c{head, 1, {was + glm::vec3(0.05f, 0.0f, 0.02f), std::nullopt, 1.0f}};
    goals.chains.push_back(c);
    // Not moved unless asked (only the pelvis is).
    std::vector<JointPose> turned = rest;
    applyIk(*r.base, r.shape, r.joints, goals, turned);
    CHECK(glm::length(at(r, turned, head) - was) < 1e-5f);

    goals.chains[0].move = true;
    std::vector<JointPose> moved = rest;
    applyIk(*r.base, r.shape, r.joints, goals, moved);
    CHECK(glm::length(at(r, moved, head) - goals.chains[0].goal.position) < 1e-4f);
    // Its parent stays.
    const int neck = s.joints[static_cast<size_t>(head)].parent;
    CHECK(glm::length(at(r, moved, neck) - at(r, rest, neck)) < 1e-5f);
}

TEST_CASE("IK: eye tracking's gaze turns the eyes, as far as eyes go")
{
    const Rig r = rig();
    const Skeleton& s = r.base->skeleton;
    std::vector<JointPose> rest(s.joints.size());
    auto forward = [&](const std::vector<JointPose>& pose, int eye)
    {
        return poseFrames(*r.base, r.shape, pose)[static_cast<size_t>(eye)].rotation *
               glm::vec3(1, 0, 0);
    };

    IkGoals goals;
    goals.avatarSpace = true;
    // 20 degrees to the right (-Y) and a little down.
    const glm::vec3 look = glm::normalize(glm::vec3(1.0f, -0.36f, -0.1f));
    goals.gaze = IkGoals::Gaze{look, look, std::nullopt, 1.0f};
    std::vector<JointPose> pose = rest;
    applyIk(*r.base, r.shape, r.joints, goals, pose);
    for(const int eye : {r.joints.eyeLeft, r.joints.eyeRight})
    {
        CHECK(glm::dot(forward(pose, eye), look) > 0.9999f);
    }
    // The head's as it was.
    CHECK(!pose[static_cast<size_t>(r.joints.head)].rotation);

    // Both at a point 30 cm ahead: they turn in.
    goals.gaze = IkGoals::Gaze{{1, 0, 0}, {1, 0, 0}, 0.3f, 1.0f};
    pose = rest;
    applyIk(*r.base, r.shape, r.joints, goals, pose);
    CHECK(forward(pose, r.joints.eyeLeft).y < -0.01f); // the left eye looks right
    CHECK(forward(pose, r.joints.eyeRight).y > 0.01f);

    // Mesh heads' eyes (Bento's alt eyes) turn with them.
    goals.gaze = IkGoals::Gaze{look, look, std::nullopt, 1.0f};
    pose = rest;
    applyIk(*r.base, r.shape, r.joints, goals, pose);
    REQUIRE(r.joints.eyeAltLeft >= 0);
    CHECK(glm::dot(forward(pose, r.joints.eyeAltLeft), look) > 0.9999f);
    CHECK(glm::dot(forward(pose, r.joints.eyeAltRight), look) > 0.9999f);

    // Straight back: as far as eyes go (45 degrees).
    goals.gaze = IkGoals::Gaze{{-1, 0.01f, 0}, {-1, 0.01f, 0}, std::nullopt, 1.0f};
    pose = rest;
    applyIk(*r.base, r.shape, r.joints, goals, pose);
    CHECK(forward(pose, r.joints.eyeLeft).x ==
          doctest::Approx(std::cos(glm::radians(45.0f))).epsilon(0.01));
}

TEST_CASE("IK: eye tracking's eyelids turn Bento's lid bones shut")
{
    const Rig r = rig();
    const Skeleton& s = r.base->skeleton;
    std::vector<JointPose> rest(s.joints.size());
    auto forward = [&](const std::vector<JointPose>& pose, int joint)
    {
        return poseFrames(*r.base, r.shape, pose)[static_cast<size_t>(joint)].rotation *
               glm::vec3(1, 0, 0);
    };
    REQUIRE(r.joints.lidUpperLeft >= 0);
    REQUIRE(r.joints.lidLowerRight >= 0);

    IkGoals goals;
    goals.avatarSpace = true;
    goals.lids = IkGoals::Lids{1.0f, glm::radians(30.0f), glm::radians(10.0f), 1.0f};
    std::vector<JointPose> shut = rest;
    applyIk(*r.base, r.shape, r.joints, goals, shut);
    // The upper lids down 30 degrees, the lower up 10.
    for(const int upper : {r.joints.lidUpperLeft, r.joints.lidUpperRight})
    {
        CHECK(forward(shut, upper).z ==
              doctest::Approx(-std::sin(glm::radians(30.0f))).epsilon(0.001));
    }
    for(const int lower : {r.joints.lidLowerLeft, r.joints.lidLowerRight})
    {
        CHECK(forward(shut, lower).z ==
              doctest::Approx(std::sin(glm::radians(10.0f))).epsilon(0.001));
    }
    // Half shut, half way; open, as they rest.
    goals.lids->closed = 0.5f;
    std::vector<JointPose> half = rest;
    applyIk(*r.base, r.shape, r.joints, goals, half);
    CHECK(forward(half, r.joints.lidUpperLeft).z ==
          doctest::Approx(-std::sin(glm::radians(15.0f))).epsilon(0.001));
    // Past 1, further.
    goals.lids->closed = 1.5f;
    std::vector<JointPose> further = rest;
    applyIk(*r.base, r.shape, r.joints, goals, further);
    CHECK(forward(further, r.joints.lidUpperLeft).z ==
          doctest::Approx(-std::sin(glm::radians(45.0f))).epsilon(0.001));
    goals.lids->closed = 0.0f;
    std::vector<JointPose> open = rest;
    applyIk(*r.base, r.shape, r.joints, goals, open);
    CHECK(glm::length(forward(open, r.joints.lidUpperLeft) - forward(rest, r.joints.lidUpperLeft)) <
          1e-5f);
}

namespace
{

JointLimit::Range degrees(float min, float max)
{
    return {glm::radians(min), glm::radians(max)};
}

// The left arm limited in code (not avatar_ik_limits.xml, which is tuned by
// hand): the elbow a hinge bending forward, the shoulder a lopsided cone.
Rig limitedArm()
{
    Rig r = rig();
    r.base->jointLimits.assign(r.base->skeleton.joints.size(), std::nullopt);
    JointLimit elbow; // the arm along +Y: about -Z bends forward
    elbow.swingX = degrees(0.0f, 0.0f);
    elbow.twist = degrees(-2.0f, 2.0f);
    elbow.swingZ = degrees(-150.0f, 0.0f);
    JointLimit shoulder;
    shoulder.swingX = degrees(-95.0f, 90.0f);
    shoulder.twist = degrees(-90.0f, 90.0f);
    shoulder.swingZ = degrees(-120.0f, 40.0f);
    r.base->jointLimits[static_cast<size_t>(r.joints.leftArm[1])] = elbow;
    r.base->jointLimits[static_cast<size_t>(r.joints.leftArm[0])] = shoulder;
    return r;
}

// The angle between the upper arm and the forearm (0: straight).
float elbowBend(const Rig& r, const std::vector<JointPose>& pose)
{
    const glm::vec3 s = at(r, pose, r.joints.leftArm[0]);
    const glm::vec3 e = at(r, pose, r.joints.leftArm[1]);
    const glm::vec3 w = at(r, pose, r.joints.leftArm[2]);
    return glm::degrees(std::acos(
        std::clamp(glm::dot(glm::normalize(e - s), glm::normalize(w - e)), -1.0f, 1.0f)));
}

bool withinLimit(const Rig& r, const std::vector<JointPose>& pose, int joint)
{
    const auto& limit = r.base->jointLimits[static_cast<size_t>(joint)];
    const glm::quat q = pose[static_cast<size_t>(joint)].rotation.value_or(glm::quat(1, 0, 0, 0));
    return !limit || std::abs(glm::dot(limit->clamp(q), q)) > 0.9999f;
}

} // namespace

TEST_CASE("IK: with joint limits, an elbow bends about its hinge, no further than it can")
{
    const Rig r = limitedArm();
    std::vector<JointPose> rest(r.base->skeleton.joints.size());
    const glm::vec3 shoulder = at(r, rest, r.joints.leftArm[0]);
    const size_t elbow = static_cast<size_t>(r.joints.leftArm[1]);

    // Reaching forward and in: the hand gets there, the elbow turning about
    // its own axis (Z) only, its shoulder twisted to make that the bend.
    IkGoals goals;
    goals.leftHand = IkGoals::Effector{shoulder + glm::vec3(0.3f, 0.05f, -0.1f), std::nullopt, 1.0f};
    std::vector<JointPose> pose = rest;
    applyIk(*r.base, r.shape, r.joints, goals, pose);
    CHECK(glm::length(at(r, pose, r.joints.leftArm[2]) - goals.leftHand->position) < 0.01f);
    const glm::quat hinge = *pose[elbow].rotation;
    CHECK(std::abs(hinge.x) < 1e-3f);
    CHECK(std::abs(hinge.y) < 0.02f); // up to the 2 degrees of twist
    CHECK(elbowBend(r, pose) > 10.0f);

    // At the shoulder itself: the elbow folds as far as it goes (150
    // degrees), not flat.
    goals.leftHand->position = shoulder + glm::vec3(0.02f, 0.01f, 0.0f);
    std::vector<JointPose> folded = rest;
    applyIk(*r.base, r.shape, r.joints, goals, folded);
    CHECK(elbowBend(r, folded) <= 150.5f);
    CHECK(elbowBend(r, folded) > 120.0f);
    CHECK(withinLimit(r, folded, r.joints.leftArm[1]));

    // Without limits, the same reach folds it flatter.
    Rig plain = rig();
    std::vector<JointPose> unlimited = rest;
    plain.base->jointLimits.assign(plain.base->skeleton.joints.size(), std::nullopt);
    applyIk(*plain.base, plain.shape, plain.joints, goals, unlimited);
    CHECK(elbowBend(plain, unlimited) > 155.0f);
}

TEST_CASE("IK: with joint limits, a reach behind the back stops where the shoulder does")
{
    const Rig r = limitedArm();
    std::vector<JointPose> rest(r.base->skeleton.joints.size());
    const glm::vec3 shoulder = at(r, rest, r.joints.leftArm[0]);
    IkGoals goals;
    goals.leftHand = IkGoals::Effector{shoulder + glm::vec3(-0.35f, -0.2f, -0.1f), std::nullopt, 1.0f};
    std::vector<JointPose> pose = rest;
    applyIk(*r.base, r.shape, r.joints, goals, pose);
    CHECK(withinLimit(r, pose, r.joints.leftArm[0]));
    CHECK(withinLimit(r, pose, r.joints.leftArm[1]));
    // Short of it, but as near as the arm goes.
    const float miss = glm::length(at(r, pose, r.joints.leftArm[2]) - goals.leftHand->position);
    CHECK(miss > 0.01f);
    CHECK(miss < glm::length(at(r, rest, r.joints.leftArm[2]) - goals.leftHand->position));
}

TEST_CASE("IK: the fingers close with the grip and trigger, both hands alike")
{
    const Rig r = rig();
    const Skeleton& s = r.base->skeleton;
    const auto posed = [&](size_t hand, const HandPose& hands)
    {
        IkGoals goals;
        goals.turns = fingerTurns(s, hand, hands);
        std::vector<JointPose> pose;
        applyIk(*r.base, r.shape, r.joints, goals, pose);
        return pose;
    };
    const std::vector<JointPose> rest(s.joints.size());
    for(const size_t hand : {size_t{0}, size_t{1}})
    {
        const std::string side = hand == 0 ? "Left" : "Right";
        const int index = s.find("mHandIndex3" + side);
        const int middle = s.find("mHandMiddle3" + side);
        const int thumb = s.find("mHandThumb3" + side);
        const int wrist = s.find("mWrist" + side);
        // Let go: as animated.
        CHECK(fingerTurns(s, hand, gripPose(hand, 0.0f, 0.0f)).empty());
        // Gripped: the fingers below the palm, but the index; the wrist
        // stays.
        const auto gripped = posed(hand, gripPose(hand, 1.0f, 0.0f));
        CHECK(at(r, gripped, middle).z < at(r, rest, middle).z - 0.02f);
        CHECK(at(r, gripped, thumb).z < at(r, rest, thumb).z - 0.02f);
        CHECK(glm::length(at(r, gripped, index) - at(r, rest, index)) < 1e-4f);
        CHECK(glm::length(at(r, gripped, wrist) - at(r, rest, wrist)) < 1e-4f);
        // The trigger: the index.
        const auto pulled = posed(hand, gripPose(hand, 0.0f, 1.0f));
        CHECK(at(r, pulled, index).z < at(r, rest, index).z - 0.02f);
        CHECK(glm::length(at(r, pulled, middle) - at(r, rest, middle)) < 1e-4f);
        // Half gripped: between.
        const auto half = posed(hand, gripPose(hand, 0.5f, 0.0f));
        const int knuckle = s.find("mHandMiddle2" + side); // (past it, a fist folds back up)
        CHECK(at(r, half, knuckle).z < at(r, rest, knuckle).z - 0.005f);
        CHECK(at(r, half, knuckle).z > at(r, gripped, knuckle).z + 0.005f);
        // A thumb across the fingers: nearer the little finger's side than
        // at rest (the thumb's side is ahead).
        CHECK(at(r, gripped, thumb).x < at(r, rest, thumb).x - 0.01f);
    }
    // The hands mirror each other.
    const auto left = posed(0, gripPose(0, 1.0f, 1.0f));
    const auto right = posed(1, gripPose(1, 1.0f, 1.0f));
    for(const char* name : {"mHandThumb3", "mHandIndex3", "mHandMiddle3", "mHandRing3", "mHandPinky3"})
    {
        const glm::vec3 a = at(r, left, s.find(std::string(name) + "Left"));
        const glm::vec3 b = at(r, right, s.find(std::string(name) + "Right"));
        CHECK(glm::length(a - b * glm::vec3(1.0f, -1.0f, 1.0f)) < 2e-3f);
    }
}

TEST_CASE("IK: tracked fingers held straight point straight ahead of the hand")
{
    const Rig r = rig();
    const Skeleton& s = r.base->skeleton;
    for(const size_t hand : {size_t{0}, size_t{1}})
    {
        HandPose open; // (every bone along the hand's axes)
        for(HandPose::Finger& f : open.fingers)
        {
            f.weight = 1.0f;
        }
        IkGoals goals;
        goals.turns = fingerTurns(s, hand, open);
        CHECK(goals.turns.size() == kFingers * kFingerBones);
        std::vector<JointPose> pose;
        applyIk(*r.base, r.shape, r.joints, goals, pose);
        const std::string side = hand == 0 ? "Left" : "Right";
        const glm::vec3 ahead(0.0f, hand == 0 ? 1.0f : -1.0f, 0.0f);
        // (the skeleton's fingers spread at rest: the little one by 44
        // degrees)
        for(const char* name : {"mHandThumb", "mHandIndex", "mHandMiddle", "mHandRing", "mHandPinky"})
        {
            const glm::vec3 from = at(r, pose, s.find(std::string(name) + "2" + side));
            const glm::vec3 to = at(r, pose, s.find(std::string(name) + "3" + side));
            CHECK(glm::dot(glm::normalize(to - from), ahead) > 0.99f);
        }
    }
}
