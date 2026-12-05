#pragma once

// Real controllers' models, drawn where the controllers are while the
// avatar's arms don't follow them (vr.arms "animated"):
// - the runtime's own (OpenXR's XR_MSFT_controller_model, Windows Mixed
//   Reality's; XR_FB_render_model, Meta's): glTF, read with tinygltf;
// - SteamVR's (its OpenXR runtime gives none): the render model it keeps
//   for the controller in use (by OpenXR's interaction profile), its parts
//   as OBJ files placed as its JSON says, from SteamVR's own install.
// Each is put in the controller's grip's space, in our axes (+X along the
// controller, +Y left, +Z up, meters), as its parts: geometry, a color, and
// the picture on it. Read on the workers; made into meshes by the app.

#include "viewer/gui/Gui.hpp"
#include "viewer/render/Mesh.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace viewer
{

struct ControllerPart
{
    std::vector<render::ObjectVertex> vertices;
    std::vector<uint32_t> indices;
    glm::vec4 color{1.0f}; // times the picture's
    int picture = -1;      // of LoadedController::pictures; -1: none
    // Its surface (PBR, as glTF's): how rough and how metal, times its
    // surface map's (G rough, B metal; R 1), if it has one.
    float roughness = 0.7f;
    float metallic = 0.0f;
    int surface = -1; // of LoadedController::surfaces; -1: none
};
struct LoadedController
{
    std::vector<ControllerPart> parts;
    std::vector<gui::Pixels> pictures; // colors (sRGB)
    std::vector<gui::Pixels> surfaces; // surface maps (linear)
};

// A glTF model (binary .glb or JSON), in OpenXR's axes (+X right, +Y up,
// -Z forward) at the grip, as the runtimes give them. Nothing if it can't
// be read or has nothing in it.
std::optional<LoadedController> loadGltfController(std::span<const uint8_t> file);

// SteamVR's render model in `folder` (its JSON beside its OBJ, MTL and
// picture files): the parts shown by default (each OBJ already in the
// model's space; a component's component_local is only where it pivots
// when it moves), put in its grip's space (its "openxr_grip" component,
// else "handgrip").
std::optional<LoadedController> loadSteamVrController(const std::filesystem::path& folder);

// The SteamVR render model's name for an OpenXR interaction profile and a
// hand (0 left, 1 right); empty: none known.
std::string steamVrModelName(std::string_view profile, int hand);

// An OBJ file's triangles (its polygons fanned), each group of them by the
// material it uses (usemtl), in the file's own axes; UVs with their V
// flipped (OBJ's start at the bottom).
struct ObjGroup
{
    std::string material;
    std::vector<render::ObjectVertex> vertices;
    std::vector<uint32_t> indices;
};
std::vector<ObjGroup> parseObj(std::string_view text);

// A transform from a SteamVR render model's component_local: its origin,
// and rotate_xyz (degrees, about X, then Y, then Z).
glm::mat4 steamVrComponent(const glm::vec3& origin, const glm::vec3& degrees);

} // namespace viewer
