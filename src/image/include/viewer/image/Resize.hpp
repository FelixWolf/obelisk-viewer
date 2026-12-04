#pragma once

#include "viewer/image/TextureData.hpp"

#include <cstdint>

namespace viewer::image
{

// RGBA8 pixels at another size: each new pixel the average of the old
// ones it covers (made smaller), or blended between its nearest (made
// bigger), each way on its own.
MipLevel resized(const MipLevel& rgba, uint32_t width, uint32_t height);

// The power of two nearest `side` (as a ratio: 1400 is nearer 1024 than
// 2048), within `least` and `most`.
uint32_t nearestPowerOfTwo(uint32_t side, uint32_t least, uint32_t most);

} // namespace viewer::image
