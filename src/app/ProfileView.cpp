#include "ProfileView.hpp"

#include <format>
#include <utility>

namespace viewer
{

namespace
{

Rml::String picture(const Uuid& id, int size)
{
    return id.isNull() ? Rml::String() : std::format("asset://{}?size={}", id.toString(), size);
}

} // namespace

void ProfileView::bind(Rml::DataModelConstructor& model)
{
    if(auto group = model.RegisterStruct<Group>())
    {
        group.RegisterMember("name", &Group::name);
        group.RegisterMember("image", &Group::image);
    }
    model.RegisterArray<std::vector<Group>>();
    if(auto pick = model.RegisterStruct<Pick>())
    {
        pick.RegisterMember("name", &Pick::name);
        pick.RegisterMember("image", &Pick::image);
        pick.RegisterMember("location", &Pick::location);
        pick.RegisterMember("description", &Pick::description);
        pick.RegisterMember("loaded", &Pick::loaded);
    }
    model.RegisterArray<std::vector<Pick>>();
    if(auto card = model.RegisterStruct<Card>())
    {
        card.RegisterMember("state", &Card::state);
        card.RegisterMember("name", &Card::name);
        card.RegisterMember("username", &Card::username);
        card.RegisterMember("picture", &Card::picture);
        card.RegisterMember("account", &Card::account);
        card.RegisterMember("badge", &Card::badge);
        card.RegisterMember("born", &Card::born);
        card.RegisterMember("age", &Card::age);
        card.RegisterMember("partner", &Card::partner);
        card.RegisterMember("about", &Card::about);
        card.RegisterMember("firstLifePicture", &Card::firstLifePicture);
        card.RegisterMember("firstLifeAbout", &Card::firstLifeAbout);
        card.RegisterMember("groups", &Card::groups);
        card.RegisterMember("picks", &Card::picks);
    }
    model.Bind("profile", &card_);
    model.Bind("profileTab", &tab_);
    model.BindEventCallback("profileTeleport",
                            [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            {
                                const int i = a.empty() ? -1 : a[0].Get<int>(-1);
                                if(i >= 0 && static_cast<size_t>(i) < pickPlaces_.size())
                                {
                                    teleport_ = pickPlaces_[static_cast<size_t>(i)];
                                }
                            });
}

void ProfileView::setTab(const Rml::String& tab)
{
    if(tab_ != tab)
    {
        tab_ = tab;
        model_.DirtyVariable("profileTab");
    }
}

void ProfileView::show(const Uuid& who)
{
    if(who != who_)
    {
        setTab("about");
    }
    who_ = who;
}

void ProfileView::update(const AvatarProfiles& profiles, const Names& names, bool self,
                         std::chrono::sys_days today)
{
    Card c;
    const AvatarName* name = who_.isNull() || !names ? nullptr : names(who_);
    if(name)
    {
        c.name = name->displayName;
        if(!name->displayNameDefault)
        {
            c.username = name->username;
        }
    }
    const AvatarProfiles::Entry* entry = who_.isNull() ? nullptr : profiles.find(who_);
    c.state = !entry || (entry->state == AvatarProfiles::State::Loading && !entry->known)
                  ? "loading"
              : entry->state == AvatarProfiles::State::Failed ? "failed"
                                                              : "ready";
    if(entry && entry->known)
    {
        const AvatarProfile& p = entry->profile;
        c.picture = picture(p.image, 512);
        const std::string payment = paymentInfo(p);
        c.account = payment.empty() ? accountType(p) : accountType(p) + " · " + payment;
        c.badge = profileBadge(p);
        if(p.bornOn)
        {
            const bool whole = self || !p.hideAge;
            c.born = profileBirthday(*p.bornOn, whole);
            if(whole)
            {
                c.age = profileAge(*p.bornOn, today);
            }
        }
        if(!p.partner.isNull() && names)
        {
            const AvatarName* partner = names(p.partner);
            c.partner = partner ? partner->completeName() : "...";
        }
        c.about = splitLinks(p.about, agentLabels_);
        c.firstLifePicture = picture(p.firstLifeImage, 256);
        c.firstLifeAbout = splitLinks(p.firstLifeAbout, agentLabels_);
        for(const AvatarProfile::Group& g : p.groups)
        {
            c.groups.push_back({g.name, picture(g.insignia, 64)});
        }
        pickPlaces_.clear();
        for(const AvatarProfile::Pick& pick : p.picks)
        {
            Pick shown;
            shown.name = pick.name;
            glm::dvec3 place(0.0);
            if(const PickInfo* info = profiles.pick(pick.id))
            {
                shown.name = info->name.empty() ? pick.name : info->name;
                shown.image = picture(info->snapshot, 256);
                shown.location = pickLocation(*info);
                shown.description = splitLinks(info->description, agentLabels_);
                shown.loaded = true;
                place = info->global;
            }
            c.picks.push_back(std::move(shown));
            pickPlaces_.push_back(place);
        }
    }
    if(c != card_)
    {
        card_ = std::move(c);
        model_.DirtyVariable("profile");
    }
}

} // namespace viewer
