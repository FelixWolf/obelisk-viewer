#pragma once

// The avatar's fingers following the wearer's in VR: as the headset's
// finger tracking has them, or closed by the controllers' buttons
// (gripPose). Either is a HandPose, which knows nothing of the skeleton or
// of OpenXR; fingerTurns makes it the turns of an avatar's Bento finger
// bones (IkGoals::turns).

#include "viewer/avatar/BaseAvatar.hpp"
#include "viewer/avatar/Ik.hpp"

#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstddef>
#include <vector>

namespace viewer::avatar
{

constexpr size_t kFingers = 5;     // thumb, index, middle, ring, little
constexpr size_t kFingerBones = 3; // from the knuckle (the thumb's: its base) out

struct HandPose
{
    struct Finger
    {
        // Each bone's turn from the hand's axes (all of them, not from the
        // bone before): +X along the bone (the hand: ahead from the wrist),
        // +Z out of its back (a finger's nail, the back of the hand), +Y
        // left of those.
        std::array<glm::quat, kFingerBones> bones{glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                                                  glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                                                  glm::quat(1.0f, 0.0f, 0.0f, 0.0f)};
        float weight = 0.0f; // 0: as animated, 1: as here
    };
    std::array<Finger, kFingers> fingers;
};

// A hand (0 left, 1 right) holding a controller that doesn't feel the
// fingers: a fist, closed as far (0 to 1) as the grip is squeezed (the
// thumb, and the fingers but the index) and the trigger is pulled (the
// index). The fingers let go of are as animated.
HandPose gripPose(size_t hand, float grip, float trigger);

// A hand's pose as turns of the skeleton's finger bones (none for bones it
// hasn't got, or of no weight).
std::vector<IkGoals::Turn> fingerTurns(const Skeleton& skeleton, size_t hand, const HandPose& pose);

} // namespace viewer::avatar
