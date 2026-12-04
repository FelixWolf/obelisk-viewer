#pragma once

// A stand-in for a VR controller, drawn where it is while the avatar's
// arms aren't following the controllers (vr.arms "animated": a feral
// avatar's, say): a handle along the controller's aim, a dome at its tip
// and a ring round it, as made here (OpenXR runtimes don't all give their
// controllers' models). In the controller's axes: +X along its aim, +Z up,
// meters, its grip at the origin.

#include "viewer/render/Mesh.hpp"

#include <cstdint>
#include <vector>

namespace viewer
{

struct ControllerModel
{
    std::vector<render::ObjectVertex> vertices;
    std::vector<uint32_t> indices;
};

ControllerModel makeControllerModel();

} // namespace viewer
