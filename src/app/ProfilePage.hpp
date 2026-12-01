#pragma once

// Someone else's profile (ProfileView: its tabs, a pick's Teleport) on a
// page of its own, with what can be done: a message, a teleport offered,
// friendship offered; and Close.
// Over the window's left on the desktop; in first person and in a headset,
// on a panel of its own (VrControls' profile: ahead and to the left,
// moving with the avatar), pointed at as the main menu is. Ours is the main
// menu's Profile tab instead.

#include "People.hpp"
#include "PeopleView.hpp"
#include "ProfileView.hpp"

#include "viewer/gui/Gui.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <glm/glm.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <utility>

namespace viewer
{

class ProfilePage
{
public:
    static constexpr glm::ivec2 kSize{620, 780};
    static constexpr float kMetersPerPixel = 0.0006f; // about 37 cm across

    // Null if the page can't be made.
    static std::unique_ptr<ProfilePage> create(gui::Gui& gui);

    // Shows `who`'s profile (opened), or none.
    void open(const Uuid& who);
    void close();
    bool isOpen() const { return open_; }
    const Uuid& who() const { return view_.shown(); }

    struct Status
    {
        const AvatarProfiles* profiles = nullptr;
        ProfileView::Names names;
        const Friends* friends = nullptr;
        bool inWorld = false;   // teleports can be offered
        bool pointHint = false; // first person on the desktop: hold Tab to point
        std::chrono::sys_days today{};
    };
    // Once a frame while open, before render().
    void update(const Status& status);
    void render(SDL_GPUCommandBuffer* commands) { surface_->render(commands); }
    void reload() { surface_->reload(); }
    gui::Surface& surface() { return *surface_; }

    // What was pressed (once): Message, OfferTeleport or OfferFriendship,
    // about who's shown.
    std::optional<PeopleView::Action> takeAction() { return std::exchange(action_, std::nullopt); }
    // A pick's Teleport: where to (meters on the grid), once.
    std::optional<glm::dvec3> takeTeleport() { return view_.takeTeleport(); }
    // A link clicked in what they wrote (TextLinks), once.
    std::optional<std::string> takeLink() { return std::exchange(link_, std::nullopt); }
    // Residents' names for links to them.
    void setAgentLabels(AgentLabels labels) { view_.setAgentLabels(std::move(labels)); }

private:
    explicit ProfilePage(gui::Gui& gui) : gui_(gui) {}
    bool setUp();
    void act(PeopleView::Action::Kind kind);
    template <typename T>
    void set(const char* variable, T& field, T value)
    {
        if(field != value)
        {
            field = std::move(value);
            model_.DirtyVariable(variable);
        }
    }

    gui::Gui& gui_;
    std::unique_ptr<gui::Surface> surface_;
    Rml::DataModelHandle model_;
    ProfileView view_;
    bool open_ = false;
    std::optional<PeopleView::Action> action_;
    std::optional<std::string> link_;
    bool isFriend_ = false;
    bool online_ = false; // a friend we see online
    bool inWorld_ = false;
    bool pointHint_ = false;
    bool offered_ = false; // friendship offered from here (until it's another's)
};

} // namespace viewer
