#include "viewer/avatar/BaseAvatar.hpp"
#include "viewer/avatar/JointLimits.hpp"

#include <doctest/doctest.h>

#include <glm/gtc/constants.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

using namespace viewer::avatar;

namespace
{

JointLimit::Range degrees(float min, float max)
{
    return {glm::radians(min), glm::radians(max)};
}

glm::quat turn(float degreesAbout, const glm::vec3& axis)
{
    return glm::angleAxis(glm::radians(degreesAbout), glm::normalize(axis));
}

// How far `q` turns, in degrees, signed about `axis`.
float about(const glm::quat& q, const glm::vec3& axis)
{
    const float angle = glm::degrees(glm::angle(q));
    return glm::dot(glm::axis(q), axis) < 0.0f ? -angle : angle;
}

bool same(const glm::quat& a, const glm::quat& b)
{
    return std::abs(glm::dot(a, b)) > 0.99999f;
}

} // namespace

TEST_CASE("Joint limits: a hinge turns about its axis, within its range")
{
    JointLimit elbow;
    elbow.swingX = degrees(0.0f, 0.0f);
    elbow.twist = degrees(-2.0f, 2.0f);
    elbow.swingZ = degrees(-150.0f, 0.0f);
    CHECK(elbow.hingeAxis() == 2);

    const glm::vec3 z(0.0f, 0.0f, 1.0f);
    CHECK(same(elbow.clamp(turn(-90.0f, z)), turn(-90.0f, z)));   // within: as it is
    CHECK(about(elbow.clamp(turn(-170.0f, z)), z) == doctest::Approx(-150.0f).epsilon(1e-3));
    CHECK(same(elbow.clamp(turn(30.0f, z)), glm::quat(1, 0, 0, 0))); // the wrong way: none
    CHECK(same(elbow.clamp(turn(30.0f, {1, 0, 0})), glm::quat(1, 0, 0, 0))); // locked
    CHECK(about(elbow.clamp(turn(45.0f, {0, 1, 0})), {0, 1, 0}) ==
          doctest::Approx(2.0f).epsilon(1e-3)); // twist, 2 degrees at most

    // A knee (the other swing axis) is a hinge too; with free twist, not.
    JointLimit knee;
    knee.swingX = degrees(-150.0f, 0.0f);
    knee.twist = degrees(0.0f, 0.0f);
    knee.swingZ = degrees(0.0f, 0.0f);
    CHECK(knee.hingeAxis() == 0);
    knee.twist.reset();
    CHECK(knee.hingeAxis() == -1);
}

TEST_CASE("Joint limits: a swing stays within the ellipse its two ranges make")
{
    JointLimit cone;
    cone.swingX = degrees(-10.0f, 60.0f); // further one way than the other
    cone.swingZ = degrees(-20.0f, 20.0f);

    // Along one axis: its own range, by side.
    const glm::vec3 x(1.0f, 0.0f, 0.0f);
    CHECK(about(cone.clamp(turn(50.0f, x)), x) == doctest::Approx(50.0f).epsilon(1e-3));
    CHECK(about(cone.clamp(turn(-50.0f, x)), x) == doctest::Approx(-10.0f).epsilon(1e-3));

    // Between the axes: on the ellipse, the same direction.
    const glm::quat c = cone.clamp(turn(60.0f, {1.0f, 0.0f, 1.0f}));
    const glm::vec3 v = glm::axis(c) * glm::angle(c);
    const float e = (v.x / glm::radians(60.0f)) * (v.x / glm::radians(60.0f)) +
                    (v.z / glm::radians(20.0f)) * (v.z / glm::radians(20.0f));
    CHECK(e == doctest::Approx(1.0f).epsilon(1e-3));
    CHECK(v.x == doctest::Approx(v.z).epsilon(1e-3));
    CHECK(std::abs(v.y) < 1e-4f);

    // Free twist stays free; a free swing axis too.
    CHECK(same(cone.clamp(turn(170.0f, {0, 1, 0})), turn(170.0f, {0, 1, 0})));
    JointLimit half;
    half.swingX = degrees(-10.0f, 10.0f);
    CHECK(same(half.clamp(turn(80.0f, {0, 0, 1})), turn(80.0f, {0, 0, 1})));
}

TEST_CASE("Joint limits: the axes are the joint's, whichever way they point")
{
    // Swing X along +Y, the twist along -X (as a bone pointing backwards).
    JointLimit l;
    l.frame = glm::mat3(glm::vec3(0, 1, 0), glm::vec3(-1, 0, 0), glm::vec3(0, 0, 1));
    l.swingX = degrees(-30.0f, 30.0f);
    const glm::vec3 y(0.0f, 1.0f, 0.0f);
    CHECK(about(l.clamp(turn(80.0f, y)), y) == doctest::Approx(30.0f).epsilon(1e-3));
    CHECK(same(l.clamp(turn(170.0f, {1, 0, 0})), turn(170.0f, {1, 0, 0}))); // twist: free
}

namespace
{

struct TempFile
{
    std::filesystem::path path;
    explicit TempFile(const std::string& text)
        : path(std::filesystem::temp_directory_path() /
               ("obelisk_joint_limits_" + std::to_string(reinterpret_cast<uintptr_t>(this)) + ".xml"))
    {
        std::ofstream(path) << text;
    }
    ~TempFile() { std::filesystem::remove(path); }
};

Skeleton twoJoints()
{
    Skeleton s;
    s.joints.push_back(Joint{"mShoulderLeft"});
    s.joints.push_back(Joint{"mElbowLeft", 0});
    s.byName["mShoulderLeft"] = 0;
    s.byName["mElbowLeft"] = 1;
    return s;
}

std::string file(const std::string& joints, int version = 1)
{
    return "<?xml version='1.0' encoding='UTF-8'?><llsd><map><key>version</key><integer>" +
           std::to_string(version) + "</integer><key>joints</key><map>" + joints +
           "</map></map></llsd>";
}

std::string axis(const char* key, const char* xyz, const char* range = nullptr)
{
    std::string out = std::string("<key>") + key + "</key><map><key>axis</key><array>";
    std::string v = xyz;
    for(size_t start = 0, space; start <= v.size(); start = space + 1)
    {
        space = v.find(' ', start);
        if(space == std::string::npos)
        {
            space = v.size();
        }
        out += "<real>" + v.substr(start, space - start) + "</real>";
    }
    out += "</array>";
    if(range)
    {
        const std::string r = range;
        const size_t space = r.find(' ');
        out += "<key>min</key><real>" + r.substr(0, space) + "</real><key>max</key><real>" +
               r.substr(space + 1) + "</real>";
    }
    return out + "</map>";
}

} // namespace

TEST_CASE("Joint limits: read from Plywood Cube's file")
{
    const Skeleton s = twoJoints();
    const TempFile good(file(
        "<key>mElbowLeft</key><map>" + axis("swing_x", "1 0 0", "0 0") +
        axis("twist", "0 1 0", "-2 2") + axis("swing_z", "0 0 1", "-150 0") +
        "</map><key>mNoSuchJoint</key><map>" + axis("twist", "0 1 0", "-5 5") +
        "</map><key>mShoulderLeft</key><map>" + axis("twist", "0 1 0") + "</map>"));
    const auto limits = loadJointLimits(good.path, s);
    REQUIRE(limits);
    REQUIRE(limits->size() == 2);
    CHECK(!(*limits)[0]); // an axis with no range: free, so no limit
    REQUIRE((*limits)[1]);
    const JointLimit& elbow = *(*limits)[1];
    CHECK(elbow.hingeAxis() == 2);
    CHECK(elbow.swingZ->min == doctest::Approx(glm::radians(-150.0f)));
    CHECK(elbow.twist->max == doctest::Approx(glm::radians(2.0f)));

    // Two axes are enough: the third is across them.
    const TempFile two(file("<key>mElbowLeft</key><map>" + axis("swing_x", "0 0 1", "-10 10") +
                            axis("swing_z", "1 0 0", "-5 5") + "</map>"));
    const auto fromTwo = loadJointLimits(two.path, s);
    REQUIRE(fromTwo);
    REQUIRE((*fromTwo)[1]);
    // Right-handed: twist = swing Z x swing X = (1,0,0) x (0,0,1) = -Y.
    CHECK(glm::length((*fromTwo)[1]->frame[1] - glm::vec3(0, -1, 0)) < 1e-5f);

    // Not to be used: other versions, not LLSD, a swing with no twist axis.
    CHECK(!loadJointLimits(TempFile(file("", 2)).path, s));
    CHECK(!loadJointLimits(TempFile("not llsd").path, s));
    CHECK(!loadJointLimits(
        TempFile(file("<key>mElbowLeft</key><map>" + axis("swing_x", "1 0 0", "-5 5") + "</map>"))
            .path,
        s));
    CHECK(!loadJointLimits(std::filesystem::path("/nonexistent/avatar_ik_limits.xml"), s));
}

TEST_CASE("Joint limits: the default avatar loads its file")
{
    auto base = BaseAvatar::load(VIEWER_CHARACTER_DIR);
    REQUIRE(base);
    CHECK(base->jointLimitsError.empty());
    CHECK(base->jointLimits.size() == base->skeleton.joints.size());
}
