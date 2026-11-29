#include "viewer/avatar/JointLimits.hpp"

#include "viewer/avatar/BaseAvatar.hpp"
#include "viewer/llsd/Serialization.hpp"
#include "viewer/llsd/Value.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>

namespace viewer::avatar
{

namespace
{

constexpr float kLocked = 1e-4f;                          // radians: no room to turn
constexpr float kHingeTwist = glm::radians(10.0f) + 1e-4f; // a hinge's twist at most

// Within [-pi, pi].
float wrap(float angle)
{
    while(angle > glm::pi<float>())
    {
        angle -= glm::two_pi<float>();
    }
    while(angle < -glm::pi<float>())
    {
        angle += glm::two_pi<float>();
    }
    return angle;
}

float clampTo(float angle, const JointLimit::Range& r)
{
    return std::clamp(angle, r.min, r.max);
}

// How far the swing may go along one axis, on the side `value` is on.
std::optional<float> reach(const std::optional<JointLimit::Range>& r, float value)
{
    if(!r)
    {
        return std::nullopt;
    }
    return value >= 0.0f ? r->max : -r->min;
}

// The swing, as a rotation vector's X and Z (radians), brought within the
// limits: each limited axis to its range, and when both are, within the
// ellipse their ranges on these sides make (as Blender's IK).
void clampSwing(const JointLimit& l, float& x, float& z)
{
    const std::optional<float> rx = reach(l.swingX, x);
    const std::optional<float> rz = reach(l.swingZ, z);
    if(rx && *rx < kLocked)
    {
        x = 0.0f;
    }
    if(rz && *rz < kLocked)
    {
        z = 0.0f;
    }
    if(rx && rz && *rx >= kLocked && *rz >= kLocked)
    {
        const float e = (x / *rx) * (x / *rx) + (z / *rz) * (z / *rz);
        if(e > 1.0f)
        {
            const float scale = 1.0f / std::sqrt(e);
            x *= scale;
            z *= scale;
        }
        return;
    }
    if(rx && *rx >= kLocked)
    {
        x = clampTo(x, *l.swingX);
    }
    if(rz && *rz >= kLocked)
    {
        z = clampTo(z, *l.swingZ);
    }
}

std::optional<glm::vec3> vec3Of(const llsd::Value& v)
{
    const auto* a = v.get<llsd::Array>();
    if(!a || a->size() != 3)
    {
        return std::nullopt;
    }
    return glm::vec3(static_cast<float>((*a)[0].asReal()), static_cast<float>((*a)[1].asReal()),
                     static_cast<float>((*a)[2].asReal()));
}

glm::vec3 anyPerpendicular(const glm::vec3& v)
{
    const glm::vec3 other =
        std::abs(v.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
    return glm::normalize(glm::cross(v, other));
}

} // namespace

int JointLimit::hingeAxis() const
{
    if(!twist || twist->max - twist->min > kHingeTwist)
    {
        return -1;
    }
    auto locked = [](const std::optional<Range>& r)
    { return r && r->max - r->min < kLocked; };
    auto moves = [](const std::optional<Range>& r) { return !r || r->max - r->min >= kLocked; };
    if(locked(swingX) && moves(swingZ))
    {
        return 2;
    }
    if(locked(swingZ) && moves(swingX))
    {
        return 0;
    }
    return -1;
}

glm::quat JointLimit::clamp(const glm::quat& local) const
{
    // In the limits' frame: the twist about Y, the swing off it
    // (local = swing * twist).
    const glm::quat f = glm::quat_cast(frame);
    glm::quat q = glm::normalize(glm::inverse(f) * local * f);
    if(q.w < 0.0f)
    {
        q = -q;
    }
    glm::quat t(q.w, 0.0f, q.y, 0.0f);
    const float tl = glm::length(t);
    t = tl < 1e-6f ? glm::quat(1.0f, 0.0f, 0.0f, 0.0f) : t / tl;
    glm::quat s = glm::normalize(q * glm::inverse(t));
    if(s.w < 0.0f)
    {
        s = -s;
    }

    float twistAngle = wrap(2.0f * std::atan2(t.y, t.w));
    if(twist)
    {
        twistAngle = clampTo(twistAngle, *twist);
    }

    const float half = std::acos(std::clamp(s.w, -1.0f, 1.0f));
    const float sinHalf = std::sin(half);
    float x = 0.0f;
    float z = 0.0f;
    if(sinHalf > 1e-6f)
    {
        x = s.x / sinHalf * 2.0f * half;
        z = s.z / sinHalf * 2.0f * half;
    }
    clampSwing(*this, x, z);

    const float angle = std::sqrt(x * x + z * z);
    const glm::quat swing = angle < 1e-7f
                                ? glm::quat(1.0f, 0.0f, 0.0f, 0.0f)
                                : glm::angleAxis(angle, glm::vec3(x, 0.0f, z) / angle);
    const glm::quat turned = swing * glm::angleAxis(twistAngle, glm::vec3(0.0f, 1.0f, 0.0f));
    return glm::normalize(f * turned * glm::inverse(f));
}

std::expected<JointLimits, std::string> loadJointLimits(const std::filesystem::path& file,
                                                        const Skeleton& skeleton)
{
    std::ifstream in(file, std::ios::binary);
    if(!in)
    {
        return std::unexpected("can't read " + file.filename().string());
    }
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    auto parsed = llsd::fromXml(text);
    if(!parsed)
    {
        return std::unexpected(file.filename().string() + ": " + parsed.error());
    }
    const llsd::Value& root = *parsed;
    if(!root.isMap() || root["version"].asInteger() != 1)
    {
        return std::unexpected(file.filename().string() + ": not version 1");
    }
    const auto* joints = root["joints"].get<llsd::Map>();
    if(!joints)
    {
        return std::unexpected(file.filename().string() + ": no joints");
    }

    JointLimits limits(skeleton.joints.size());
    for(const auto& [name, entry] : *joints)
    {
        const int joint = skeleton.find(name);
        if(joint < 0 || !entry.isMap())
        {
            continue;
        }
        // Columns: swing X, twist, swing Z (Blender's X, Y, Z).
        constexpr std::array<const char*, 3> kKeys = {"swing_x", "twist", "swing_z"};
        std::array<std::optional<glm::vec3>, 3> axes;
        std::array<std::optional<JointLimit::Range>, 3> ranges;
        for(size_t i = 0; i < kKeys.size(); i++)
        {
            const llsd::Value& a = entry[kKeys[i]];
            if(!a.isMap())
            {
                continue;
            }
            const auto axis = vec3Of(a["axis"]);
            if(!axis || glm::length(*axis) < 1e-6f)
            {
                return std::unexpected(file.filename().string() + ": " + name + " " + kKeys[i] +
                                       " has no axis");
            }
            axes[i] = glm::normalize(*axis);
            if(a.has("min") && a.has("max"))
            {
                ranges[i] = JointLimit::Range{
                    std::min(glm::radians(static_cast<float>(a["min"].asReal())), 0.0f),
                    std::max(glm::radians(static_cast<float>(a["max"].asReal())), 0.0f)};
            }
        }
        if(!ranges[0] && !ranges[1] && !ranges[2])
        {
            continue; // turns freely
        }

        // The frame from the axes given (the third from the other two),
        // made exactly orthonormal around the twist axis.
        glm::vec3 x, y, z;
        if(axes[1])
        {
            y = *axes[1];
            if(axes[0])
            {
                x = *axes[0];
            }
            else if(axes[2])
            {
                x = glm::cross(y, *axes[2]);
            }
            else
            {
                x = anyPerpendicular(y);
            }
        }
        else if(axes[0] && axes[2])
        {
            x = *axes[0];
            y = glm::cross(*axes[2], *axes[0]);
        }
        else
        {
            return std::unexpected(file.filename().string() + ": " + name +
                                   " needs its twist axis or both swing axes");
        }
        y = glm::normalize(y);
        x = x - y * glm::dot(x, y);
        if(glm::length(x) < 1e-6f)
        {
            return std::unexpected(file.filename().string() + ": " + name +
                                   "'s axes don't make a frame");
        }
        x = glm::normalize(x);
        z = glm::cross(x, y);

        JointLimit limit;
        limit.frame = glm::mat3(x, y, z);
        limit.swingX = ranges[0];
        limit.twist = ranges[1];
        limit.swingZ = ranges[2];
        limits[static_cast<size_t>(joint)] = limit;
    }
    return limits;
}

} // namespace viewer::avatar
