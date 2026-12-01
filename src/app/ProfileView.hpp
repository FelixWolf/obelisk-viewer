#pragma once

// A resident's profile, as a page shows it (AvatarProfiles' answer): their
// picture, names, account and badge, when they were born and how long ago
// (only the day and month to others, if they hide their age) and partner
// over tabs: About, Groups, Picks (each with its picture, place and
// description, and Teleport) and First Life. Bound into any page's data
// model as "profile" and "profileTab" (profile.rcss styles it): the main
// menu's Profile tab shows ours, ProfilePage someone else's.

#include "AvatarNames.hpp"
#include "AvatarProfiles.hpp"
#include "TextLinks.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <chrono>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace viewer
{

class ProfileView
{
public:
    // Registers "profile" in a model (before its document is loaded; after
    // bindTextLinks); then the model's handle.
    void bind(Rml::DataModelConstructor& model);
    void setHandle(Rml::DataModelHandle handle) { model_ = handle; }
    // Residents' names for links to them in what's written.
    void setAgentLabels(AgentLabels labels) { agentLabels_ = std::move(labels); }

    // Names (null until known; asking queues them).
    using Names = std::function<const AvatarName*(const Uuid&)>;
    // Whose profile to show (null: nobody); someone else's starts on About.
    void show(const Uuid& who);
    const Uuid& shown() const { return who_; }
    // Once a frame while shown: `self`, it's ours (our age shown whole).
    void update(const AvatarProfiles& profiles, const Names& names, bool self,
                std::chrono::sys_days today);

    struct Group
    {
        Rml::String name;
        Rml::String image; // asset://..., empty: none
        bool operator==(const Group&) const = default;
    };
    struct Pick
    {
        Rml::String name;
        Rml::String image; // asset://..., empty: none (or not here yet)
        Rml::String location;
        TextSpans description;
        bool loaded = false; // its details came
        bool operator==(const Pick&) const = default;
    };
    struct Card
    {
        Rml::String state; // "loading", "ready", "failed"
        Rml::String name;  // display name
        Rml::String username;
        Rml::String picture; // asset://..., empty: none
        Rml::String account; // "Resident · Payment info used"
        Rml::String badge;   // "Lifetime", ... ; empty: none
        Rml::String born;    // "June 23, 2003"
        Rml::String age;     // "12 years 3 months"; empty: hidden
        Rml::String partner; // a name, empty: none
        TextSpans about;
        Rml::String firstLifePicture;
        TextSpans firstLifeAbout;
        std::vector<Group> groups;
        std::vector<Pick> picks;
        bool operator==(const Card&) const = default;
    };
    const Card& card() const { return card_; }
    // A pick's Teleport was pressed: where to (meters on the grid), once.
    std::optional<glm::dvec3> takeTeleport() { return std::exchange(teleport_, std::nullopt); }

private:
    void setTab(const Rml::String& tab);

    Rml::DataModelHandle model_;
    AgentLabels agentLabels_;
    Uuid who_;
    Card card_;
    Rml::String tab_ = "about";          // about, groups, picks, firstlife
    std::vector<glm::dvec3> pickPlaces_; // the picks', as listed
    std::optional<glm::dvec3> teleport_;
};

} // namespace viewer
