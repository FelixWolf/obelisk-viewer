#include "WorldMap.hpp"

#include "RegionMap.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>

namespace viewer
{

namespace
{

// The map server's coarsest level.
constexpr int kTopLevel = 8;
// Names are asked for in chunks this many regions each way, once regions
// are drawn this big; written once they're this big.
constexpr uint32_t kNameChunk = 16;
constexpr float kNamesAsked = 24.0f;
constexpr float kNamesShown = 48.0f;
// Pictures kept besides those in view, the least lately seen let go of.
constexpr size_t kKept = 256;

} // namespace

void MapView::setRegionPixels(float pixels)
{
    regionPixels_ = std::clamp(pixels, kFarthest, kNearest);
}

void MapView::zoom(float factor, glm::vec2 pixel)
{
    const glm::dvec2 under = globalAt(pixel);
    setRegionPixels(regionPixels_ * factor);
    // What was under the pixel back under it.
    const glm::vec2 now = pixelOf(under);
    pan(pixel - now);
}

void MapView::pan(glm::vec2 pixels)
{
    const double metersPerPixel = kRegionWidth / static_cast<double>(regionPixels_);
    centre_.x -= static_cast<double>(pixels.x) * metersPerPixel;
    centre_.y += static_cast<double>(pixels.y) * metersPerPixel;
    centre_ = glm::max(centre_, glm::dvec2(0.0));
}

glm::dvec2 MapView::globalAt(glm::vec2 pixel) const
{
    const double metersPerPixel = kRegionWidth / static_cast<double>(regionPixels_);
    const glm::dvec2 offset = glm::dvec2(pixel - viewport_ * 0.5f) * metersPerPixel;
    return {centre_.x + offset.x, centre_.y - offset.y};
}

glm::vec2 MapView::pixelOf(glm::dvec2 global) const
{
    const double pixelsPerMeter = static_cast<double>(regionPixels_) / kRegionWidth;
    const glm::dvec2 offset = (global - centre_) * pixelsPerMeter;
    return viewport_ * 0.5f +
           glm::vec2(static_cast<float>(offset.x), static_cast<float>(-offset.y));
}

int MapView::level() const
{
    // Tiles of 2^(level-1) regions drawn at least 256 pixels across.
    int level = 1;
    while(level < kTopLevel && regionPixels_ * static_cast<float>(1 << (level - 1)) < 256.0f)
    {
        level++;
    }
    return level;
}

MapView::Range MapView::visible() const
{
    const glm::dvec2 northWest = globalAt(glm::vec2(0.0f));
    const glm::dvec2 southEast = globalAt(viewport_);
    const auto region = [](double meters)
    { return static_cast<uint32_t>(std::max(0.0, std::floor(meters / kRegionWidth))); };
    return {region(northWest.x), region(southEast.y), region(southEast.x), region(northWest.y)};
}

WorldMap::WorldMap(net::HttpClient& http, JobSystem& jobs, gui::Gui& gui)
    : http_(http), jobs_(jobs), gui_(gui), group_(std::make_unique<net::HttpRequestGroup>(http))
{
}

WorldMap::~WorldMap()
{
    group_.reset(); // no answers after this
    forgetAll();
}

void WorldMap::setServer(std::string url)
{
    if(url == server_)
    {
        return;
    }
    server_ = std::move(url);
    generation_++;
    for(auto& [k, entry] : entries_)
    {
        if(entry.picture == Picture::Coming || entry.picture == Picture::Failed)
        {
            entry.picture = Picture::None;
        }
    }
    version_++;
}

void WorldMap::clear()
{
    forgetAll();
    entries_.clear();
    names_.clear();
    askedChunks_.clear();
    requests_.clear();
    server_.clear();
    generation_++;
    version_++;
}

void WorldMap::forgetAll()
{
    for(auto& [k, entry] : entries_)
    {
        if(entry.picture == Picture::Here)
        {
            gui_.removeImage(entry.imageName);
        }
        entry.picture = Picture::None;
        entry.imageName.clear();
    }
}

void WorldMap::forgetUnused()
{
    std::vector<std::pair<uint64_t, uint64_t>> here; // (used in, key)
    for(const auto& [k, entry] : entries_)
    {
        if(entry.picture == Picture::Here && entry.usedIn != updates_)
        {
            here.emplace_back(entry.usedIn, k);
        }
    }
    if(here.size() <= kKept)
    {
        return;
    }
    std::ranges::sort(here);
    for(size_t i = 0; i + kKept < here.size(); i++)
    {
        Entry& entry = entries_[here[i].second];
        gui_.removeImage(entry.imageName);
        entry.imageName.clear();
        entry.picture = Picture::None;
    }
}

void WorldMap::fetch(uint64_t k, int level, uint32_t x, uint32_t y, Entry& entry)
{
    if(entry.picture != Picture::None || server_.empty())
    {
        return;
    }
    entry.picture = Picture::Coming;
    net::HttpRequest request;
    request.url = mapTileUrl(server_, x, y, level);
    auto arrived = arrived_;
    JobSystem* jobs = &jobs_;
    const uint64_t generation = generation_;
    group_->send(std::move(request),
                 [arrived, jobs, generation, k](net::HttpResponse&& response)
                 {
                     if(!response.ok())
                     {
                         arrived->push({generation, k, std::nullopt});
                         return;
                     }
                     jobs->submit([arrived, generation, k, body = std::move(response.body)]
                                  { arrived->push({generation, k, gui::decodeImage(body)}); });
                 });
}

void WorldMap::update()
{
    updates_++;
    const int level = view_.level();
    const uint32_t span = 1u << (level - 1);
    const MapView::Range in = view_.visible();
    // The tiles in view at this level, and the coarser one under each.
    for(uint32_t y = in.minY / span * span; y <= in.maxY; y += span)
    {
        for(uint32_t x = in.minX / span * span; x <= in.maxX; x += span)
        {
            const uint64_t k = key(level, x, y);
            Entry& entry = entries_[k];
            entry.usedIn = updates_;
            fetch(k, level, x, y, entry);
            if(level < kTopLevel)
            {
                const uint32_t up = span * 2;
                const uint64_t parent = key(level + 1, x / up * up, y / up * up);
                Entry& under = entries_[parent];
                under.usedIn = updates_;
                fetch(parent, level + 1, x / up * up, y / up * up, under);
            }
        }
    }
    // Names, once regions are big enough, a chunk at a time.
    if(view_.regionPixels() >= kNamesAsked)
    {
        for(uint32_t cy = in.minY / kNameChunk; cy <= in.maxY / kNameChunk; cy++)
        {
            for(uint32_t cx = in.minX / kNameChunk; cx <= in.maxX / kNameChunk; cx++)
            {
                if(askedChunks_.insert(key(0, cx, cy)).second)
                {
                    requests_.push_back({cx * kNameChunk, cy * kNameChunk,
                                         cx * kNameChunk + kNameChunk - 1,
                                         cy * kNameChunk + kNameChunk - 1});
                }
            }
        }
    }

    std::vector<Arrived> arrived;
    arrived_->drain(arrived);
    for(Arrived& a : arrived)
    {
        const auto found = entries_.find(a.key);
        if(a.generation != generation_ || found == entries_.end() ||
           found->second.picture != Picture::Coming)
        {
            continue;
        }
        Entry& entry = found->second;
        if(!a.pixels)
        {
            entry.picture = Picture::Failed;
        }
        else
        {
            entry.imageName = std::format("worldmap-{}-{}-{}", a.key >> 48,
                                          (a.key >> 24) & 0xFFFFFFu, a.key & 0xFFFFFFu);
            gui_.setImage(entry.imageName, std::move(*a.pixels));
            entry.picture = Picture::Here;
        }
        version_++;
    }
    forgetUnused();
}

namespace
{

bool sameName(std::string_view a, std::string_view b)
{
    return a.size() == b.size() &&
           std::ranges::equal(a, b,
                              [](char x, char y)
                              {
                                  return std::tolower(static_cast<unsigned char>(x)) ==
                                         std::tolower(static_cast<unsigned char>(y));
                              });
}

} // namespace

void WorldMap::choose(std::optional<glm::dvec2> global, std::optional<double> height)
{
    if(chosen_ != global || chosenHeight_ != height)
    {
        chosen_ = global;
        chosenHeight_ = global ? height : std::nullopt;
        version_++;
    }
    // Its region's name, if it's not been asked for.
    if(global && global->x >= 0.0 && global->y >= 0.0)
    {
        const auto cx = static_cast<uint32_t>(global->x / MapView::kRegionWidth) / kNameChunk;
        const auto cy = static_cast<uint32_t>(global->y / MapView::kRegionWidth) / kNameChunk;
        if(askedChunks_.insert(key(0, cx, cy)).second)
        {
            requests_.push_back({cx * kNameChunk, cy * kNameChunk, cx * kNameChunk + kNameChunk - 1,
                                 cy * kNameChunk + kNameChunk - 1});
        }
    }
}

void WorldMap::lookFor(std::string name, std::optional<glm::dvec3> at)
{
    lookingFor_ = std::move(name);
    lookingAt_ = at;
    notFound_ = false;
    version_++;
}

void WorldMap::mapBlocks(std::span<const Block> blocks)
{
    for(const Block& block : blocks)
    {
        if(block.x == 0 && block.y == 0)
        {
            // A name search's "no such region".
            if(!lookingFor_.empty())
            {
                notFound_ = true;
                version_++;
            }
            continue;
        }
        if(!lookingFor_.empty() && sameName(block.name, lookingFor_))
        {
            // Found: there, its middle (or the place in it) chosen.
            const glm::dvec2 corner(static_cast<double>(block.x) * MapView::kRegionWidth,
                                    static_cast<double>(block.y) * MapView::kRegionWidth);
            const glm::dvec2 spot = corner + (lookingAt_ ? glm::dvec2(*lookingAt_)
                                                         : glm::dvec2(MapView::kRegionWidth * 0.5));
            view_.centreOn(spot);
            view_.setRegionPixels(std::max(view_.regionPixels(), 128.0f));
            chosen_ = spot;
            chosenHeight_ = lookingAt_ ? std::optional(lookingAt_->z) : std::nullopt;
            lookingAt_.reset();
            lookingFor_.clear();
            notFound_ = false;
            version_++;
        }
        std::string& name = names_[key(0, block.x, block.y)];
        if(name != block.name)
        {
            name = block.name;
            version_++;
        }
    }
}

std::optional<std::string> WorldMap::regionName(uint32_t x, uint32_t y) const
{
    const auto found = names_.find(key(0, x, y));
    if(found == names_.end() || found->second.empty())
    {
        return std::nullopt;
    }
    return found->second;
}

std::vector<WorldMap::Tile> WorldMap::tiles() const
{
    std::vector<Tile> out;
    const int level = view_.level();
    const MapView::Range in = view_.visible();
    auto add = [&](int at, uint32_t x, uint32_t y)
    {
        const auto found = entries_.find(key(at, x, y));
        if(found == entries_.end() || found->second.picture != Picture::Here)
        {
            return false;
        }
        const uint32_t span = 1u << (at - 1);
        // Its north-west corner: the top of the region row above its span.
        const glm::dvec2 corner(static_cast<double>(x) * MapView::kRegionWidth,
                                static_cast<double>(y + span) * MapView::kRegionWidth);
        out.push_back({"image://" + found->second.imageName, view_.pixelOf(corner),
                       view_.regionPixels() * static_cast<float>(span)});
        return true;
    };
    const uint32_t span = 1u << (level - 1);
    // The coarser ones first, where this level's isn't here yet.
    if(level < kTopLevel)
    {
        const uint32_t up = span * 2;
        std::set<uint64_t> drawn;
        for(uint32_t y = in.minY / span * span; y <= in.maxY; y += span)
        {
            for(uint32_t x = in.minX / span * span; x <= in.maxX; x += span)
            {
                const auto own = entries_.find(key(level, x, y));
                const bool here = own != entries_.end() && own->second.picture == Picture::Here;
                const uint64_t parent = key(level + 1, x / up * up, y / up * up);
                if(!here && drawn.insert(parent).second)
                {
                    add(level + 1, x / up * up, y / up * up);
                }
            }
        }
    }
    for(uint32_t y = in.minY / span * span; y <= in.maxY; y += span)
    {
        for(uint32_t x = in.minX / span * span; x <= in.maxX; x += span)
        {
            add(level, x, y);
        }
    }
    return out;
}

std::vector<WorldMap::Label> WorldMap::labels() const
{
    std::vector<Label> out;
    if(view_.regionPixels() < kNamesShown)
    {
        return out;
    }
    const MapView::Range in = view_.visible();
    for(uint32_t y = in.minY; y <= in.maxY; y++)
    {
        for(uint32_t x = in.minX; x <= in.maxX; x++)
        {
            if(const auto name = regionName(x, y))
            {
                const glm::dvec2 corner(static_cast<double>(x) * MapView::kRegionWidth,
                                        static_cast<double>(y + 1) * MapView::kRegionWidth);
                out.push_back({*name, view_.pixelOf(corner)});
            }
        }
    }
    return out;
}

} // namespace viewer
