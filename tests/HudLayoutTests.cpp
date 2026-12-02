#include "HudLayout.hpp"

#include "viewer/llsd/Serialization.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>

using namespace viewer;
namespace fs = std::filesystem;

namespace
{

fs::path scratchFile()
{
    std::random_device random;
    return fs::temp_directory_path() /
           ("viewer_hud_layout_" + std::to_string(random()) + "/huds.llsd");
}

const Uuid kA = *Uuid::parse("11111111-2222-3333-4444-555555555555");
const Uuid kB = *Uuid::parse("aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee");

HudPlace onArm()
{
    HudPlace p;
    p.attachment = HudAttachment::LeftArm;
    p.position = glm::vec3(0.1f, -0.25f, 1.5f);
    p.rotation = glm::normalize(glm::quat(0.9f, 0.1f, -0.3f, 0.2f));
    return p;
}

} // namespace

TEST_CASE("HUD layout: the file's form")
{
    const llsd::Value v = HudLayout::toLlsd({{kA, onArm()}});
    const llsd::Value& entry = v[kA.toString()];
    CHECK(entry["attachment"].asInteger() == 4);
    CHECK(entry["position"][1].asReal() == doctest::Approx(-0.25));
    // x, y, z, w
    CHECK(entry["rotation"][0].asReal() == doctest::Approx(onArm().rotation.x));
    CHECK(entry["rotation"][3].asReal() == doctest::Approx(onArm().rotation.w));
    CHECK(entry["size"].asReal() == doctest::Approx(1.0));
}

TEST_CASE("HUD layout: size and hands")
{
    HudPlace held = onArm();
    held.attachment = HudAttachment::RightHand;
    held.size = 0.5f;
    const auto back = HudLayout::fromLlsd(HudLayout::toLlsd({{kA, held}}));
    REQUIRE(back.contains(kA));
    CHECK(back.at(kA).attachment == HudAttachment::RightHand);
    CHECK(back.at(kA).size == doctest::Approx(0.5f));

    const auto value = llsd::fromJson(R"({
        ")" + kA.toString() + R"(": {"attachment": 6, "size": 100},
        ")" + kB.toString() + R"(": {"attachment": 1, "size": -2}
    })");
    REQUIRE(value);
    const auto places = HudLayout::fromLlsd(*value);
    CHECK(places.at(kA).attachment == HudAttachment::LeftHand);
    CHECK(places.at(kA).size == doctest::Approx(kHudSizeMax));
    CHECK(places.at(kB).size == doctest::Approx(1.0f)); // nonsense: ignored
}

TEST_CASE("HUD layout: read as written by hand (JSON)")
{
    const auto value = llsd::fromJson(R"({
        ")" + kA.toString() + R"(": {"position": [0, 0, 0], "rotation": [0, 0, 0, 0], "attachment": 2},
        ")" + kB.toString() + R"(": {"position": [1, 2, 3], "rotation": [0, 0, 0, 1], "attachment": 3},
        "not-a-key": {"attachment": 1},
        "cccccccc-0000-0000-0000-000000000000": {"attachment": 9}
    })");
    REQUIRE(value);
    const auto places = HudLayout::fromLlsd(*value);
    CHECK(places.size() == 2);
    const HudPlace& menu = places.at(kA);
    CHECK(menu.attachment == HudAttachment::MainMenu);
    CHECK_FALSE(menu.posed()); // all zeros: where its point puts it
    const HudPlace& avatar = places.at(kB);
    CHECK(avatar.attachment == HudAttachment::AvatarSpace);
    CHECK(avatar.posed());
    CHECK(avatar.position == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(avatar.rotation.w == doctest::Approx(1.0f));
}

TEST_CASE("HUD layout: a hand-written JSON file is read")
{
    const fs::path file = scratchFile();
    fs::create_directories(file.parent_path());
    {
        std::ofstream out(file);
        out << "{\"" << kA.toString()
            << "\": {\"position\": [0.1, 0, 1.2], \"rotation\": [0, 0, 0, 1], "
               "\"attachment\": 5}}\n";
    }
    HudLayout layout;
    layout.open(file);
    REQUIRE(layout.get(kA));
    CHECK(layout.get(kA)->attachment == HudAttachment::RightArm);
    CHECK(layout.get(kA)->position.z == doctest::Approx(1.2f));
    fs::remove_all(file.parent_path());
}

TEST_CASE("HUD layout: kept in the file, read back")
{
    const fs::path file = scratchFile();
    {
        HudLayout layout;
        layout.open(file);
        CHECK_FALSE(layout.get(kA));
        layout.set(kA, onArm());
        HudPlace never;
        never.attachment = HudAttachment::Never;
        layout.set(kB, never);
        layout.set(kB, std::nullopt); // back to the default
    }
    HudLayout again;
    again.open(file);
    REQUIRE(again.get(kA));
    CHECK(again.get(kA)->attachment == HudAttachment::LeftArm);
    CHECK(again.get(kA)->rotation.x == doctest::Approx(onArm().rotation.x));
    CHECK_FALSE(again.get(kB));
    fs::remove_all(file.parent_path());
}

TEST_CASE("HUD layout: closed, nothing is kept")
{
    HudLayout layout;
    layout.set(kA, onArm()); // no file: only in memory
    CHECK(layout.get(kA));
    layout.close();
    CHECK_FALSE(layout.get(kA));
}

TEST_CASE("HUD layout: a main menu edge")
{
    HudPlace beside;
    beside.attachment = HudAttachment::MainMenu;
    beside.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    beside.position = glm::vec3(0.0f, 0.3f, -0.1f);
    beside.edge = HudEdge::Left;
    const llsd::Value v = HudLayout::toLlsd({{kA, beside}, {kB, onArm()}});
    CHECK(v[kA.toString()]["edge"].asInteger() == 3);
    CHECK_FALSE(v[kB.toString()].has("edge")); // not snapped to one: left out
    const auto back = HudLayout::fromLlsd(v);
    CHECK(back.at(kA) == beside);
    CHECK(back.at(kB).edge == HudEdge::None);

    // Only with the main menu, and only edges there are.
    const auto value = llsd::fromJson(R"({
        ")" + kA.toString() + R"(": {"attachment": 4, "edge": 1},
        ")" + kB.toString() + R"(": {"attachment": 2, "edge": 7}
    })");
    REQUIRE(value);
    const auto places = HudLayout::fromLlsd(*value);
    CHECK(places.at(kA).edge == HudEdge::None);
    CHECK(places.at(kB).edge == HudEdge::None);
}
