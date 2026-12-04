#include "viewer/image/Resize.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace viewer::image
{

namespace
{

// One axis's weights: for each new position, the old ones it takes from
// and how much of each.
struct Tap
{
    uint32_t from = 0;
    float weight = 0.0f;
};
struct Span
{
    uint32_t first = 0; // into the taps
    uint32_t count = 0;
};

void axis(uint32_t from, uint32_t to, std::vector<Span>& spans, std::vector<Tap>& taps)
{
    spans.assign(to, {});
    taps.clear();
    const double scale = static_cast<double>(from) / static_cast<double>(to);
    for(uint32_t i = 0; i < to; i++)
    {
        spans[i].first = static_cast<uint32_t>(taps.size());
        if(scale > 1.0)
        {
            // Smaller: the old pixels the new one covers, by how much.
            const double start = static_cast<double>(i) * scale;
            const double end = start + scale;
            auto j = static_cast<uint32_t>(start);
            for(; j < from && static_cast<double>(j) < end; j++)
            {
                const double covered = std::min(end, static_cast<double>(j + 1)) -
                                       std::max(start, static_cast<double>(j));
                if(covered > 0.0)
                {
                    taps.push_back({j, static_cast<float>(covered / scale)});
                }
            }
        }
        else
        {
            // Bigger (or the same): between the two nearest.
            const double at = std::clamp((static_cast<double>(i) + 0.5) * scale - 0.5, 0.0,
                                         static_cast<double>(from - 1));
            const auto j = static_cast<uint32_t>(at);
            const auto t = static_cast<float>(at - static_cast<double>(j));
            taps.push_back({j, 1.0f - t});
            if(j + 1 < from && t > 0.0f)
            {
                taps.push_back({j + 1, t});
            }
        }
        spans[i].count = static_cast<uint32_t>(taps.size()) - spans[i].first;
    }
}

} // namespace

MipLevel resized(const MipLevel& rgba, uint32_t width, uint32_t height)
{
    MipLevel out;
    if(rgba.width == 0 || rgba.height == 0 || width == 0 || height == 0)
    {
        return out;
    }
    if(rgba.width == width && rgba.height == height)
    {
        return rgba;
    }
    std::vector<Span> xSpans;
    std::vector<Tap> xTaps;
    std::vector<Span> ySpans;
    std::vector<Tap> yTaps;
    axis(rgba.width, width, xSpans, xTaps);
    axis(rgba.height, height, ySpans, yTaps);

    // Across first (each old row to the new width), then down.
    std::vector<float> rows(static_cast<size_t>(width) * rgba.height * 4);
    for(uint32_t y = 0; y < rgba.height; y++)
    {
        const uint8_t* row = rgba.pixels.data() + static_cast<size_t>(y) * rgba.width * 4;
        float* into = rows.data() + static_cast<size_t>(y) * width * 4;
        for(uint32_t x = 0; x < width; x++)
        {
            float sum[4] = {};
            const Span s = xSpans[x];
            for(uint32_t k = 0; k < s.count; k++)
            {
                const Tap& t = xTaps[s.first + k];
                for(int c = 0; c < 4; c++)
                {
                    sum[c] +=
                        t.weight * static_cast<float>(row[t.from * 4 + static_cast<uint32_t>(c)]);
                }
            }
            for(int c = 0; c < 4; c++)
            {
                into[x * 4 + static_cast<uint32_t>(c)] = sum[c];
            }
        }
    }
    out.width = width;
    out.height = height;
    out.pixels.resize(static_cast<size_t>(width) * height * 4);
    for(uint32_t y = 0; y < height; y++)
    {
        const Span s = ySpans[y];
        uint8_t* into = out.pixels.data() + static_cast<size_t>(y) * width * 4;
        for(uint32_t x = 0; x < width * 4; x++)
        {
            float sum = 0.0f;
            for(uint32_t k = 0; k < s.count; k++)
            {
                const Tap& t = yTaps[s.first + k];
                sum += t.weight * rows[static_cast<size_t>(t.from) * width * 4 + x];
            }
            into[x] = static_cast<uint8_t>(std::clamp(std::lround(sum), 0l, 255l));
        }
    }
    return out;
}

uint32_t nearestPowerOfTwo(uint32_t side, uint32_t least, uint32_t most)
{
    uint32_t best = least;
    double bestDistance = 1e30;
    for(uint32_t p = least; p <= most && p != 0; p *= 2)
    {
        const double distance = std::abs(std::log2(static_cast<double>(std::max(side, 1u))) -
                                         std::log2(static_cast<double>(p)));
        if(distance < bestDistance)
        {
            best = p;
            bestDistance = distance;
        }
    }
    return best;
}

} // namespace viewer::image
