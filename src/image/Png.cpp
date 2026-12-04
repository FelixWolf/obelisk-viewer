#include "viewer/image/Png.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <span>
#include <string_view>
#include <vector>

#include <zlib.h>

namespace viewer::image
{

namespace
{

uint32_t crc32(std::span<const uint8_t> data, uint32_t crc = 0)
{
    static const auto table = []
    {
        std::array<uint32_t, 256> t{};
        for(uint32_t i = 0; i < 256; i++)
        {
            uint32_t c = i;
            for(int k = 0; k < 8; k++)
            {
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            t[i] = c;
        }
        return t;
    }();
    crc = ~crc;
    for(const uint8_t b : data)
    {
        crc = table[(crc ^ b) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

void putBig32(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void writeChunk(std::ofstream& out, std::string_view type, const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> chunk;
    putBig32(chunk, static_cast<uint32_t>(data.size()));
    chunk.insert(chunk.end(), type.begin(), type.end());
    chunk.insert(chunk.end(), data.begin(), data.end());
    putBig32(chunk, crc32(std::span(chunk).subspan(4)));
    out.write(reinterpret_cast<const char*>(chunk.data()),
              static_cast<std::streamsize>(chunk.size()));
}

} // namespace

bool writePng(const std::filesystem::path& path, const MipLevel& rgba, bool alpha)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if(!out)
    {
        return false;
    }
    constexpr uint8_t kSignature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    out.write(reinterpret_cast<const char*>(kSignature), sizeof(kSignature));

    const uint32_t channels = alpha ? 4 : 3;
    std::vector<uint8_t> header;
    putBig32(header, rgba.width);
    putBig32(header, rgba.height);
    // 8-bit RGBA or RGB, no interlace.
    header.insert(header.end(), {8, static_cast<uint8_t>(alpha ? 6 : 2), 0, 0, 0});
    writeChunk(out, "IHDR", header);

    // Scanlines, each filtered as whichever of PNG's filters leaves the
    // smallest values (the usual guess at what deflates best).
    const size_t rowBytes = static_cast<size_t>(rgba.width) * channels;
    std::vector<uint8_t> raw((rowBytes + 1) * rgba.height);
    std::vector<uint8_t> row(rowBytes);
    std::vector<uint8_t> previous(rowBytes, 0);
    std::array<std::vector<uint8_t>, 5> tries;
    for(auto& t : tries)
    {
        t.resize(rowBytes);
    }
    auto paeth = [](int a, int b, int c)
    {
        const int p = a + b - c;
        const int pa = std::abs(p - a);
        const int pb = std::abs(p - b);
        const int pc = std::abs(p - c);
        return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
    };
    for(uint32_t y = 0; y < rgba.height; y++)
    {
        const uint8_t* source = rgba.pixels.data() + static_cast<size_t>(y) * rgba.width * 4;
        for(uint32_t x = 0; x < rgba.width; x++)
        {
            for(uint32_t c = 0; c < channels; c++)
            {
                row[x * channels + c] = source[x * 4 + c];
            }
        }
        size_t best = 0;
        uint64_t bestSum = UINT64_MAX;
        for(size_t f = 0; f < tries.size(); f++)
        {
            uint64_t sum = 0;
            for(size_t i = 0; i < rowBytes; i++)
            {
                const int a = i >= channels ? row[i - channels] : 0;
                const int b = previous[i];
                const int c = i >= channels ? previous[i - channels] : 0;
                int predicted = 0;
                switch(f)
                {
                case 1:
                    predicted = a;
                    break;
                case 2:
                    predicted = b;
                    break;
                case 3:
                    predicted = (a + b) / 2;
                    break;
                case 4:
                    predicted = paeth(a, b, c);
                    break;
                default:
                    break;
                }
                const auto v = static_cast<uint8_t>(row[i] - predicted);
                tries[f][i] = v;
                sum += static_cast<uint64_t>(v < 128 ? v : 256 - v);
            }
            if(sum < bestSum)
            {
                bestSum = sum;
                best = f;
            }
        }
        uint8_t* into = raw.data() + static_cast<size_t>(y) * (rowBytes + 1);
        into[0] = static_cast<uint8_t>(best);
        std::copy(tries[best].begin(), tries[best].end(), into + 1);
        std::swap(previous, row);
    }

    uLongf size = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> packed(size);
    if(compress2(packed.data(), &size, raw.data(), static_cast<uLong>(raw.size()), 6) != Z_OK)
    {
        return false;
    }
    packed.resize(size);
    writeChunk(out, "IDAT", packed);
    writeChunk(out, "IEND", {});
    return static_cast<bool>(out);
}

} // namespace viewer::image
