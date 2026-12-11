#include "viewer/avatar/Hands.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <string>

namespace viewer::avatar
{

namespace
{

// The turn from the axes to: +X along `along`, +Z as near `back` as is
// square to it.
glm::quat facing(const glm::vec3& along, const glm::vec3& back)
{
    const glm::vec3 x = glm::normalize(along);
    const glm::vec3 z = glm::normalize(back - x * glm::dot(back, x));
    return glm::normalize(glm::quat_cast(glm::mat3(x, glm::cross(z, x), z)));
}

// The hand's axes (HandPose's) in its wrist joint's: as the skeleton
// stands, arms out, the fingers are along +Y on the left and -Y on the
// right, the back of the hand up and the thumb ahead (+X).
glm::quat handAxes(size_t hand)
{
    return facing(glm::vec3(0.0f, hand == 0 ? 1.0f : -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
}

} // namespace

HandPose gripPose(size_t hand, float grip, float trigger)
{
    // The thumb's side of the hand (left of ahead on the right hand).
    const float thumbward = hand == 0 ? -1.0f : 1.0f;
    HandPose pose;

    // The fingers: each joint's bend further, toward the palm; and how far
    // toward the thumb's side they close (the little finger's the most
    // away).
    constexpr std::array<float, kFingerBones> kBends{75.0f, 80.0f, 50.0f};
    constexpr std::array<float, kFingers> kAside{0.0f, 3.0f, 0.0f, -3.0f, -6.0f};
    for(size_t f = 1; f < kFingers; f++)
    {
        HandPose::Finger& finger = pose.fingers[f];
        const glm::quat aside =
            glm::angleAxis(thumbward * glm::radians(kAside[f]), glm::vec3(0.0f, 0.0f, 1.0f));
        float bend = 0.0f;
        for(size_t b = 0; b < kFingerBones; b++)
        {
            bend += glm::radians(kBends[b]);
            finger.bones[b] = aside * glm::angleAxis(bend, glm::vec3(0.0f, 1.0f, 0.0f));
        }
        finger.weight = std::clamp(f == 1 ? trigger : grip, 0.0f, 1.0f);
    }

    // The thumb: out below the palm, then across the closed fingers, its
    // nail on the outside of that bend.
    const glm::vec3 out = glm::normalize(glm::vec3(0.55f, 0.35f * thumbward, -0.75f));
    const glm::vec3 across = glm::normalize(glm::vec3(0.4f, -0.9f * thumbward, -0.15f));
    const std::array<glm::vec3, kFingerBones> along{out, glm::normalize(out + across), across};
    const glm::vec3 hinge = glm::normalize(glm::cross(out, across));
    for(size_t b = 0; b < kFingerBones; b++)
    {
        pose.fingers[0].bones[b] = facing(along[b], glm::cross(along[b], hinge));
    }
    pose.fingers[0].weight = std::clamp(grip, 0.0f, 1.0f);
    return pose;
}

std::vector<IkGoals::Turn> fingerTurns(const Skeleton& skeleton, size_t hand, const HandPose& pose)
{
    static constexpr std::array<const char*, kFingers> kNames{"Thumb", "Index", "Middle", "Ring",
                                                              "Pinky"};
    const char* side = hand == 0 ? "Left" : "Right";
    const glm::quat axes = handAxes(hand);
    std::vector<IkGoals::Turn> turns;
    for(size_t f = 0; f < kFingers; f++)
    {
        const HandPose::Finger& finger = pose.fingers[f];
        std::array<int, kFingerBones> joints{};
        bool all = finger.weight > 0.0f;
        for(size_t b = 0; b < kFingerBones; b++)
        {
            joints[b] =
                skeleton.find(std::string("mHand") + kNames[f] + std::to_string(b + 1) + side);
            all = all && joints[b] >= 0;
        }
        if(!all)
        {
            continue;
        }
        // The nails face up as the skeleton stands; the thumb's halfway
        // round to its outside.
        const glm::vec3 nail = f == 0 ? glm::vec3(1.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
        glm::quat parent(1.0f, 0.0f, 0.0f, 0.0f); // the wrist
        for(size_t b = 0; b < kFingerBones; b++)
        {
            // The bones lie as their ends are from them (the last, whose
            // end the skeleton doesn't keep, on along the one before), not
            // straight ahead: turned from there.
            const int end = joints[std::min(b + 1, kFingerBones - 1)];
            const glm::quat rest = facing(skeleton.joints[static_cast<size_t>(end)].position, nail);
            const glm::quat turned = glm::normalize(axes * finger.bones[b] * glm::inverse(rest));
            turns.push_back({joints[b], glm::normalize(glm::inverse(parent) * turned),
                             std::min(finger.weight, 1.0f)});
            parent = turned;
        }
    }
    return turns;
}

} // namespace viewer::avatar
