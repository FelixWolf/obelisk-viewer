#pragma once

// The main menu's Explore, Search (Search on the page): what to look for
// and among what (places, events, groups), the results (more as wanted),
// and one in full: Teleport and Show on map for a place or an event, Join
// for a group anyone may join (asked first when it costs, Confirm counting
// only a moment later, as Pay's). What it asks of the app is taken.

#include "Search.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <glm/glm.hpp>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace viewer
{

class SearchView
{
public:
    static constexpr double kArmSeconds = 0.75;

    void bind(Rml::DataModelConstructor& model);
    void setHandle(Rml::DataModelHandle handle) { model_ = handle; }
    void setSearch(Search* search) { search_ = search; }

    // Once a frame while shown: the maturity looked among ("g", "gm",
    // "gma"), whether we're in the world, and the time.
    void update(const std::string& maturity, bool inWorld, double now);

    std::optional<glm::dvec3> takeTeleport() { return std::exchange(teleport_, std::nullopt); }
    std::optional<glm::dvec3> takeShowOnMap() { return std::exchange(showOnMap_, std::nullopt); }
    struct Join
    {
        Uuid group;
        int32_t fee = 0;
    };
    std::optional<Join> takeJoin() { return std::exchange(join_, std::nullopt); }
    // What joining came to (JoinGroupReply), to say.
    void joined(const Uuid& group, bool success);

    struct Row
    {
        Rml::String name;
        Rml::String detail;
        bool operator==(const Row&) const = default;
    };

private:
    void find();

    Search* search_ = nullptr;
    Rml::DataModelHandle model_;
    std::string maturity_ = "g";
    double now_ = 0.0;
    uint64_t shownVersion_ = ~0ull;
    std::optional<glm::dvec3> teleport_;
    std::optional<glm::dvec3> showOnMap_;
    std::optional<Join> join_;
    std::optional<double> joinAskedAt_;
    Uuid joining_; // sent, its answer to come

    // The model's.
    Rml::String kind_ = "places";
    Rml::String query_;
    std::vector<Row> rows_;
    bool busy_ = false;
    bool more_ = false;
    Rml::String problem_;
    int chosen_ = -1;
    bool detailShown_ = false; // its details are here
    Rml::String detailName_;
    Rml::String detailText_;
    std::vector<Rml::String> facts_;
    Rml::String picture_;
    bool hasPlace_ = false;
    bool canJoin_ = false;
    bool joinAsked_ = false;
    bool joinArmed_ = false;
    Rml::String joinLine_;
    Rml::String joinNote_;
    bool inWorld_ = false;
};

} // namespace viewer
