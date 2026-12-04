#pragma once

#include <filesystem>
#include <optional>
#include <string_view>

namespace viewer::xr
{

// Whether SteamVR is installed and has a headset to use. Asks SteamVR's
// client library (as OpenVR's VR_IsHmdPresent), which doesn't start SteamVR;
// making an OpenXR instance to ask would.
bool steamVrHeadsetPresent();

// The folder of SteamVR's render model `name` (its JSON, OBJ and picture
// files), in its install: its own, or one of its drivers'. Nothing if
// SteamVR isn't installed or has no such model.
std::optional<std::filesystem::path> steamVrRenderModel(std::string_view name);

} // namespace viewer::xr
