#pragma once

// The main menu's Explore, Map (WorldMap on the page): its tiles and
// region names placed in the map's box, us and the spot chosen on it;
// dragged to pan, the wheel (a stick, in VR) and its keys to zoom, a click
// to choose a spot, and a region's name to look for. What it asks of the
// app (a teleport, a name to look up) is taken from it.

#include "WorldMap.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <glm/glm.hpp>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Rml
{
class ElementDocument;
}

namespace viewer
{

class WorldMapView
{
public:
    // Registers its values and events in the menu's model (before its
    // document is loaded); then the model's handle.
    void bind(Rml::DataModelConstructor& model);
    void setHandle(Rml::DataModelHandle handle) { model_ = handle; }
    void setMap(WorldMap* map) { map_ = map; }

    // Once a frame while shown: the map's box's size (from the document),
    // where we are (globally; nothing: not in the world), whether we can
    // teleport.
    void update(Rml::ElementDocument* document, std::optional<glm::dvec3> here, bool inWorld);

    // A spot shown and chosen (Search's Show on map).
    void showSpot(glm::dvec2 global);
    // Where to teleport (globally), once.
    std::optional<glm::dvec3> takeTeleport() { return std::exchange(teleport_, std::nullopt); }
    // A region's name to look up (MapNameRequest), once.
    std::optional<std::string> takeSearch() { return std::exchange(search_, std::nullopt); }

    struct Tile
    {
        Rml::String image;
        Rml::String left;
        Rml::String top;
        Rml::String size;
        bool operator==(const Tile&) const = default;
    };
    struct Label
    {
        Rml::String name;
        Rml::String left;
        Rml::String top;
        bool operator==(const Label&) const = default;
    };

private:
    // A pointer event's place in the map's box (pixels).
    static glm::vec2 local(Rml::Event& event);
    void centreOnUs();
    void search();

    WorldMap* map_ = nullptr;
    Rml::DataModelHandle model_;
    std::optional<glm::dvec3> here_;
    bool centred_ = false; // on us, once we're somewhere
    // Dragging: where the pointer went down, where it is, whether it's
    // moved far enough to be a drag (not a click).
    std::optional<glm::vec2> down_;
    glm::vec2 last_{0.0f};
    bool dragged_ = false;
    std::optional<glm::dvec3> teleport_;
    std::optional<std::string> search_;
    uint64_t shownVersion_ = ~0ull;
    glm::dvec2 shownCentre_{0.0};
    float shownPixels_ = 0.0f;
    glm::vec2 shownViewport_{0.0f};

    // The model's.
    std::vector<Tile> tiles_;
    std::vector<Label> labels_;
    bool selfShown_ = false;
    Rml::String selfLeft_ = "0px";
    Rml::String selfTop_ = "0px";
    bool chosenShown_ = false;
    Rml::String chosenLeft_ = "0px";
    Rml::String chosenTop_ = "0px";
    Rml::String chosenName_;
    Rml::String chosenWhere_;
    bool canTeleport_ = false;
    Rml::String note_;
    Rml::String query_;
    bool hasChosen_ = false;
};

} // namespace viewer
