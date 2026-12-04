#pragma once

#include "viewer/image/TextureData.hpp"

#include <cstdint>
#include <vector>

namespace viewer::image
{

// An image as Second Life takes a texture: a JPEG 2000 codestream (.j2c),
// its color only (alpha dropped), lossy, in a few quality layers so it
// loads coarse first. Its sides should be powers of two (at most 2048) as
// the grid wants. Empty if it can't be encoded.
std::vector<uint8_t> encodeJ2c(const MipLevel& rgba);

} // namespace viewer::image
