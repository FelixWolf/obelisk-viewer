#pragma once

// How far each joint turns, for IK: our own file, avatar_ik_limits.xml,
// written by the Plywood Cube Blender add-on from Blender's IK limits (Bone
// Properties > Inverse Kinematics), and enforced the way Blender's IK
// enforces them: a turn about the bone (Blender's Y, the twist) and a
// swing off it (about X and Z), the twist and each swing axis kept within
// its range, the swing within an ellipse of the two (one quarter per pair
// of signs, so a joint can bend further one way than the other).
//
// File (LLSD XML): {version: 1, joints: {<joint>: {twist, swing_x,
// swing_z}}}, each {axis: [x, y, z], min, max (degrees)[, stiffness]}, the
// axis in the joint's frame at rest (the avatar's: +X forward, +Y left, +Z
// up; the skeleton's joints have no rest rotation). An axis left out, or
// with no min and max, is free; min = max = 0 locks it.

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace viewer::avatar
{

struct Skeleton;

struct JointLimit
{
    struct Range
    {
        float min = 0.0f; // radians, <= 0
        float max = 0.0f; // radians, >= 0
    };
    // Columns: the swing X axis, the twist axis (along the bone), the swing
    // Z axis, in the joint's frame; right-handed.
    glm::mat3 frame{1.0f};
    std::optional<Range> swingX, twist, swingZ; // none: free

    // A hinge (an elbow, a knee): one swing axis turns, the other doesn't,
    // and the bone doesn't twist. Its axis's column in `frame` (0 or 2),
    // or -1.
    int hingeAxis() const;
    // `local` (the joint's rotation relative to its parent) brought within
    // the limits.
    glm::quat clamp(const glm::quat& local) const;
};

// Per skeleton joint; none where the joint turns freely.
using JointLimits = std::vector<std::optional<JointLimit>>;

// Joints the file names that the skeleton doesn't have are left out.
std::expected<JointLimits, std::string> loadJointLimits(const std::filesystem::path& file,
                                                        const Skeleton& skeleton);

} // namespace viewer::avatar
