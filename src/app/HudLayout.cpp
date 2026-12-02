#include "HudLayout.hpp"

#include "viewer/core/Log.hpp"
#include "viewer/llsd/Serialization.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace viewer
{

namespace
{

// An array of `n` reals (nothing if it isn't one, or one isn't finite).
template <size_t n>
std::optional<std::array<float, n>> reals(const llsd::Value& value)
{
    const llsd::Array* array = value.get<llsd::Array>();
    if(!array || array->size() != n)
    {
        return std::nullopt;
    }
    std::array<float, n> out{};
    for(size_t i = 0; i < n; i++)
    {
        out[i] = static_cast<float>((*array)[i].asReal());
        if(!std::isfinite(out[i]))
        {
            return std::nullopt;
        }
    }
    return out;
}

} // namespace

llsd::Value HudLayout::toLlsd(const std::unordered_map<Uuid, HudPlace>& places)
{
    // In order, so the file doesn't shuffle from one save to the next.
    std::vector<std::pair<std::string, const HudPlace*>> sorted;
    sorted.reserve(places.size());
    for(const auto& [id, place] : places)
    {
        sorted.emplace_back(id.toString(), &place);
    }
    std::ranges::sort(sorted, {}, &std::pair<std::string, const HudPlace*>::first);
    llsd::Map map;
    for(const auto& [id, place] : sorted)
    {
        const glm::vec3& p = place->position;
        const glm::quat& q = place->rotation;
        llsd::Map entry{
            {"position", llsd::Array{p.x, p.y, p.z}},
            {"rotation", llsd::Array{q.x, q.y, q.z, q.w}},
            {"attachment", static_cast<int32_t>(place->attachment)},
            {"size", place->size},
        };
        if(place->edge != HudEdge::None)
        {
            entry.set("edge", static_cast<int32_t>(place->edge));
        }
        map.set(id, std::move(entry));
    }
    return map;
}

std::unordered_map<Uuid, HudPlace> HudLayout::fromLlsd(const llsd::Value& value)
{
    std::unordered_map<Uuid, HudPlace> places;
    const llsd::Map* map = value.get<llsd::Map>();
    if(!map)
    {
        return places;
    }
    for(const auto& [key, entry] : *map)
    {
        const auto id = Uuid::parse(key);
        const int32_t attachment = entry["attachment"].asInteger();
        if(!id || !entry.isMap() || attachment < static_cast<int32_t>(HudAttachment::Never) ||
           attachment > static_cast<int32_t>(HudAttachment::RightHand))
        {
            continue;
        }
        HudPlace place;
        place.attachment = static_cast<HudAttachment>(attachment);
        if(const auto p = reals<3>(entry["position"]))
        {
            place.position = glm::vec3((*p)[0], (*p)[1], (*p)[2]);
        }
        if(const auto q = reals<4>(entry["rotation"]))
        {
            const glm::quat rotation((*q)[3], (*q)[0], (*q)[1], (*q)[2]);
            if(glm::length(rotation) > 1e-3f)
            {
                place.rotation = glm::normalize(rotation);
            }
        }
        if(entry.has("size"))
        {
            const auto size = static_cast<float>(entry["size"].asReal());
            if(std::isfinite(size) && size > 0.0f)
            {
                place.size = std::clamp(size, kHudSizeMin, kHudSizeMax);
            }
        }
        const int32_t edge = entry["edge"].asInteger();
        if(place.attachment == HudAttachment::MainMenu && edge > 0 &&
           edge <= static_cast<int32_t>(HudEdge::Right))
        {
            place.edge = static_cast<HudEdge>(edge);
        }
        places[*id] = place;
    }
    return places;
}

void HudLayout::open(fs::path file)
{
    file_ = std::move(file);
    places_.clear();
    std::ifstream in(file_, std::ios::binary);
    if(!in)
    {
        return;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // LLSD (as written), or JSON shaped the same (as written by hand).
    auto value = llsd::parse(text);
    if(!value)
    {
        if(auto json = llsd::fromJson(text))
        {
            value = std::move(json);
        }
    }
    if(!value)
    {
        log::warn("HUD layout: {} can't be read ({})", file_.string(), value.error());
        return;
    }
    places_ = fromLlsd(*value);
}

void HudLayout::close()
{
    file_.clear();
    places_.clear();
}

std::optional<HudPlace> HudLayout::get(const Uuid& object) const
{
    const auto it = places_.find(object);
    return it != places_.end() ? std::optional(it->second) : std::nullopt;
}

void HudLayout::set(const Uuid& object, std::optional<HudPlace> place)
{
    if(get(object) == place)
    {
        return;
    }
    if(place)
    {
        places_[object] = *place;
    }
    else
    {
        places_.erase(object);
    }
    save();
}

void HudLayout::save() const
{
    if(file_.empty())
    {
        return;
    }
    std::error_code error;
    fs::create_directories(file_.parent_path(), error);
    const fs::path temporary = fs::path(file_).concat(".new");
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << llsd::toNotation(toLlsd(places_), {.pretty = true, .header = true}) << '\n';
        if(!out)
        {
            log::warn("HUD layout: writing {} failed", temporary.string());
            return;
        }
    }
    fs::rename(temporary, file_, error);
    if(error)
    {
        log::warn("HUD layout: {} can't be replaced ({})", file_.string(), error.message());
    }
}

} // namespace viewer
