#include "ControllerModels.hpp"

#include <doctest/doctest.h>

#include <glm/glm.hpp>

#include <filesystem>
#include <fstream>
#include <string_view>

using namespace viewer;

namespace
{

bool near(const glm::vec3& a, const glm::vec3& b)
{
    return glm::length(a - b) < 1e-4f;
}

} // namespace

TEST_CASE("Controller models: an OBJ's polygons, by material")
{
    const auto groups = parseObj("mtllib x.mtl\n"
                                 "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\n"
                                 "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
                                 "vn 0 0 1\n"
                                 "usemtl a\n"
                                 "f 1/1/1 2/2/1 3/3/1 4/4/1\n"
                                 "usemtl b\n"
                                 "f -4/1/1 -3/2/1 -2/3/1\n");
    REQUIRE(groups.size() == 2);
    CHECK(groups[0].material == "a");
    CHECK(groups[0].vertices.size() == 4);
    CHECK(groups[0].indices == std::vector<uint32_t>{0, 1, 2, 0, 2, 3}); // the quad fanned
    CHECK(groups[0].vertices[0].uv == glm::vec2(0.0f, 1.0f));            // V flipped
    CHECK(groups[0].vertices[0].normal == glm::vec3(0.0f, 0.0f, 1.0f));
    CHECK(groups[1].material == "b");
    REQUIRE(groups[1].vertices.size() == 3); // (relative indices)
    CHECK(groups[1].vertices[2].position == glm::vec3(1.0f, 1.0f, 0.0f));
}

TEST_CASE("Controller models: SteamVR's component transforms")
{
    // About X by 90: +Y to +Z; then moved.
    const glm::mat4 m = steamVrComponent({0.0f, 0.0f, 0.5f}, {90.0f, 0.0f, 0.0f});
    CHECK(near(glm::vec3(m * glm::vec4(0.0f, 1.0f, 0.0f, 1.0f)), {0.0f, 0.0f, 1.5f}));
    // X first, then Z: +Y to +Z (X), which Z leaves.
    const glm::mat4 n = steamVrComponent({}, {90.0f, 0.0f, 90.0f});
    CHECK(near(glm::vec3(n * glm::vec4(0.0f, 1.0f, 0.0f, 0.0f)), {0.0f, 0.0f, 1.0f}));
    CHECK(near(glm::vec3(n * glm::vec4(1.0f, 0.0f, 0.0f, 0.0f)), {0.0f, 1.0f, 0.0f}));
}

TEST_CASE("Controller models: a glTF in our axes")
{
    // One triangle (OpenXR's +X, +Y), its node a meter forward (-Z).
    const std::string_view gltf = R"({
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "translation": [0, 0, -1]}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "material": 0}]}],
        "materials": [{"pbrMetallicRoughness": {"baseColorFactor": [0.5, 0.25, 1, 1]}}],
        "buffers": [{"byteLength": 44, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAABAAIAAAA="}],
        "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36},
                        {"buffer": 0, "byteOffset": 36, "byteLength": 6}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3",
                       "min": [0, 0, 0], "max": [1, 1, 0]},
                      {"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"}]
    })";
    const auto model =
        loadGltfController(std::span(reinterpret_cast<const uint8_t*>(gltf.data()), gltf.size()));
    REQUIRE(model);
    REQUIRE(model->parts.size() == 1);
    const ControllerPart& p = model->parts[0];
    CHECK(p.indices == std::vector<uint32_t>{0, 1, 2});
    REQUIRE(p.vertices.size() == 3);
    // Forward is our +X; OpenXR's right (+X) our -Y; its up (+Y) our +Z.
    CHECK(near(p.vertices[0].position, {1.0f, 0.0f, 0.0f}));
    CHECK(near(p.vertices[1].position, {1.0f, -1.0f, 0.0f}));
    CHECK(near(p.vertices[2].position, {1.0f, 0.0f, 1.0f}));
    CHECK(p.color == glm::vec4(0.5f, 0.25f, 1.0f, 1.0f));
    CHECK(p.picture == -1);
    // glTF's defaults (no factors given): fully rough and metal.
    CHECK(p.roughness == 1.0f);
    CHECK(p.metallic == 1.0f);
    CHECK(p.surface == -1);

    const std::string_view junk = "not a model";
    CHECK_FALSE(
        loadGltfController(std::span(reinterpret_cast<const uint8_t*>(junk.data()), junk.size())));
}

TEST_CASE("Controller models: a SteamVR render model at its grip")
{
    namespace fs = std::filesystem;
    const fs::path folder = fs::temp_directory_path() / "obelisk_test_rendermodel" / "pad";
    fs::remove_all(folder.parent_path());
    fs::create_directories(folder);
    const auto write = [&](const char* name, std::string_view text)
    { std::ofstream(folder / name, std::ios::binary) << text; };
    write("pad.json", R"({
        "thumbnail": "x.png",
        "components": {
            "body": {"filename": "body.obj"},
            "touch": {"filename": "body.obj", "visibility": {"default": false}},
            "handgrip": {"component_local": {"origin": [0, 0, 0.1], "rotate_xyz": [0, 0, 0]}}
        }
    })");
    write("body.obj", "mtllib body.mtl\nv 0 0 0.1\nv 1 0 0.1\nv 0 1 0.1\nusemtl m\nf 1 2 3\n");
    write("body.mtl", "newmtl m\nKd 0.2 0.4 0.6\nKs 0.5 0.5 0.5\n");
    const auto model = loadSteamVrController(folder);
    fs::remove_all(folder.parent_path());
    REQUIRE(model);
    REQUIRE(model->parts.size() == 1); // the touch part not shown
    const ControllerPart& p = model->parts[0];
    CHECK(p.color == glm::vec4(0.2f, 0.4f, 0.6f, 1.0f));
    // Plastic, as rough as it shines (no map: by its Ks).
    CHECK(p.metallic == 0.0f);
    CHECK(p.roughness == doctest::Approx(0.7f));
    CHECK(p.surface == -1);
    // At the grip: its origin (0.1 back, +Z) taken off.
    CHECK(near(p.vertices[0].position, {0.0f, 0.0f, 0.0f}));
    CHECK(near(p.vertices[1].position, {0.0f, -1.0f, 0.0f}));
    CHECK(near(p.vertices[2].position, {0.0f, 0.0f, 1.0f}));
}

TEST_CASE("Controller models: SteamVR's names for OpenXR's controllers")
{
    CHECK(steamVrModelName("/interaction_profiles/valve/index_controller", 0) ==
          "valve_controller_knu_1_0_left");
    CHECK(steamVrModelName("/interaction_profiles/oculus/touch_controller", 1) ==
          "oculus_quest2_controller_right");
    CHECK(steamVrModelName("/interaction_profiles/khr/simple_controller", 0).empty());
}
