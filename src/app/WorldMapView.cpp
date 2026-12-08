#include "WorldMapView.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace viewer
{

namespace
{

// A press that moves less than this (pixels) is a click, not a drag.
constexpr float kClickSlop = 4.0f;
// Each wheel step (a line) zooms by this.
constexpr float kWheelZoom = 1.25f;
// The zoom keys' step.
constexpr float kKeyZoom = 2.0f;

Rml::String px(float v)
{
    return std::format("{:.1f}px", v);
}

} // namespace

glm::vec2 WorldMapView::local(Rml::Event& event)
{
    const float x = event.GetParameter<float>("mouse_x", 0.0f);
    const float y = event.GetParameter<float>("mouse_y", 0.0f);
    Rml::Element* box = event.GetCurrentElement();
    if(!box)
    {
        return {x, y};
    }
    const Rml::Vector2f corner = box->GetAbsoluteOffset(Rml::BoxArea::Padding);
    return {x - corner.x, y - corner.y};
}

void WorldMapView::showSpot(glm::dvec2 global)
{
    if(!map_)
    {
        return;
    }
    map_->view().centreOn(global);
    map_->view().setRegionPixels(std::max(map_->view().regionPixels(), 128.0f));
    map_->choose(global);
    centred_ = true; // (not taken back to us)
}

void WorldMapView::centreOnUs()
{
    if(map_ && here_)
    {
        map_->view().centreOn(glm::dvec2(here_->x, here_->y));
    }
}

void WorldMapView::bind(Rml::DataModelConstructor& model)
{
    if(auto t = model.RegisterStruct<Tile>())
    {
        t.RegisterMember("image", &Tile::image);
        t.RegisterMember("left", &Tile::left);
        t.RegisterMember("top", &Tile::top);
        t.RegisterMember("size", &Tile::size);
    }
    model.RegisterArray<std::vector<Tile>>();
    if(auto l = model.RegisterStruct<Label>())
    {
        l.RegisterMember("name", &Label::name);
        l.RegisterMember("left", &Label::left);
        l.RegisterMember("top", &Label::top);
    }
    model.RegisterArray<std::vector<Label>>();
    model.Bind("worldTiles", &tiles_);
    model.Bind("worldLabels", &labels_);
    model.Bind("worldSelf", &selfShown_);
    model.Bind("worldSelfLeft", &selfLeft_);
    model.Bind("worldSelfTop", &selfTop_);
    model.Bind("worldChosen", &chosenShown_);
    model.Bind("worldChosenLeft", &chosenLeft_);
    model.Bind("worldChosenTop", &chosenTop_);
    model.Bind("worldChosenName", &chosenName_);
    model.Bind("worldChosenWhere", &chosenWhere_);
    model.Bind("worldHasChosen", &hasChosen_);
    model.Bind("worldCanTeleport", &canTeleport_);
    model.Bind("worldNote", &note_);
    model.Bind("worldQuery", &query_);

    auto on = [&](const char* name, auto handler)
    {
        model.BindEventCallback(
            name,
            [this, handler](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
            {
                if(map_)
                {
                    handler(event);
                }
            });
    };
    on("mapDown",
       [this](Rml::Event& event)
       {
           if(event.GetParameter<int>("button", 0) != 0)
           {
               return;
           }
           down_ = local(event);
           last_ = *down_;
           dragged_ = false;
       });
    on("mapMove",
       [this](Rml::Event& event)
       {
           if(!down_)
           {
               return;
           }
           const glm::vec2 at = local(event);
           if(!dragged_ && glm::distance(at, *down_) > kClickSlop)
           {
               dragged_ = true;
           }
           if(dragged_)
           {
               map_->view().pan(at - last_);
           }
           last_ = at;
       });
    on("mapUp",
       [this](Rml::Event& event)
       {
           if(!down_)
           {
               return;
           }
           if(!dragged_)
           {
               map_->choose(map_->view().globalAt(local(event)));
           }
           down_.reset();
       });
    // Off the map (not just from one of its tiles or labels to another:
    // their mouseouts come up to it too), a drag ends.
    on("mapOut",
       [this](Rml::Event& event)
       {
           const Rml::Element* map = event.GetCurrentElement();
           Rml::Context* context = map ? map->GetContext() : nullptr;
           for(const Rml::Element* e = context ? context->GetHoverElement() : nullptr; e;
               e = e->GetParentNode())
           {
               if(e == map)
               {
                   return;
               }
           }
           down_.reset();
       });
    on("mapWheel",
       [this](Rml::Event& event)
       {
           const float lines = event.GetParameter<float>("wheel_delta_y", 0.0f);
           map_->view().zoom(std::pow(kWheelZoom, -lines), local(event));
           event.StopPropagation();
       });
    on("mapIn",
       [this](Rml::Event&) { map_->view().zoom(kKeyZoom, map_->view().viewport() * 0.5f); });
    on("mapOutZoom",
       [this](Rml::Event&) { map_->view().zoom(1.0f / kKeyZoom, map_->view().viewport() * 0.5f); });
    on("mapFindMe",
       [this](Rml::Event&)
       {
           centreOnUs();
           map_->view().setRegionPixels(std::max(map_->view().regionPixels(), 128.0f));
       });
    on("mapTeleport",
       [this](Rml::Event&)
       {
           if(const auto& chosen = map_->chosen(); chosen && canTeleport_)
           {
               // At its height if it has one (a script's), else on the
               // ground, wherever that is (the region finds it).
               teleport_ = glm::dvec3(chosen->x, chosen->y, map_->chosenHeight().value_or(0.0));
           }
       });
    on("mapClear", [this](Rml::Event&) { map_->choose(std::nullopt); });
    // Enter in the field: looked for, as the key.
    model.BindEventCallback("mapEnter",
                            [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            {
                                if(map_ && !a.empty() && a[0].Get<bool>(false))
                                {
                                    search();
                                }
                            });
    on("mapSearch", [this](Rml::Event&) { search(); });
}

void WorldMapView::search()
{
    std::string name = query_;
    while(!name.empty() && name.back() == ' ')
    {
        name.pop_back();
    }
    while(!name.empty() && name.front() == ' ')
    {
        name.erase(name.begin());
    }
    if(!name.empty())
    {
        map_->lookFor(name);
        search_ = name;
    }
}

void WorldMapView::update(Rml::ElementDocument* document, std::optional<glm::dvec3> here,
                          bool inWorld)
{
    if(!map_)
    {
        return;
    }
    here_ = here;
    if(here && !centred_)
    {
        centred_ = true;
        centreOnUs();
    }
    if(!here)
    {
        centred_ = false;
    }
    if(Rml::Element* box = document ? document->GetElementById("worldmap") : nullptr)
    {
        const glm::vec2 size(box->GetClientWidth(), box->GetClientHeight());
        if(size.x > 0.0f && size.y > 0.0f)
        {
            map_->view().setViewport(size);
        }
    }
    map_->update();

    const MapView& view = map_->view();
    const bool moved = view.centre() != shownCentre_ || view.regionPixels() != shownPixels_ ||
                       view.viewport() != shownViewport_;
    // Us: where we are, moving as we do.
    bool selfShown = false;
    Rml::String selfLeft = "0px";
    Rml::String selfTop = "0px";
    if(here)
    {
        const glm::vec2 at = view.pixelOf(glm::dvec2(here->x, here->y));
        selfShown =
            at.x >= 0.0f && at.y >= 0.0f && at.x <= view.viewport().x && at.y <= view.viewport().y;
        selfLeft = px(at.x);
        selfTop = px(at.y);
    }
    if(selfShown != selfShown_ || selfLeft != selfLeft_ || selfTop != selfTop_)
    {
        selfShown_ = selfShown;
        selfLeft_ = selfLeft;
        selfTop_ = selfTop;
        model_.DirtyVariable("worldSelf");
        model_.DirtyVariable("worldSelfLeft");
        model_.DirtyVariable("worldSelfTop");
    }
    if(canTeleport_ != inWorld)
    {
        canTeleport_ = inWorld;
        model_.DirtyVariable("worldCanTeleport");
    }
    if(!moved && map_->version() == shownVersion_)
    {
        return;
    }
    shownVersion_ = map_->version();
    shownCentre_ = view.centre();
    shownPixels_ = view.regionPixels();
    shownViewport_ = view.viewport();

    std::vector<Tile> tiles;
    for(const WorldMap::Tile& t : map_->tiles())
    {
        tiles.push_back({t.image, px(t.topLeft.x), px(t.topLeft.y), px(t.size)});
    }
    if(tiles != tiles_)
    {
        tiles_ = std::move(tiles);
        model_.DirtyVariable("worldTiles");
    }
    std::vector<Label> labels;
    for(const WorldMap::Label& l : map_->labels())
    {
        labels.push_back({l.name, px(l.at.x), px(l.at.y)});
    }
    if(labels != labels_)
    {
        labels_ = std::move(labels);
        model_.DirtyVariable("worldLabels");
    }
    // The spot chosen: its region's name and where in it.
    const auto& chosen = map_->chosen();
    hasChosen_ = chosen.has_value();
    chosenShown_ = false;
    if(chosen)
    {
        const glm::vec2 at = view.pixelOf(*chosen);
        chosenShown_ =
            at.x >= 0.0f && at.y >= 0.0f && at.x <= view.viewport().x && at.y <= view.viewport().y;
        chosenLeft_ = px(at.x);
        chosenTop_ = px(at.y);
        const auto rx = static_cast<uint32_t>(std::floor(chosen->x / MapView::kRegionWidth));
        const auto ry = static_cast<uint32_t>(std::floor(chosen->y / MapView::kRegionWidth));
        chosenName_ = map_->regionName(rx, ry).value_or("A region not named yet");
        chosenWhere_ = std::format("{:.0f}, {:.0f}",
                                   chosen->x - static_cast<double>(rx) * MapView::kRegionWidth,
                                   chosen->y - static_cast<double>(ry) * MapView::kRegionWidth);
    }
    note_ = !map_->lookingFor().empty()
                ? (map_->notFound() ? std::format("No region is called {}.", map_->lookingFor())
                                    : std::format("Looking for {}...", map_->lookingFor()))
                : Rml::String();
    for(const char* v : {"worldChosen", "worldChosenLeft", "worldChosenTop", "worldChosenName",
                         "worldChosenWhere", "worldHasChosen", "worldNote"})
    {
        model_.DirtyVariable(v);
    }
}

} // namespace viewer
