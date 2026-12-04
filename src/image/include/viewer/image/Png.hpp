#pragma once

#include "viewer/image/TextureData.hpp"

#include <filesystem>

namespace viewer::image
{

// Writes RGBA8 pixels as a PNG (compressed), with their alpha or (`alpha`
// false) without: RGB. Returns false on I/O failure.
bool writePng(const std::filesystem::path& path, const MipLevel& rgba, bool alpha = true);

} // namespace viewer::image
