#pragma once

// The world map (the main menu's Explore, Map): the grid seen from above,
// panned and zoomed, as the official viewer's world map draws it.
//
// Its pictures are the map server's tiles (mapTileUrl): at a region's
// closest a tile a region, further out each covering 2^(level-1) regions
// each way (up to level 8), whichever level draws them about 256 to 512
// pixels across. A tile still coming shows the coarser one under it, if
// that's here. Decoded on the workers, given to the interface as
// image://worldmap-L-X-Y; those not shown for a while are let go of.
//
// Region names come from the map (MapBlockRequest for the regions in view,
// in chunks, once each: takeRequests(); the answers to mapBlocks()), shown
// once regions are big enough to write on.
//
// Places are global positions in meters (east, north); the view's pixels
// go right and down. Regions are 256 m across. Per session (clear()).

#include "viewer/core/JobSystem.hpp"
#include "viewer/core/MessageQueue.hpp"
#include "viewer/gui/Gui.hpp"
#include "viewer/net/HttpClient.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace viewer
{

// The view alone: where it's centred, how far in, and pixels to places.
// (Apart, so it can be tested without the tiles.)
class MapView
{
public:
    static constexpr double kRegionWidth = 256.0;
    // How big a region is drawn (pixels): from the whole of a big grid on
    // the page to a region filling it.
    static constexpr float kNearest = 512.0f;
    static constexpr float kFarthest = 2.0f;

    void setViewport(glm::vec2 pixels) { viewport_ = glm::max(pixels, glm::vec2(1.0f)); }
    glm::vec2 viewport() const { return viewport_; }
    void centreOn(glm::dvec2 global) { centre_ = global; }
    glm::dvec2 centre() const { return centre_; }
    float regionPixels() const { return regionPixels_; }
    void setRegionPixels(float pixels);
    // Zoomed by `factor` (more than 1: in), what's under `pixel` staying
    // there.
    void zoom(float factor, glm::vec2 pixel);
    // Dragged by `pixels` (what was under the pointer follows it).
    void pan(glm::vec2 pixels);

    glm::dvec2 globalAt(glm::vec2 pixel) const;
    glm::vec2 pixelOf(glm::dvec2 global) const;
    // The tile level that draws tiles about 256 to 512 pixels across.
    int level() const;
    // The regions in view (grid coordinates, inclusive; clipped at 0).
    struct Range
    {
        uint32_t minX = 0;
        uint32_t minY = 0;
        uint32_t maxX = 0;
        uint32_t maxY = 0;
    };
    Range visible() const;

private:
    glm::vec2 viewport_{1024.0f, 600.0f};
    glm::dvec2 centre_{256000.0, 256000.0};
    float regionPixels_ = 128.0f;
};

class WorldMap
{
public:
    WorldMap(net::HttpClient& http, JobSystem& jobs, gui::Gui& gui);
    ~WorldMap();
    WorldMap(const WorldMap&) = delete;
    WorldMap& operator=(const WorldMap&) = delete;

    MapView& view() { return view_; }
    const MapView& view() const { return view_; }

    // The grid's map server (the login's map-server-url; empty: none).
    void setServer(std::string url);
    // Logged out: nothing kept (the next login may be another grid).
    void clear();

    // Asks for the tiles in view, takes those come; once a frame while
    // it's shown.
    void update();

    // The regions to ask the map about (MapBlockRequest), each once.
    std::vector<MapView::Range> takeRequests() { return std::exchange(requests_, {}); }
    struct Block
    {
        std::string name;
        uint32_t x = 0; // in regions
        uint32_t y = 0;
    };
    void mapBlocks(std::span<const Block> blocks);
    // A region's name, if the map's said (grid coordinates).
    std::optional<std::string> regionName(uint32_t x, uint32_t y) const;

    // The spot chosen (clicked; a region found), to teleport to, and how
    // high (nothing: on the ground, wherever that is).
    void choose(std::optional<glm::dvec2> global, std::optional<double> height = std::nullopt);
    const std::optional<glm::dvec2>& chosen() const { return chosen_; }
    std::optional<double> chosenHeight() const { return chosenHeight_; }

    // A region looked for by name (the app asks the map: MapNameRequest):
    // once its block comes, the view goes there and its middle's chosen,
    // or (`at`) a place in it (meters from its south-west corner, and
    // height). `notFound`: the map said there's none by that name.
    void lookFor(std::string name, std::optional<glm::dvec3> at = std::nullopt);
    const std::string& lookingFor() const { return lookingFor_; }
    bool notFound() const { return notFound_; }

    // What to draw, coarser first: each picture and where (pixels in the
    // view: its top left, and how big).
    struct Tile
    {
        std::string image; // image://...
        glm::vec2 topLeft{0.0f};
        float size = 0.0f;
        bool operator==(const Tile&) const = default;
    };
    std::vector<Tile> tiles() const;
    // The names of the regions in view, where to write them (their top
    // left corner's pixel), once they're big enough to.
    struct Label
    {
        std::string name;
        glm::vec2 at{0.0f};
        bool operator==(const Label&) const = default;
    };
    std::vector<Label> labels() const;

    // Changes when tiles() or labels() might have (besides the view).
    uint64_t version() const { return version_; }

private:
    enum class Picture
    {
        None,
        Coming,
        Here,
        Failed,
    };
    struct Entry
    {
        Picture picture = Picture::None;
        std::string imageName;
        uint64_t usedIn = 0; // the update() it was last in view
    };
    struct Arrived
    {
        uint64_t generation = 0;
        uint64_t key = 0;
        std::optional<gui::Pixels> pixels;
    };
    static uint64_t key(int level, uint32_t x, uint32_t y)
    {
        return static_cast<uint64_t>(level) << 48 | static_cast<uint64_t>(x) << 24 | y;
    }
    void fetch(uint64_t k, int level, uint32_t x, uint32_t y, Entry& entry);
    // Lets go of the pictures not in view lately, past a few.
    void forgetUnused();
    void forgetAll();

    net::HttpClient& http_;
    JobSystem& jobs_;
    gui::Gui& gui_;
    std::unique_ptr<net::HttpRequestGroup> group_;
    std::shared_ptr<MessageQueue<Arrived>> arrived_ = std::make_shared<MessageQueue<Arrived>>();
    MapView view_;
    std::string server_;
    std::map<uint64_t, Entry> entries_;     // by key()
    std::map<uint64_t, std::string> names_; // regions' (key(0, x, y))
    std::set<uint64_t> askedChunks_;        // name chunks asked for
    std::vector<MapView::Range> requests_;
    std::optional<glm::dvec2> chosen_;
    std::optional<double> chosenHeight_;
    std::string lookingFor_;
    std::optional<glm::dvec3> lookingAt_;
    bool notFound_ = false;
    uint64_t generation_ = 0;
    uint64_t updates_ = 0;
    uint64_t version_ = 0;
};

} // namespace viewer
