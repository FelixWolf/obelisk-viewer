#include "BodySteps.hpp"

#include <doctest/doctest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

using namespace viewer;

namespace
{

// Standing feet, a little apart (left, right), as animated.
const std::array<glm::vec3, 2> kFeet = {glm::vec3(0.0f, 0.1f, -0.9f),
                                        glm::vec3(0.0f, -0.1f, -0.9f)};
constexpr float kFrame = 1.0f / 90.0f;

bool lifted(const BodySteps::Result& r, size_t f)
{
    return r.feet[f] && r.feet[f]->z > kFeet[f].z + 1e-4f;
}

} // namespace

TEST_CASE("Body steps: the pelvis follows the head, the feet stay planted for a lean")
{
    BodySteps steps;
    steps.update({0.0f, 0.0f}, kFeet, 1.0f, false, kFrame); // standing
    BodySteps::Result r;
    for(int i = 0; i < 90; i++)
    {
        r = steps.update({0.15f, 0.0f}, kFeet, 1.0f, false, kFrame);
        CHECK_FALSE(lifted(r, 0));
        CHECK_FALSE(lifted(r, 1));
    }
    CHECK(r.shift.x == doctest::Approx(0.15f).epsilon(0.01));
    // Both feet where they stood.
    REQUIRE(r.feet[0]);
    REQUIRE(r.feet[1]);
    CHECK(glm::length(*r.feet[0] - kFeet[0]) < 1e-4f);
    CHECK(glm::length(*r.feet[1] - kFeet[1]) < 1e-4f);
}

TEST_CASE("Body steps: gone too far, the feet step after it, one at a time")
{
    BodySteps steps;
    steps.update({0.0f, 0.0f}, kFeet, 1.0f, false, kFrame);
    const glm::vec2 wanted(0.0f, 0.5f); // to the left
    BodySteps::Result r;
    std::array<bool, 2> stepped{};
    for(int i = 0; i < 180; i++)
    {
        r = steps.update(wanted, kFeet, 1.0f, false, kFrame);
        CHECK_FALSE((lifted(r, 0) && lifted(r, 1))); // never both in the air
        stepped[0] = stepped[0] || lifted(r, 0);
        stepped[1] = stepped[1] || lifted(r, 1);
    }
    CHECK(stepped[0]);
    CHECK(stepped[1]);
    CHECK_FALSE(steps.stepping());
    // Under the body, about.
    for(size_t f = 0; f < 2; f++)
    {
        REQUIRE(r.feet[f]);
        CHECK(glm::length(glm::vec2(*r.feet[f]) - (glm::vec2(kFeet[f]) + wanted)) <
              BodySteps::kReach);
    }
}

TEST_CASE("Body steps: turning in place steps the feet round")
{
    BodySteps steps;
    steps.update({0.0f, 0.0f}, kFeet, 1.0f, false, kFrame);
    // Avatar space turned 90 degrees: planted feet stay in the world, so
    // they're off where they'd be under the body, and step back under it.
    const glm::mat4 turned =
        glm::inverse(glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(0, 0, 1)));
    auto r = steps.update({0.0f, 0.0f}, kFeet, 1.0f, false, kFrame, turned);
    REQUIRE(r.feet[1]);
    CHECK(glm::length(glm::vec2(*r.feet[1]) - glm::vec2(kFeet[1])) > 0.1f);
    for(int i = 0; i < 180; i++)
    {
        r = steps.update({0.0f, 0.0f}, kFeet, 1.0f, false, kFrame);
    }
    for(size_t f = 0; f < 2; f++)
    {
        REQUIRE(r.feet[f]);
        CHECK(glm::length(*r.feet[f] - kFeet[f]) < 0.05f);
    }
}

TEST_CASE("Body steps: bigger avatars reach farther before stepping")
{
    BodySteps small;
    BodySteps big;
    small.update({0.0f, 0.0f}, kFeet, 1.0f, false, kFrame);
    big.update({0.0f, 0.0f}, kFeet, 2.0f, false, kFrame);
    bool smallStepped = false;
    bool bigStepped = false;
    for(int i = 0; i < 90; i++)
    {
        small.update({0.3f, 0.0f}, kFeet, 1.0f, false, kFrame);
        big.update({0.3f, 0.0f}, kFeet, 2.0f, false, kFrame);
        smallStepped = smallStepped || small.stepping();
        bigStepped = bigStepped || big.stepping();
    }
    CHECK(smallStepped);
    CHECK_FALSE(bigStepped);
}

TEST_CASE("Body steps: moving of itself, the feet as animated")
{
    BodySteps steps;
    BodySteps::Result r;
    for(int i = 0; i < 90; i++)
    {
        r = steps.update({0.6f, 0.0f}, kFeet, 1.0f, true, kFrame);
        CHECK_FALSE(r.feet[0]);
        CHECK_FALSE(r.feet[1]);
    }
    CHECK(glm::length(r.shift - glm::vec2(0.6f, 0.0f)) < 0.01f);
}
