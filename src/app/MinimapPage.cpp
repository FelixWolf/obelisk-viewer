#include "MinimapPage.hpp"

#include "viewer/core/Log.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>

#include <glm/gtc/constants.hpp>

#include <cmath>
#include <format>

namespace viewer
{

namespace
{

Rml::String px(float v)
{
    return std::format("{:.1f}px", v);
}

} // namespace

std::unique_ptr<MinimapPage> MinimapPage::create(gui::Gui& gui)
{
    std::unique_ptr<MinimapPage> page(new MinimapPage(gui));
    if(!page->setUp())
    {
        return nullptr;
    }
    return page;
}

bool MinimapPage::setUp()
{
    surface_ = gui_.createSurface("minimap", kSize);
    if(!surface_)
    {
        return false;
    }
    Rml::DataModelConstructor model = surface_->context()->CreateDataModel("minimap");
    if(!model)
    {
        return false;
    }
    if(auto t = model.RegisterStruct<Tile>())
    {
        t.RegisterMember("image", &Tile::image);
        t.RegisterMember("left", &Tile::left);
        t.RegisterMember("top", &Tile::top);
        t.RegisterMember("size", &Tile::size);
    }
    model.RegisterArray<std::vector<Tile>>();
    if(auto d = model.RegisterStruct<Dot>())
    {
        d.RegisterMember("left", &Dot::left);
        d.RegisterMember("top", &Dot::top);
        d.RegisterMember("isFriend", &Dot::isFriend);
    }
    model.RegisterArray<std::vector<Dot>>();
    model.Bind("tiles", &tiles_);
    model.Bind("dots", &dots_);
    model.Bind("turn", &turn_);
    model_ = model.GetModelHandle();
    if(!surface_->load("minimap.rml"))
    {
        log::error("the minimap page couldn't be read");
        return false;
    }
    return true;
}

void MinimapPage::update(WorldMap& map, glm::dvec2 here, float heading, float across,
                         const std::vector<Person>& people)
{
    MapView& view = map.view();
    const glm::vec2 size(kSize);
    view.setViewport(size);
    view.centreOn(here);
    view.setRegionPixels(size.x * static_cast<float>(MapView::kRegionWidth) / across);
    map.update();
    map.takeRequests(); // (no names on it)

    // Turned so the way we face is up: north up when we face north.
    const float degrees = glm::degrees(heading) - 90.0f;
    const Rml::String turn = std::format("rotate({:.1f}deg)", degrees);
    if(turn != turn_)
    {
        turn_ = turn;
        model_.DirtyVariable("turn");
    }
    std::vector<Tile> tiles;
    for(const WorldMap::Tile& t : map.tiles())
    {
        tiles.push_back({t.image, px(t.topLeft.x), px(t.topLeft.y), px(t.size)});
    }
    if(tiles != tiles_)
    {
        tiles_ = std::move(tiles);
        model_.DirtyVariable("tiles");
    }
    std::vector<Dot> dots;
    for(const Person& p : people)
    {
        const glm::vec2 at = view.pixelOf(p.global);
        // Within the circle only.
        if(glm::length(at - size * 0.5f) <= size.x * 0.5f)
        {
            dots.push_back({px(at.x), px(at.y), p.isFriend});
        }
    }
    if(dots != dots_)
    {
        dots_ = std::move(dots);
        model_.DirtyVariable("dots");
    }
    surface_->update();
}

} // namespace viewer
