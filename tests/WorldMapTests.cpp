#include "RegionMap.hpp"
#include "WorldMap.hpp"

#include <doctest/doctest.h>

#include <array>

using namespace viewer;

namespace
{

bool near(glm::dvec2 a, glm::dvec2 b, double within = 0.01)
{
    return glm::length(a - b) < within;
}

bool near(glm::vec2 a, glm::vec2 b, float within = 0.01f)
{
    return glm::length(a - b) < within;
}

} // namespace

TEST_CASE("World map: tiles at each level")
{
    CHECK(mapTileUrl("https://map.example/", 1000, 1001) ==
          "https://map.example/map-1-1000-1001-objects.jpg");
    CHECK(mapTileUrl("https://map.example", 992, 992, 4) ==
          "https://map.example/map-4-992-992-objects.jpg");
}

TEST_CASE("World map: the view's pixels and places, panned and zoomed")
{
    MapView v;
    v.setViewport({1000.0f, 600.0f});
    v.centreOn({256000.0, 256000.0});
    v.setRegionPixels(128.0f);
    // The middle is the centre; north is up, east right.
    CHECK(near(v.pixelOf({256000.0, 256000.0}), {500.0f, 300.0f}));
    CHECK(near(v.pixelOf({256256.0, 256000.0}), {628.0f, 300.0f}));
    CHECK(near(v.pixelOf({256000.0, 256256.0}), {500.0f, 172.0f}));
    CHECK(near(v.globalAt({628.0f, 172.0f}), {256256.0, 256256.0}));
    // Dragged: what was under the pointer follows it.
    const glm::dvec2 under = v.globalAt({600.0f, 200.0f});
    v.pan({-50.0f, 30.0f});
    CHECK(near(v.pixelOf(under), {550.0f, 230.0f}));
    // Zoomed about a pixel: what's there stays there.
    const glm::dvec2 at = v.globalAt({800.0f, 100.0f});
    v.zoom(2.0f, {800.0f, 100.0f});
    CHECK(v.regionPixels() == doctest::Approx(256.0f));
    CHECK(near(v.pixelOf(at), {800.0f, 100.0f}, 0.05f));
    // Not past either end.
    v.zoom(100.0f, {0.0f, 0.0f});
    CHECK(v.regionPixels() == MapView::kNearest);
    v.zoom(0.0001f, {0.0f, 0.0f});
    CHECK(v.regionPixels() == MapView::kFarthest);
}

TEST_CASE("World map: the tile level drawing tiles 256 to 512 pixels across")
{
    MapView v;
    for(const auto& [pixels, level] : std::array<std::pair<float, int>, 6>{
            {{512.0f, 1}, {256.0f, 1}, {200.0f, 2}, {128.0f, 2}, {16.0f, 5}, {2.0f, 8}}})
    {
        v.setRegionPixels(pixels);
        INFO(pixels);
        CHECK(v.level() == level);
    }
}

TEST_CASE("World map: the regions in view")
{
    MapView v;
    v.setViewport({512.0f, 256.0f});
    v.setRegionPixels(128.0f);
    v.centreOn({1000.5 * 256.0, 2000.5 * 256.0});
    const MapView::Range r = v.visible();
    CHECK(r.minX == 998);
    CHECK(r.maxX == 1002);
    CHECK(r.minY == 1999);
    CHECK(r.maxY == 2001);
    // Off the grid's corner: clipped at 0.
    v.centreOn({0.0, 0.0});
    CHECK(v.visible().minX == 0);
    CHECK(v.visible().minY == 0);
}
