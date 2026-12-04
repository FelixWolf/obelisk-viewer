#include "SearchView.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <format>

namespace viewer
{

void SearchView::bind(Rml::DataModelConstructor& model)
{
    if(auto r = model.RegisterStruct<Row>())
    {
        r.RegisterMember("name", &Row::name);
        r.RegisterMember("detail", &Row::detail);
    }
    model.RegisterArray<std::vector<Row>>();
    model.Bind("searchKind", &kind_);
    model.Bind("searchQuery", &query_);
    model.Bind("searchRows", &rows_);
    model.Bind("searchBusy", &busy_);
    model.Bind("searchMore", &more_);
    model.Bind("searchProblem", &problem_);
    model.Bind("searchChosen", &chosen_);
    model.Bind("searchDetailShown", &detailShown_);
    model.Bind("searchDetailName", &detailName_);
    model.Bind("searchDetailText", &detailText_);
    model.Bind("searchFacts", &facts_);
    model.Bind("searchPicture", &picture_);
    model.Bind("searchHasPlace", &hasPlace_);
    model.Bind("searchCanJoin", &canJoin_);
    model.Bind("searchJoinAsked", &joinAsked_);
    model.Bind("searchJoinArmed", &joinArmed_);
    model.Bind("searchJoinLine", &joinLine_);
    model.Bind("searchJoinNote", &joinNote_);
    model.Bind("searchInWorld", &inWorld_);

    auto on = [&](const char* name, auto handler)
    {
        model.BindEventCallback(
            name,
            [this, handler](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args)
            {
                if(search_)
                {
                    handler(args);
                }
            });
    };
    on("searchFind", [this](const Rml::VariantList&) { find(); });
    on("searchEnter",
       [this](const Rml::VariantList& a)
       {
           if(!a.empty() && a[0].Get<bool>(false))
           {
               find();
           }
       });
    // Another kind: looked for again, if something's typed.
    on("searchAmong",
       [this](const Rml::VariantList& a)
       {
           if(a.empty())
           {
               return;
           }
           kind_ = a[0].Get<Rml::String>();
           model_.DirtyVariable("searchKind");
           if(!query_.empty() || kind_ == "events")
           {
               find();
           }
       });
    on("searchNext", [this](const Rml::VariantList&) { search_->more(now_); });
    on("searchPick",
       [this](const Rml::VariantList& a)
       {
           const int i = a.empty() ? -1 : a[0].Get<int>(-1);
           if(i >= 0)
           {
               search_->choose(static_cast<size_t>(i));
               joinAskedAt_.reset();
               joinNote_.clear();
               model_.DirtyVariable("searchJoinNote");
           }
       });
    on("searchBack",
       [this](const Rml::VariantList&)
       {
           search_->back();
           joinAskedAt_.reset();
       });
    on("searchTeleport",
       [this](const Rml::VariantList&)
       {
           if(const auto& d = search_->details(); d && d->global && inWorld_)
           {
               teleport_ = d->global;
           }
       });
    on("searchShowOnMap",
       [this](const Rml::VariantList&)
       {
           if(const auto& d = search_->details(); d && d->global)
           {
               showOnMap_ = d->global;
           }
       });
    on("searchJoin",
       [this](const Rml::VariantList&)
       {
           const auto& d = search_->details();
           if(!d || !d->canJoin || !inWorld_)
           {
               return;
           }
           if(d->fee > 0)
           {
               joinAskedAt_ = now_; // it costs: asked first
           }
           else
           {
               join_ = Join{d->group, 0};
               joining_ = d->group;
               joinNote_ = "Joining...";
               model_.DirtyVariable("searchJoinNote");
           }
       });
    on("searchJoinConfirm",
       [this](const Rml::VariantList&)
       {
           const auto& d = search_->details();
           if(!d || !joinAskedAt_ || now_ < *joinAskedAt_ + kArmSeconds)
           {
               return;
           }
           join_ = Join{d->group, d->fee};
           joining_ = d->group;
           joinAskedAt_.reset();
           joinNote_ = "Joining...";
           model_.DirtyVariable("searchJoinNote");
       });
    on("searchJoinBack", [this](const Rml::VariantList&) { joinAskedAt_.reset(); });
}

void SearchView::find()
{
    const auto kind = Search::kindFrom(kind_).value_or(Search::Kind::Places);
    search_->find(kind, query_, maturity_, now_);
    joinAskedAt_.reset();
    joinNote_.clear();
}

void SearchView::joined(const Uuid& group, bool success)
{
    if(group != joining_)
    {
        return;
    }
    joining_ = {};
    joinNote_ = success ? "You've joined it." : "You couldn't join it.";
    shownVersion_ = ~0ull; // shown again
}

void SearchView::update(const std::string& maturity, bool inWorld, double now)
{
    if(!search_)
    {
        return;
    }
    maturity_ = maturity;
    now_ = now;
    search_->update(now);
    const bool armed = joinAskedAt_ && now >= *joinAskedAt_ + kArmSeconds;
    const bool asked = joinAskedAt_.has_value();
    if(inWorld != inWorld_ || armed != joinArmed_ || asked != joinAsked_)
    {
        inWorld_ = inWorld;
        joinArmed_ = armed;
        joinAsked_ = asked;
        for(const char* v :
            {"searchInWorld", "searchJoinArmed", "searchJoinAsked", "searchJoinNote"})
        {
            model_.DirtyVariable(v);
        }
    }
    if(search_->version() == shownVersion_)
    {
        return;
    }
    shownVersion_ = search_->version();
    // The kind looked among (however it was asked).
    if(kind_ != Search::kindKey(search_->kind()))
    {
        kind_ = std::string(Search::kindKey(search_->kind()));
        model_.DirtyVariable("searchKind");
    }
    std::vector<Row> rows;
    for(const Search::Result& r : search_->results())
    {
        rows.push_back({r.name, r.detail});
    }
    if(rows != rows_)
    {
        rows_ = std::move(rows);
        model_.DirtyVariable("searchRows");
    }
    busy_ = search_->searching();
    more_ = search_->hasMore() && !busy_;
    problem_ = search_->problem();
    chosen_ = search_->chosen() ? static_cast<int>(*search_->chosen()) : -1;
    const auto& d = search_->details();
    detailShown_ = d.has_value();
    detailName_ = d ? d->name : std::string();
    detailText_ = d ? d->description : std::string();
    facts_.clear();
    if(d)
    {
        facts_.assign(d->facts.begin(), d->facts.end());
    }
    picture_ = d && !d->picture.isNull() ? std::format("asset://{}?size=512", d->picture.toString())
                                         : std::string();
    hasPlace_ = d && d->global;
    canJoin_ = d && d->canJoin;
    joinLine_ = d && d->fee > 0 ? std::format("Joining {} costs L${}. Join?", d->name, d->fee)
                                : std::string();
    for(const char* v :
        {"searchBusy", "searchMore", "searchProblem", "searchChosen", "searchDetailShown",
         "searchDetailName", "searchDetailText", "searchFacts", "searchPicture", "searchHasPlace",
         "searchCanJoin", "searchJoinLine", "searchJoinNote"})
    {
        model_.DirtyVariable(v);
    }
}

} // namespace viewer
