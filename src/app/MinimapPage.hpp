#pragma once

// The minimap (assets/ui/minimap.rml): a round map of what's around us,
// the way we face up, with us in the middle and those around as dots
// (friends yellow, others green), as Home's map colors them. Its pictures
// are the map server's tiles (a WorldMap of its own, centred on us). Over
// the window's top left on the desktop; on the wrist in VR.

#include "WorldMap.hpp"

#include "viewer/gui/Gui.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <glm/glm.hpp>

#include <memory>
#include <vector>

namespace viewer
{

class MinimapPage
{
public:
    static constexpr glm::ivec2 kSize{256, 256};
    static constexpr float kMetersPerPixel = 0.0004f; // about 10 cm across, on the wrist

    // Null if the page can't be made.
    static std::unique_ptr<MinimapPage> create(gui::Gui& gui);

    struct Person
    {
        glm::dvec2 global{0.0}; // where (meters on the grid)
        bool isFriend = false;
    };
    // Once a frame while shown: where we are, the way we face (radians,
    // counterclockwise from east), how far across it shows (meters), and
    // those around.
    void update(WorldMap& map, glm::dvec2 here, float heading, float across,
                const std::vector<Person>& people);
    void render(SDL_GPUCommandBuffer* commands) { surface_->render(commands); }
    gui::Surface& surface() { return *surface_; }

    struct Tile
    {
        Rml::String image;
        Rml::String left;
        Rml::String top;
        Rml::String size;
        bool operator==(const Tile&) const = default;
    };
    struct Dot
    {
        Rml::String left;
        Rml::String top;
        bool isFriend = false;
        bool operator==(const Dot&) const = default;
    };

private:
    explicit MinimapPage(gui::Gui& gui) : gui_(gui) {}
    bool setUp();

    gui::Gui& gui_;
    std::unique_ptr<gui::Surface> surface_;
    Rml::DataModelHandle model_;
    std::vector<Tile> tiles_;
    std::vector<Dot> dots_;
    Rml::String turn_ = "rotate(0deg)";
};

} // namespace viewer
