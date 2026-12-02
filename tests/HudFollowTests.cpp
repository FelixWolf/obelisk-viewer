#include "HudFollow.hpp"

#include <doctest/doctest.h>

#include <glm/gtc/constants.hpp>

#include <cmath>

using namespace viewer;

namespace
{

glm::vec3 facing(float degrees)
{
    const float r = glm::radians(degrees);
    return {std::cos(r), std::sin(r), 0.0f};
}

} // namespace

TEST_CASE("HUD follow: starts straight ahead of the head")
{
    HudFollow f;
    const auto p = f.update({1.0f, 2.0f, 1.6f}, facing(90.0f), 0.0);
    CHECK(p.pivot == glm::vec3(1.0f, 2.0f, 1.6f));
    CHECK(p.yaw == doctest::Approx(glm::half_pi<float>()));
}

TEST_CASE("HUD follow: looking a little aside doesn't turn it")
{
    HudFollow f;
    f.update({}, facing(0.0f), 0.0);
    double now = 0.0;
    HudFollow::Place p;
    for(int i = 0; i < 100; i++)
    {
        p = f.update({}, facing(20.0f), now += 0.016);
    }
    CHECK(p.yaw == doctest::Approx(0.0f));
}

TEST_CASE("HUD follow: looking well away turns it round, all the way")
{
    HudFollow f;
    f.update({}, facing(0.0f), 0.0);
    double now = 0.0;
    HudFollow::Place p = f.update({}, facing(60.0f), now += 0.016);
    CHECK(p.yaw > 0.0f);
    CHECK(p.yaw < glm::radians(60.0f));
    for(int i = 0; i < 300; i++)
    {
        p = f.update({}, facing(60.0f), now += 0.016);
    }
    CHECK(std::abs(p.yaw - glm::radians(60.0f)) <= f.settle);
    // Settled: a look back within the dead zone leaves it.
    const float settled = p.yaw;
    for(int i = 0; i < 100; i++)
    {
        p = f.update({}, facing(45.0f), now += 0.016);
    }
    CHECK(p.yaw == doctest::Approx(settled));
}

TEST_CASE("HUD follow: turns the short way across behind")
{
    HudFollow f;
    f.update({}, facing(170.0f), 0.0);
    double now = 0.0;
    HudFollow::Place p;
    for(int i = 0; i < 300; i++)
    {
        p = f.update({}, facing(-150.0f), now += 0.016);
    }
    // 40 degrees on through 180, not 320 back.
    CHECK(std::abs(std::remainder(p.yaw - glm::radians(-150.0f), glm::two_pi<float>())) <=
          f.settle);
}

TEST_CASE("HUD follow: leaning in leaves it; walking away takes it along")
{
    HudFollow f;
    f.update({}, facing(0.0f), 0.0);
    auto p = f.update({0.3f, 0.0f, 0.1f}, facing(0.0f), 0.016);
    CHECK(p.pivot == glm::vec3(0.0f));
    p = f.update({2.0f, 0.0f, -0.5f}, facing(0.0f), 0.032);
    CHECK(p.pivot.x == doctest::Approx(2.0f - f.lean));
    CHECK(p.pivot.y == doctest::Approx(0.0f));
    CHECK(p.pivot.z == doctest::Approx(-0.5f + f.rise));
}

TEST_CASE("HUD follow: looking straight down keeps its heading")
{
    HudFollow f;
    f.update({}, facing(30.0f), 0.0);
    const auto p = f.update({}, {0.0f, 0.0f, -1.0f}, 0.016);
    CHECK(p.yaw == doctest::Approx(glm::radians(30.0f)));
}

TEST_CASE("HUD follow: recentered, straight ahead again")
{
    HudFollow f;
    f.update({}, facing(0.0f), 0.0);
    f.recenter();
    const auto p = f.update({1.0f, 0.0f, 0.0f}, facing(20.0f), 0.016);
    CHECK(p.yaw == doctest::Approx(glm::radians(20.0f)));
    CHECK(p.pivot == glm::vec3(1.0f, 0.0f, 0.0f));
}
