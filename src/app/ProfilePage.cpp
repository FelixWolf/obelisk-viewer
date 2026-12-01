#include "ProfilePage.hpp"

#include "viewer/core/Log.hpp"

#include <RmlUi/Core/Context.h>

namespace viewer
{

std::unique_ptr<ProfilePage> ProfilePage::create(gui::Gui& gui)
{
    std::unique_ptr<ProfilePage> page(new ProfilePage(gui));
    if(!page->setUp())
    {
        return nullptr;
    }
    return page;
}

bool ProfilePage::setUp()
{
    surface_ = gui_.createSurface("profile", kSize);
    if(!surface_)
    {
        return false;
    }
    Rml::DataModelConstructor model = surface_->context()->CreateDataModel("profilePage");
    if(!model)
    {
        return false;
    }
    bindTextLinks(model, [this](std::string url) { link_ = std::move(url); });
    view_.bind(model);
    model.Bind("isFriend", &isFriend_);
    model.Bind("online", &online_);
    model.Bind("inWorld", &inWorld_);
    model.Bind("pointHint", &pointHint_);
    model.Bind("offered", &offered_);
    auto on = [&](const char* name, PeopleView::Action::Kind kind)
    {
        model.BindEventCallback(name, [this, kind](Rml::DataModelHandle, Rml::Event&,
                                                   const Rml::VariantList&) { act(kind); });
    };
    on("message", PeopleView::Action::Kind::Message);
    on("offerTeleport", PeopleView::Action::Kind::OfferTeleport);
    on("addFriend", PeopleView::Action::Kind::OfferFriendship);
    model.BindEventCallback(
        "close", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { close(); });
    model_ = model.GetModelHandle();
    view_.setHandle(model_);
    if(!surface_->load("profile.rml"))
    {
        log::error("the profile page couldn't be read");
        return false;
    }
    return true;
}

void ProfilePage::open(const Uuid& who)
{
    if(who != view_.shown())
    {
        set("offered", offered_, false);
    }
    view_.show(who);
    open_ = !who.isNull();
}

void ProfilePage::close()
{
    if(open_)
    {
        surface_->pointerLeave();
    }
    open_ = false;
}

void ProfilePage::act(PeopleView::Action::Kind kind)
{
    if(!open_)
    {
        return;
    }
    PeopleView::Action a;
    a.kind = kind;
    a.who = view_.shown();
    a.name = view_.card().name;
    if(kind == PeopleView::Action::Kind::OfferFriendship)
    {
        set("offered", offered_, true);
    }
    action_ = std::move(a);
}

void ProfilePage::update(const Status& status)
{
    if(status.profiles)
    {
        view_.update(*status.profiles, status.names, false, status.today);
    }
    const Friend* f = status.friends ? status.friends->find(view_.shown()) : nullptr;
    set("isFriend", isFriend_, f != nullptr);
    set("online", online_, f && f->online);
    set("inWorld", inWorld_, status.inWorld);
    set("pointHint", pointHint_, status.pointHint);
    surface_->update();
}

} // namespace viewer
