// The App's side of RLV (Rlv.hpp): what the engine asks of the viewer
// (App::RlvHost), and the places the viewer asks it what's allowed.

#include "App.hpp"
#include "RlvEnvironment.hpp"
#include "RlvFolders.hpp"

#include "viewer/avatar/BaseAvatar.hpp"
#include "viewer/core/Branding.hpp"
#include "viewer/core/Log.hpp"
#include "viewer/llsd/Serialization.hpp"
#include "viewer/protocol/Messages.hpp"

#include <SDL3/SDL.h>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <unordered_set>

namespace viewer
{

namespace
{

double secondsNow()
{
    return static_cast<double>(SDL_GetTicksNS()) * 1e-9;
}

const world::Object* findObject(const world::World& world, const Uuid& id)
{
    for(const auto& [key, object] : world.objects())
    {
        if(object.id == id)
        {
            return &object;
        }
    }
    return nullptr;
}

// A region's handle from a global position.
uint64_t regionAt(const glm::dvec3& global)
{
    const auto corner = [](double v)
    { return static_cast<uint64_t>(std::max(0.0, std::floor(v / 256.0)) * 256.0); };
    return corner(global.x) << 32 | corner(global.y);
}

} // namespace

class App::RlvHost final : public rlv::Host
{
public:
    explicit RlvHost(App& app) : app_(app) {}

    void reply(int32_t channel, std::string_view text) override
    {
        if(app_.session_ && app_.session_->state() == session::SessionState::Connected)
        {
            app_.session_->say(text, channel, ChatType::Normal);
        }
    }
    void tell(std::string_view text) override { app_.rlvTell(text); }

    Uuid self() const override
    {
        const auto* login = app_.session_ ? app_.session_->login() : nullptr;
        return login ? login->agentId : Uuid();
    }
    Uuid sittingOn() const override
    {
        if(!app_.world_ || !app_.agentKey_)
        {
            return {};
        }
        const world::Object* me =
            app_.world_->object(app_.agentKey_->region, app_.agentKey_->localId);
        const world::Object* seat =
            me && me->parentId != 0 ? app_.world_->object(me->region, me->parentId) : nullptr;
        return seat ? seat->id : Uuid();
    }
    bool sitting() const override { return app_.sitting(); }
    std::optional<glm::dvec3> agentPosition() const override
    {
        return app_.session_ && app_.world_ ? app_.agentGlobalPosition() : std::nullopt;
    }
    std::optional<glm::dvec3> objectPosition(const Uuid& id) const override
    {
        if(!app_.world_ || !app_.objects_ || !app_.originHandle_)
        {
            return std::nullopt;
        }
        const world::Object* o = findObject(*app_.world_, id);
        const auto frame = o ? app_.objects_->objectFrame(*o, *app_.world_, *app_.originHandle_,
                                                          app_.avatars_.get())
                             : std::nullopt;
        if(!frame)
        {
            return std::nullopt;
        }
        return globalPosition(*app_.originHandle_, glm::vec3((*frame)[3]));
    }
    std::vector<rlv::WornAttachment> attachments() const override { return app_.rlvWorn_; }
    std::vector<rlv::WornWearable> wearables() const override { return app_.rlvWearing_; }
    std::optional<rlv::WornAttachment> attachmentOf(const Uuid& prim) const override
    {
        const auto it = app_.rlvPrims_.find(prim);
        if(it == app_.rlvPrims_.end() || it->second >= app_.rlvWorn_.size())
        {
            return std::nullopt;
        }
        return app_.rlvWorn_[it->second];
    }
    const inventory::Model* inventory() const override { return app_.inventory_.get(); }
    Uuid sharedRoot() const override { return app_.rlvShared_; }
    bool sharedFoldersReady() override { return app_.rlvSharedReady(secondsNow()); }
    bool folderContentsReady(std::span<const Uuid> folders) override
    {
        return app_.rlvLinksReady(folders);
    }
    float cameraFov() const override { return app_.camera_.fov(); }
    std::string activeGroup() const override { return app_.activeGroupName_; }

    void sit(const Uuid& object) override
    {
        const world::Object* o = app_.world_ ? findObject(*app_.world_, object) : nullptr;
        if(o && app_.session_)
        {
            log::info("[rlv] sitting on {}", object.toString());
            app_.session_->requestSit(o->region, o->id, {0.0f, 0.0f, 0.0f});
        }
    }
    void sitOnGround() override
    {
        log::info("[rlv] sitting on the ground");
        app_.agent_.sitOnGround();
    }
    void standUp() override
    {
        log::info("[rlv] standing up");
        app_.agent_.standUp();
    }
    // A look-at angle (radians clockwise from north, as @setrot's) as a
    // direction.
    static std::optional<protocol::Vector3> facing(std::optional<float> lookAt)
    {
        if(!lookAt)
        {
            return std::nullopt;
        }
        return protocol::Vector3{std::sin(*lookAt), std::cos(*lookAt), 0.0f};
    }
    void teleportTo(const glm::dvec3& global, std::optional<float> lookAt) override
    {
        if(!app_.session_)
        {
            return;
        }
        const uint64_t handle = regionAt(global);
        const glm::dvec3 local =
            global - glm::dvec3(static_cast<double>(handle >> 32),
                                static_cast<double>(handle & 0xFFFFFFFFu), 0.0);
        log::info("[rlv] teleporting to {:.0f}, {:.0f}, {:.0f} (global)", global.x, global.y,
                  global.z);
        app_.session_->teleportTo(
            handle,
            {static_cast<float>(local.x), static_cast<float>(local.y), static_cast<float>(local.z)},
            facing(lookAt));
    }
    void teleportTo(const std::string& region, const glm::vec3& position,
                    std::optional<float> lookAt) override
    {
        if(app_.session_)
        {
            log::info("[rlv] teleporting to {}/{}/{}/{}", region, position.x, position.y,
                      position.z);
            app_.session_->teleportTo(session::Location{region, position.x, position.y, position.z},
                                      facing(lookAt));
        }
    }
    void attach(std::span<const Attach> items) override
    {
        if(!app_.session_)
        {
            return;
        }
        const double now = secondsNow();
        std::vector<session::Session::InventoryObject> wear;
        for(const Attach& a : items)
        {
            const inventory::Item* item = app_.inventory_->item(a.item);
            if(!item)
            {
                log::warn("[inv] Not attaching {}: it isn't in the inventory as fetched",
                          a.item.toString());
                continue;
            }
            OutfitAttachments::Item o = OutfitAttachments::toAttach(*item);
            o.point = static_cast<uint8_t>(std::clamp(a.point, 0, 127));
            o.replace = a.replace;
            log::info("[inv] Attaching: {} ({}{})", app_.inventoryPath(item->id),
                      a.point ? rlv::attachPointName(a.point) : "where it was last",
                      a.replace ? ", replacing what's there" : "");
            wear.push_back(std::move(o));
            app_.currentOutfit_->attaching(item->id, now);
        }
        app_.session_->attachFromInventory(wear);
    }
    void detach(std::span<const Uuid> items) override
    {
        if(!app_.session_)
        {
            return;
        }
        const double now = secondsNow();
        std::vector<uint32_t> off;
        for(const Uuid& item : items)
        {
            if(const auto objects = app_.wornObjects_.find(item);
               objects != app_.wornObjects_.end())
            {
                off.insert(off.end(), objects->second.begin(), objects->second.end());
                app_.currentOutfit_->detaching(item, now);
                app_.outfit_->forget(item);
                log::info("[inv] Detaching: {}", app_.inventoryPath(item));
            }
            else
            {
                log::warn("[inv] Not detaching {}: it isn't worn", app_.inventoryPath(item));
            }
        }
        app_.session_->detach(off);
    }
    void wear(const Uuid& item, bool replace) override
    {
        log::info("[inv] Wearing: {}{}", app_.inventoryPath(item), replace ? "" : " (added)");
        app_.currentOutfit_->wear(item,
                                  replace ? CurrentOutfit::How::Replace : CurrentOutfit::How::Add);
    }
    void takeOff(const Uuid& item) override
    {
        log::info("[inv] Taking off: {}", app_.inventoryPath(item));
        app_.currentOutfit_->takeOff(item);
    }
    void setRotation(float radians) override
    {
        // From north, clockwise, to degrees from east, counter-clockwise.
        app_.agent_.setYaw(glm::degrees(glm::half_pi<float>() - radians));
        if(!app_.camera_.firstPerson() && !(app_.headset_ && app_.headset_->running()))
        {
            app_.cameraBehindAgent();
        }
    }
    void setCameraFov(float radians) override
    {
        if(!(app_.headset_ && app_.headset_->running()))
        {
            app_.camera_.setFov(radians);
        }
    }
    void setGroup(std::string_view name) override
    {
        if(!app_.session_)
        {
            return;
        }
        if(rlv::equalsIgnoringCase(name, "none"))
        {
            app_.session_->activateGroup(Uuid());
            return;
        }
        for(const auto& [id, group] : app_.groups_)
        {
            if(rlv::equalsIgnoringCase(group, name) || id.toString() == rlv::lowerCase(name))
            {
                log::info("[rlv] activating the group '{}'", group);
                app_.session_->activateGroup(id);
                return;
            }
        }
        log::info("[rlv] no group of ours called '{}'", name);
    }
    void setDayTime(float dayTime) override
    {
        if(dayTime < 0.0f)
        {
            app_.rlvDayTime_.reset();
            const double setting = app_.settings_->get(setting::kDayTime);
            app_.environment_->setDayPosition(
                setting < 0.0 ? std::nullopt : std::optional(static_cast<float>(setting)));
            return;
        }
        app_.rlvDayTime_ = dayTime;
        app_.environment_->setDayPosition(dayTime);
    }
    std::optional<float> dayTime() const override { return app_.rlvDayTime_; }
    std::string environmentValue(std::string_view name) const override
    {
        return rlv::readSkySetting(app_.environment_->sky(), name).value_or(std::string());
    }
    void setHoverHeight(float meters) override
    {
        // As the official viewer's hover height: to the region's
        // AgentPreferences, which moves us.
        const auto url =
            app_.session_ ? app_.session_->capability("AgentPreferences") : std::nullopt;
        if(!url)
        {
            log::info("[rlv] @adjustheight: the region doesn't take a hover height");
            return;
        }
        log::info("[rlv] hover height {:.3f} m", meters);
        llsd::Value body;
        body["hover_height"] = static_cast<double>(meters);
        net::HttpRequest request{.method = net::HttpMethod::Post, .url = std::string(*url)};
        request.headers.add("Content-Type", std::string(llsd::kXmlContentType));
        const std::string xml = llsd::toXml(body);
        request.body.assign(xml.begin(), xml.end());
        app_.http_->send(std::move(request),
                         [](net::HttpResponse&& r)
                         {
                             if(!r.ok())
                             {
                                 log::warn("[rlv] the hover height wasn't taken (HTTP {})",
                                           r.status);
                             }
                         });
    }
    std::optional<float> pelvisToFoot() const override
    {
        if(!app_.world_ || !app_.agentKey_ || !app_.avatars_)
        {
            return std::nullopt;
        }
        const world::Object* me =
            app_.world_->object(app_.agentKey_->region, app_.agentKey_->localId);
        return me ? std::optional(app_.avatars_->pelvisToFoot(*me)) : std::nullopt;
    }

private:
    App& app_;
};

void App::setRlv(bool on)
{
    if(on == (rlv_ != nullptr))
    {
        return;
    }
    if(on)
    {
        rlvHost_ = std::make_unique<RlvHost>(*this);
        rlv_ = std::make_unique<rlv::Engine>(*rlvHost_,
                                             std::format("{} {}", branding::kName, VIEWER_VERSION));
        rlv_->setBlacklist(settings_->get(setting::kRlvBlacklist));
        log::info("[rlv] on (RestrainedLove API {})", rlv::kVersion);
        return;
    }
    // Off: nothing restricted any more.
    rlv_.reset();
    rlvUndoEnvironment();
    camera_.setLimits(std::nullopt, std::nullopt, false);
    camera_.setFov(render::Camera{}.verticalFov);
    if(rlvDayTime_ && rlvHost_)
    {
        rlvHost_->setDayTime(-1.0f);
    }
    rlvHost_.reset();
    log::info("[rlv] off");
}

void App::rlvEndSession()
{
    if(rlv_)
    {
        rlv_->clear();
    }
    rlvUndoEnvironment();
    rlvOnGround_ = false;
    if(rlvDayTime_ && rlvHost_)
    {
        rlvHost_->setDayTime(-1.0f);
    }
    camera_.setLimits(std::nullopt, std::nullopt, false);
    camera_.setFov(render::Camera{}.verticalFov);
    rlvWorn_.clear();
    rlvPrims_.clear();
    rlvLocked_.clear();
    rlvMissing_.clear();
    rlvReattached_.clear();
    rlvWearing_.clear();
    rlvSelfKey_.reset();
    rlvShared_ = {};
    rlvSharedAt_ = -1e9;
    rlvSharedFetching_ = false;
    rlvSharedWait_ = false;
    rlvLinksFetching_.clear();
    rlvLinksFetched_.clear();
    rlvWasSitting_ = false;
    rlvSatOn_ = {};
    rlvStoodAt_.reset();
    rlvSatFrom_.reset();
    rlvCouldStand_ = true;
    rlvGifts_.clear();
    groups_.clear();
    activeGroupName_.clear();
    agentDataAsked_ = false;
}

void App::rlvTell(std::string_view text)
{
    log::info("[rlv] {}", text);
    localChat_.handle(ChatSource::System, ChatType::Normal, 1, Uuid(), Uuid(), "RLV",
                      std::string(text), nullptr, LocalChat::Clock::now());
}

bool App::rlvSharedReady(double now)
{
    if(!session_ || !inventoryBrowser_)
    {
        return true;
    }
    if(!ais_->available())
    {
        // Not before the region's capabilities (they come soon after
        // login); a grid without AISv3: what's known will do.
        const session::Region* main = session_->mainRegion();
        return main && main->capabilitiesReceived;
    }
    // Known: answered from what's known, fetched again now and then
    // meanwhile (it may be big). Not yet (or something was just given
    // into it): waited for.
    const bool known = rlvSharedAt_ >= 0.0 && !rlvSharedWait_;
    constexpr double kRefresh = 300.0;
    if(rlvSharedFetching_ || (known && now - rlvSharedAt_ < kRefresh))
    {
        return known;
    }
    const std::optional<Uuid> root = inventoryBrowser_->root();
    if(!root)
    {
        return known;
    }
    const InventoryBrowser::State state = inventoryBrowser_->open(*root);
    if(state == InventoryBrowser::State::Loading)
    {
        return known;
    }
    const inventory::Folder* shared = state == InventoryBrowser::State::Loaded
                                          ? rlv::findSharedRoot(*inventory_, *root)
                                          : nullptr;
    if(!shared)
    {
        if(rlvSharedAt_ < 0.0)
        {
            log::info("[rlv] no #RLV folder in the inventory");
        }
        rlvShared_ = {};
        rlvSharedAt_ = now;
        rlvSharedWait_ = false;
        return true;
    }
    rlvShared_ = shared->id;
    rlvSharedFetching_ = true;
    ais_->fetchChildren(shared->id.toString(), 10,
                        [this](bool ok, const inventory::Model::Merged&)
                        {
                            rlvSharedFetching_ = false;
                            rlvSharedAt_ = secondsNow();
                            rlvSharedWait_ = false;
                            if(!ok)
                            {
                                log::warn("[rlv] the #RLV folder couldn't be fetched");
                                return;
                            }
                            // What's under it (the reply counts links' targets too).
                            size_t folders = 0;
                            size_t items = 0;
                            std::vector<Uuid> open{rlvShared_};
                            while(!open.empty())
                            {
                                const Uuid f = open.back();
                                open.pop_back();
                                items += inventory_->items(f).size();
                                for(const inventory::Folder* child : inventory_->folders(f))
                                {
                                    folders++;
                                    open.push_back(child->id);
                                }
                            }
                            log::info(
                                "[rlv] the #RLV folder fetched: {} folders and {} items in it",
                                folders, items);
                        });
    return known;
}

bool App::rlvLinksReady(std::span<const Uuid> folders)
{
    if(!session_ || !ais_->available())
    {
        return true;
    }
    bool ready = true;
    for(const Uuid& folder : folders)
    {
        // Asked for once: links still not resolved then are broken.
        if(rlvLinksFetched_.contains(folder) || rlv::unknownLinks(*inventory_, folder) == 0)
        {
            continue;
        }
        ready = false;
        if(!rlvLinksFetching_.insert(folder).second)
        {
            continue;
        }
        const inventory::Folder* f = inventory_->folder(folder);
        log::info("[inv] Fetching what the links in '{}' point to",
                  f ? f->name : folder.toString());
        ais_->fetchLinks(folder.toString(),
                         [this, folder](bool ok, const inventory::Model::Merged&)
                         {
                             rlvLinksFetching_.erase(folder);
                             rlvLinksFetched_.insert(folder);
                             if(!ok)
                             {
                                 log::warn("[inv] The links in {} couldn't be fetched",
                                           folder.toString());
                             }
                         });
    }
    return ready;
}

void App::updateRlv()
{
    setRlv(settings_->get(setting::kRlv));
    if(!rlv_)
    {
        return;
    }
    const double now = secondsNow();
    rlv_->update(now);
    if(!session_ || session_->state() != session::SessionState::Connected || !world_)
    {
        return;
    }
    if(!agentDataAsked_)
    {
        session_->requestAgentData(); // the active group's name
        agentDataAsked_ = true;
    }
    // The shared folders, fetched once early (scripts ask soon after login).
    if(rlvSharedAt_ < 0.0 && !rlvSharedFetching_)
    {
        rlvSharedReady(now);
    }
    // Rules of objects that are gone, every 30 s (not while teleporting,
    // nor while what we wear is still arriving).
    if(now - rlvGarbageAt_ > 30.0 && session_->teleport().state == session::TeleportState::None &&
       agentKey_ && now - rlvSelfSince_ > 15.0)
    {
        rlvGarbageAt_ = now;
        std::unordered_set<Uuid> present;
        for(const auto& [key, object] : world_->objects())
        {
            present.insert(object.id);
        }
        rlv_->collectGarbage([&](const Uuid& id) { return present.contains(id); });
    }

    if(!rlv_->canFly() && agent_.flying())
    {
        agent_.setFlying(false);
    }
    if(!rlv_->canRun() && oscRunning_)
    {
        oscRunning_ = false;
        session_->setRunning(false);
    }

    // The camera: on the desktop only (a headset's view is the head's).
    if(!(headset_ && headset_->running()))
    {
        const rlv::CameraLimits limits = rlv_->camera();
        camera_.setLimits(limits.minDistance, limits.maxDistance, limits.locked);
        if(limits.maxDistance && *limits.maxDistance <= 0.0f)
        {
            if(!camera_.firstPerson() && agentKey_)
            {
                setFirstPerson(true);
            }
        }
        else if(limits.minDistance && *limits.minDistance > 0.0f && camera_.firstPerson())
        {
            setFirstPerson(false);
        }
        if(camera_.offAvatar() && !camera_.firstPerson() && originHandle_)
        {
            bool back = limits.locked;
            if(limits.maxDistance)
            {
                const auto here = agentGlobalPosition();
                const glm::dvec3 eye = globalPosition(*originHandle_, camera_.camera().position);
                back = back || (here && glm::distance(*here, eye) > *limits.maxDistance + 0.5);
            }
            if(back)
            {
                cameraBehindAgent();
            }
        }
        float fov = camera_.fov();
        if(limits.minFov)
        {
            fov = std::max(fov, *limits.minFov);
        }
        if(limits.maxFov)
        {
            fov = std::min(fov, *limits.maxFov);
        }
        camera_.setFov(fov);
    }

    rlvEnvironment(now);
    rlvSilhouettes();

    if(rlv_->inventoryHidden() && mainMenu_->tab() == "inventory")
    {
        mainMenu_->showTab("home");
        rlvTell("The inventory can't be opened now.");
    }

    // Sitting and standing up: scripts told, and @standtp's teleport back.
    const bool sat = sitting();
    if(!sat)
    {
        if(const auto here = agentGlobalPosition())
        {
            rlvStoodAt_ = here;
        }
    }
    if(sat != rlvWasSitting_)
    {
        if(sat)
        {
            rlvSatOn_ = rlvHost_->sittingOn();
            rlvSatFrom_ = rlvStoodAt_;
            rlv_->notify("sat object legally " + rlvSatOn_.toString());
        }
        else
        {
            rlv_->notify(std::format("unsat object {} {}", rlvCouldStand_ ? "legally" : "illegally",
                                     rlvSatOn_.toString()));
            const auto here = agentGlobalPosition();
            if(rlv_->standTeleport() && rlvSatFrom_ &&
               (!here || glm::distance(*here, *rlvSatFrom_) > 1.0))
            {
                log::info("[rlv] back to where we sat down from (@standtp)");
                rlvHost_->teleportTo(*rlvSatFrom_, std::nullopt);
            }
        }
        rlvWasSitting_ = sat;
    }
    // On the ground: its own notices (the simulator's ground sit).
    const bool onGround = sittingOnGround();
    if(onGround != rlvOnGround_)
    {
        rlv_->notify(
            onGround ? std::string("sat ground legally")
                     : std::format("unsat ground {}", rlvCouldStand_ ? "legally" : "illegally"));
        rlvOnGround_ = onGround;
    }
    rlvCouldStand_ = rlv_->canStand();
    updateRlvGifts(now);
}

void App::rlvOfferAnswered(const Offer& offer, bool accepted)
{
    constexpr int kFolderAsset = 8; // AT_CATEGORY
    if(!rlv_ ||
       (offer.kind != Offer::Kind::Inventory && offer.kind != Offer::Kind::ObjectInventory))
    {
        return;
    }
    constexpr std::string_view kPrefix = "#RLV/";
    const bool toShared = offer.assetType == kFolderAsset && offer.itemName.starts_with(kPrefix) &&
                          offer.itemName.size() > kPrefix.size() &&
                          offer.itemName[kPrefix.size()] == '~';
    const std::string name = toShared ? offer.itemName.substr(kPrefix.size()) : offer.itemName;
    if(!accepted)
    {
        rlv_->notify("declined inv_offer " + name);
        return;
    }
    // RestrainedLoveForbidGiveToRLV: left where it lands ("#RLV/~name" in
    // the root).
    if(!toShared || rlvShared_.isNull() || rlv_->forbidsGiveToShared())
    {
        rlv_->notify("accepted_in_inv inv_offer " + name);
        return;
    }
    // Someone's is ours already (its id known); an object's comes once
    // accepted.
    const Uuid folder = offer.kind == Offer::Kind::Inventory ? offer.item : Uuid();
    rlvGifts_.push_back({offer.itemName, folder, secondsNow()});
}

void App::updateRlvGifts(double now)
{
    if(rlvGifts_.empty() || !session_ || !inventoryBrowser_)
    {
        return;
    }
    const std::optional<Uuid> root = inventoryBrowser_->root();
    for(auto it = rlvGifts_.begin(); it != rlvGifts_.end();)
    {
        RlvGift& gift = *it;
        const std::string name = gift.given.substr(5); // without "#RLV/"
        if(now - gift.since > 60.0)
        {
            log::info("[rlv] '{}' didn't come; left where it is", gift.given);
            rlv_->notify("accepted_in_inv inv_offer " + name);
            it = rlvGifts_.erase(it);
            continue;
        }
        // An object's: looked for in the root every 2 s.
        if(gift.folder.isNull() && root && now - gift.lookedAt >= 2.0)
        {
            gift.lookedAt = now;
            for(const inventory::Folder* f : inventory_->folders(*root))
            {
                if(f->name == gift.given)
                {
                    gift.folder = f->id;
                }
            }
            if(gift.folder.isNull())
            {
                inventoryBrowser_->refresh(*root);
            }
        }
        if(gift.folder.isNull() || rlvShared_.isNull())
        {
            ++it;
            continue;
        }
        log::info("[rlv] '{}' put in #RLV as '{}'", gift.given, name);
        session_->updateInventoryFolder(gift.folder, rlvShared_, -1, name);
        if(const inventory::Folder* f = inventory_->folder(gift.folder))
        {
            inventory::Folder moved = *f;
            moved.parent = rlvShared_;
            moved.name = name;
            inventory_->put(std::move(moved));
        }
        rlvSharedWait_ = true; // fetched again (with what's in it) when next needed
        rlv_->notify("accepted_in_rlv inv_offer " + name);
        it = rlvGifts_.erase(it);
    }
}

void App::rlvLookAtWorn(double now)
{
    if(!world_ || !agentKey_)
    {
        return;
    }
    const world::Object* me = world_->object(agentKey_->region, agentKey_->localId);
    if(!me)
    {
        return;
    }
    // Our attachments (the prims on our avatar), and the prims of each.
    std::vector<rlv::WornAttachment> worn;
    std::unordered_map<uint32_t, size_t> roots;
    rlvPrims_.clear();
    for(const auto& [key, object] : world_->objects())
    {
        if(key.region != agentKey_->region || object.parentId != me->localId ||
           object.attachItemId.isNull())
        {
            continue;
        }
        roots[key.localId] = worn.size();
        rlvPrims_[object.id] = worn.size();
        worn.push_back(
            {object.attachItemId, object.id, avatar::attachmentPointFromState(object.state)});
    }
    for(const auto& [key, object] : world_->objects())
    {
        if(key.region != agentKey_->region)
        {
            continue;
        }
        if(const auto root = roots.find(object.parentId); root != roots.end())
        {
            rlvPrims_[object.id] = root->second;
        }
    }
    std::vector<rlv::WornWearable> wearing;
    for(const inventory::Item* item : currentOutfit_->wearables())
    {
        wearing.push_back({item->id, CurrentOutfit::wearableType(*item)});
    }

    // Our avatar new here (logged in, teleported, crossed): what it wears
    // is still arriving; only looked at once it's settled.
    if(!rlvSelfKey_ || *rlvSelfKey_ != *agentKey_)
    {
        rlvSelfKey_ = agentKey_;
        rlvSelfSince_ = now;
    }
    const bool settled = now - rlvSelfSince_ > 15.0;
    const auto has = [](const std::vector<rlv::WornAttachment>& list, const Uuid& item)
    {
        return std::ranges::any_of(list,
                                   [&](const rlv::WornAttachment& a) { return a.item == item; });
    };
    if(rlv_ && settled)
    {
        // Gone: legally if it could come off; if not, put back.
        for(const rlv::WornAttachment& old : rlvWorn_)
        {
            if(has(worn, old.item) || rlvMissing_.contains(old.item))
            {
                continue;
            }
            const std::string_view point = rlv::attachPointName(old.point);
            if(rlvLocked_[old.item])
            {
                rlv_->notify(std::format("detached illegally {}", point));
                rlvMissing_[old.item] = {old, now};
            }
            else
            {
                rlv_->notify(std::format("detached legally {}", point));
            }
        }
        // New: legally if it may be there; if not, taken off.
        for(const rlv::WornAttachment& a : worn)
        {
            if(has(rlvWorn_, a.item))
            {
                continue;
            }
            if(rlvMissing_.erase(a.item) > 0)
            {
                continue; // a locked one back
            }
            const std::string_view point = rlv::attachPointName(a.point);
            if(rlv_->canAttachAt(a.point) && rlv_->canWearItem(a.item))
            {
                rlv_->notify(std::format("attached legally {}", point));
            }
            else
            {
                rlv_->notify(std::format("attached illegally {}", point));
                if(const auto objects = wornObjects_.find(a.item); objects != wornObjects_.end())
                {
                    log::info("[inv] Detaching: {} (RLV: may not be worn on {}: {})",
                              inventoryPath(a.item), point,
                              rlv_->canAttachAt(a.point) ? "its folder's locked"
                                                         : "the point's locked");
                    session_->detach(objects->second);
                    outfit_->forget(a.item);
                }
            }
        }
        // Put back what was taken off while locked: a moment later, every
        // 10 s at most, for 30 s.
        for(auto it = rlvMissing_.begin(); it != rlvMissing_.end();)
        {
            const auto& [item, missing] = *it;
            if(has(worn, item) || now - missing.second > 30.0)
            {
                it = rlvMissing_.erase(it);
                continue;
            }
            double& tried = rlvReattached_[item];
            if(now - missing.second >= 2.0 && now - tried >= 10.0)
            {
                tried = now;
                log::info("[inv] Attaching: {} (RLV: it was locked; put back)",
                          inventoryPath(item));
                const rlv::Host::Attach again{item, missing.first.point, false};
                rlvHost_->attach(std::span(&again, 1));
            }
            ++it;
        }
        // Clothing (once the outfit is known: it isn't at first).
        if(!rlvWearing_.empty())
        {
            const auto wears = [](const std::vector<rlv::WornWearable>& list, const Uuid& item)
            {
                return std::ranges::any_of(list, [&](const rlv::WornWearable& w)
                                           { return w.item == item; });
            };
            for(const rlv::WornWearable& w : wearing)
            {
                if(!wears(rlvWearing_, w.item))
                {
                    rlv_->notify(std::format("worn legally {}", rlv::wearableName(w.type)));
                }
            }
            for(const rlv::WornWearable& w : rlvWearing_)
            {
                if(!wears(wearing, w.item))
                {
                    rlv_->notify(std::format("unworn legally {}", rlv::wearableName(w.type)));
                }
            }
        }
    }
    rlvWorn_ = std::move(worn);
    rlvWearing_ = std::move(wearing);
    rlvLocked_.clear();
    for(const rlv::WornAttachment& a : rlvWorn_)
    {
        rlvLocked_[a.item] = rlv_ && !rlv_->canDetach(a);
    }
}

void App::hearChat(const protocol::CircuitEvent& event)
{
    const auto now = LocalChat::Clock::now();
    // Someone saying our name (what they said as we hear it).
    const auto heard = [&](const auto& data, std::string_view text)
    {
        const bool spoken = data.ChatType == ChatType::Whisper ||
                            data.ChatType == ChatType::Normal || data.ChatType == ChatType::Shout;
        if(data.SourceType == ChatSource::Agent && spoken)
        {
            noticeMention(data.SourceID, text);
        }
    };
    if(!rlv_)
    {
        if(const auto said = event.decode<protocol::msg::ChatFromSimulator>())
        {
            heard(said->ChatData, protocol::toString(said->ChatData.Message));
        }
        localChat_.handle(event, *avatarNames_, now);
        return;
    }
    const auto m = event.decode<protocol::msg::ChatFromSimulator>();
    if(!m)
    {
        return;
    }
    const auto& c = m->ChatData;
    std::string text = protocol::toString(c.Message);
    std::string name = protocol::toString(c.FromName);
    // An object's commands, said to us alone.
    if(c.ChatType == ChatType::Owner && c.SourceType == ChatSource::Object &&
       rlv_->handleOwnerSay(c.SourceID, name, text))
    {
        return;
    }
    const auto* login = session_ ? session_->login() : nullptr;
    const Uuid self = login ? login->agentId : Uuid();
    AvatarNames* names = avatarNames_.get();
    const bool agent = c.SourceType == ChatSource::Agent;
    const bool typing = c.ChatType == ChatType::StartTyping || c.ChatType == ChatType::StopTyping;
    if(agent && !typing && c.SourceID != self)
    {
        const bool emote = text.starts_with("/me ") || text.starts_with("/me'");
        if(emote ? !rlv_->canSeeEmote(c.SourceID) : !rlv_->canHearChat(c.SourceID))
        {
            if(emote)
            {
                return;
            }
            text = "...";
        }
    }
    if(rlv_->namesHidden())
    {
        if(agent && rlv_->namesHidden(c.SourceID))
        {
            name = rlv::Engine::dummyName(c.SourceID);
            names = nullptr;
        }
        else if(!agent)
        {
            name = rlvCensorNames(std::move(name)); // "Ann's collar"
        }
        text = rlvCensorNames(std::move(text));
    }
    if(rlv_->locationHidden())
    {
        text = rlvCensorLocation(std::move(text));
        name = rlvCensorLocation(std::move(name));
    }
    heard(c, text);
    localChat_.handle(c.SourceType, c.ChatType, c.Audible, c.SourceID, c.OwnerID, std::move(name),
                      std::move(text), names, now);
}

std::string App::rlvCensorLocation(std::string text) const
{
    if(!rlv_ || !session_)
    {
        return text;
    }
    const auto replace = [&](const std::string& name, std::string_view with)
    {
        if(name.size() < 3)
        {
            return;
        }
        // Ignoring case (as people write them).
        std::string lower = rlv::lowerCase(text);
        const std::string wanted = rlv::lowerCase(name);
        for(size_t at = lower.find(wanted); at != std::string::npos;
            at = lower.find(wanted, at + with.size()))
        {
            text.replace(at, name.size(), with);
            lower.replace(at, name.size(), with);
        }
    };
    if(const auto& parcel = parcel_.parcel())
    {
        replace(parcel->name, "(Parcel hidden)");
    }
    for(const auto& [circuit, region] : session_->regions())
    {
        replace(region->name, "(Region hidden)");
    }
    return text;
}

std::string App::rlvCensorNames(std::string text) const
{
    if(!rlv_ || !world_)
    {
        return text;
    }
    const auto replace = [&](const std::string& name, const std::string& with)
    {
        if(name.size() < 3)
        {
            return;
        }
        for(size_t at = text.find(name); at != std::string::npos;
            at = text.find(name, at + with.size()))
        {
            text.replace(at, name.size(), with);
        }
    };
    for(const world::ObjectKey& key : world_->avatarKeys())
    {
        const world::Object* avatar = world_->object(key.region, key.localId);
        if(!avatar || !rlv_->namesHidden(avatar->id))
        {
            continue;
        }
        const std::string dummy = rlv::Engine::dummyName(avatar->id);
        if(const AvatarName* name = avatarNames_->get(avatar->id))
        {
            replace(name->completeName(), dummy);
            replace(name->displayName, dummy);
            replace(name->userName(), dummy);
        }
        if(!avatar->firstName.empty())
        {
            const bool resident = avatar->lastName.empty() || avatar->lastName == "Resident";
            replace(resident ? avatar->firstName : avatar->firstName + " " + avatar->lastName,
                    dummy);
        }
    }
    return text;
}

void App::sayChat(std::string_view text, int32_t channel, uint8_t type)
{
    if(!session_)
    {
        return;
    }
    if(!rlv_)
    {
        session_->say(text, channel, type);
        return;
    }
    const auto said = rlv_->filterChat(text, channel, type);
    if(said.empty())
    {
        rlvTell(channel == 0 ? "You can't chat at the moment."
                             : std::format("You can't chat on channel {} at the moment.", channel));
    }
    for(const rlv::Engine::Chat& c : said)
    {
        session_->say(c.text, c.channel, c.type);
    }
}

bool App::rlvInstantMessage(const protocol::msg::ImprovedInstantMessage& im)
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(!rlv_ || !login)
    {
        return false;
    }
    const Uuid self = login->agentId;
    const Uuid from = im.AgentData.AgentID;
    const auto& b = im.MessageBlock;
    if(from == self)
    {
        return false;
    }
    const std::string name = protocol::toString(b.FromAgentName);
    switch(b.Dialog)
    {
    case ImDialog::NothingSpecial:
    {
        if(b.FromGroup)
        {
            return false;
        }
        // "@version" from someone: answered, not shown.
        if(const auto answer = rlv_->handleInstantMessage(protocol::toString(b.Message)))
        {
            log::info("[rlv] '{}' asked for our version", name);
            session_->sendInstantMessage(from, directSession(self, from), ImDialog::NothingSpecial,
                                         *answer);
            return true;
        }
        if(!rlv_->canReceiveIm(from))
        {
            log::info("[rlv] an instant message from '{}' wasn't shown", name);
            session_->sendInstantMessage(from, directSession(self, from),
                                         ImDialog::BusyAutoResponse, rlv::Engine::kImUnread);
            return true;
        }
        return false;
    }
    case ImDialog::TypingStart:
    case ImDialog::TypingStop:
        return !rlv_->canReceiveIm(from);
    case ImDialog::SessionSend:
    {
        const ImConversation* c = ims_->find(b.ID);
        return !rlv_->canReceiveIm(from, c && !c->name.empty() ? c->name : std::string("(group)"));
    }
    case ImDialog::LureUser:
    {
        const double now = secondsNow();
        if(rlv_->acceptsLure(from))
        {
            rlvTell(std::format("Teleported by {} (they may without asking).", name));
            OfferAnswer a;
            a.lure = b.ID;
            offerAnswers_.push_back({std::move(a), now});
            return true;
        }
        if(rlv_->refusesLure(from))
        {
            rlvTell(std::format("A teleport offered by {} was refused: teleports are restricted.",
                                name));
            session_->sendInstantMessage(from, b.ID, ImDialog::LureDeclined, "");
            return true;
        }
        return false;
    }
    case ImDialog::TeleportRequest:
    {
        if(rlv_->acceptsTeleportRequest(from))
        {
            rlvTell(
                std::format("{} was offered a teleport (they may ask without asking us).", name));
            OfferAnswer a;
            a.offerTeleportTo = from;
            offerAnswers_.push_back({std::move(a), secondsNow()});
            return true;
        }
        if(rlv_->refusesTeleportRequest(from))
        {
            rlvTell(std::format("{} asked to be offered a teleport: refused.", name));
            session_->sendInstantMessage(from, directSession(self, from),
                                         ImDialog::BusyAutoResponse,
                                         "The Resident you asked can't receive teleport requests "
                                         "at the moment.");
            return true;
        }
        return false;
    }
    default:
        return false;
    }
}

bool App::rlvPermissions(uint64_t region, const protocol::msg::ScriptQuestion& question)
{
    // Attaching (llAttachToAvatar) and taking controls, alone or together.
    constexpr int32_t kTakeControls = 0x4;
    constexpr int32_t kAttach = 0x20;
    const int32_t asked = question.Data.Questions;
    if(!rlv_ || !session_ || asked == 0 || (asked & ~(kTakeControls | kAttach)) != 0)
    {
        return false;
    }
    // Refusing (the deprecated @denypermission) comes before granting.
    if(rlv_->deniesPermissions())
    {
        log::info("[rlv] permissions {:#x} refused to '{}' without asking", asked,
                  protocol::toString(question.Data.ObjectName));
        session_->answerScriptPermissions(region, question.Data.TaskID, question.Data.ItemID, 0);
        return true;
    }
    if(!rlv_->acceptsPermissions())
    {
        return false;
    }
    log::info("[rlv] permissions {:#x} granted to '{}' without asking", asked,
              protocol::toString(question.Data.ObjectName));
    session_->answerScriptPermissions(region, question.Data.TaskID, question.Data.ItemID, asked);
    return true;
}

CurrentOutfit::Holds App::rlvOutfitHolds()
{
    if(!rlv_)
    {
        return {};
    }
    CurrentOutfit::Holds holds;
    holds.keep = [this](const inventory::Item& item)
    {
        if(CurrentOutfit::isWearable(item))
        {
            return !rlv_->canTakeOff(CurrentOutfit::wearableType(item)) ||
                   !rlv_->canRemoveItem(item.id);
        }
        return rlvLocked_[item.id];
    };
    holds.allowed = [this](const inventory::Item& item)
    {
        if(CurrentOutfit::isWearable(item))
        {
            return rlv_->canWear(CurrentOutfit::wearableType(item)) && rlv_->canWearItem(item.id);
        }
        return rlv_->canWearItem(item.id) && rlv_->canAttachAt(0);
    };
    return holds;
}

void App::rlvEnvironment(double now)
{
    // What scripts set over the sky, laid on it as it's worked out.
    const bool edited = !rlv_->environment().empty();
    if(edited != rlvSkyEdited_)
    {
        rlvSkyEdited_ = edited;
        if(edited)
        {
            environment_->setSkyEdit(
                [this](environment::SkySettings& sky)
                {
                    if(rlv_)
                    {
                        rlv::applySkySettings(sky, rlv_->environment());
                    }
                });
        }
        else
        {
            environment_->setSkyEdit({});
        }
    }
    // Their preset: a sky of ours by name, once it's found.
    const std::string& wanted = rlv_->skyPreset();
    if(wanted != rlvPresetShown_)
    {
        if(wanted.empty())
        {
            rlvPresetShown_.clear();
            rlvRestoreSky();
        }
        else
        {
            if(rlvPresetAskedAt_ < 0.0)
            {
                rlvPresetAskedAt_ = now;
            }
            if(const auto asset = rlvFindSky(wanted))
            {
                log::info("[rlv] the sky preset '{}'", wanted);
                environment_->setSkyAsset(*asset);
                rlvPresetShown_ = wanted;
                rlvPresetAskedAt_ = -1.0;
            }
            else if(now - rlvPresetAskedAt_ > 20.0)
            {
                log::info("[rlv] no sky called '{}' in the inventory's Settings folder", wanted);
                rlvPresetShown_ = wanted; // not looked for again
                rlvPresetAskedAt_ = -1.0;
            }
        }
    }
    // @setenv: the Settings tab's sky and time wait; once it's lifted,
    // they're as set (unless a script's are in effect).
    const bool blocked = !rlv_->canChangeEnvironment();
    if(blocked != rlvEnvironmentBlocked_)
    {
        rlvEnvironmentBlocked_ = blocked;
        if(!blocked && !rlvDayTime_ && rlvPresetShown_.empty())
        {
            applySettings(
                {std::string(setting::kDayTime.name), std::string(setting::kSkyAsset.name)});
        }
    }
}

std::optional<Uuid> App::rlvFindSky(const std::string& name)
{
    constexpr int kSettingsAsset = 56; // AT_SETTINGS, and its folder type
    constexpr uint32_t kSkySettings = 0;
    const std::optional<Uuid> root = inventoryBrowser_ ? inventoryBrowser_->root() : std::nullopt;
    if(!root || inventoryBrowser_->open(*root) != InventoryBrowser::State::Loaded)
    {
        return std::nullopt;
    }
    const inventory::Folder* settings = inventory_->folderOfType(kSettingsAsset);
    if(!settings)
    {
        return std::nullopt;
    }
    // Through it and its folders (each asked for the first time).
    std::vector<Uuid> open{settings->id};
    while(!open.empty())
    {
        const Uuid folder = open.back();
        open.pop_back();
        if(inventoryBrowser_->open(folder) != InventoryBrowser::State::Loaded)
        {
            continue;
        }
        for(const inventory::Item* link : inventory_->items(folder))
        {
            const inventory::Item* item = inventory_->resolve(link->id);
            if(item && item->type == kSettingsAsset && (item->flags & 0xff) == kSkySettings &&
               rlv::equalsIgnoringCase(item->name, name))
            {
                return item->assetId;
            }
        }
        for(const inventory::Folder* child : inventory_->folders(folder))
        {
            open.push_back(child->id);
        }
    }
    return std::nullopt;
}

void App::rlvRestoreSky()
{
    const Uuid sky = settings_->get(setting::kSkyAsset);
    environment_->setSkyAsset(sky.isNull() ? std::nullopt : std::optional(sky));
}

void App::rlvUndoEnvironment()
{
    if(rlvSkyEdited_)
    {
        environment_->setSkyEdit({});
        rlvSkyEdited_ = false;
    }
    if(!rlvPresetShown_.empty())
    {
        rlvPresetShown_.clear();
        rlvRestoreSky();
    }
    rlvPresetAskedAt_ = -1.0;
    if(rlvDayTime_)
    {
        rlvDayTime_.reset();
        const double day = settings_->get(setting::kDayTime);
        environment_->setDayPosition(day < 0.0 ? std::nullopt
                                               : std::optional(static_cast<float>(day)));
    }
    rlvEnvironmentBlocked_ = false;
    if(avatars_)
    {
        avatars_->setSilhouettes({});
    }
}

void App::rlvSilhouettes()
{
    // @camavdist: everyone further from us than that, black.
    std::unordered_set<Uuid> far;
    const auto distance = rlv_->silhouetteDistance();
    const world::Object* me =
        agentKey_ ? world_->object(agentKey_->region, agentKey_->localId) : nullptr;
    if(distance && avatars_ && me && originHandle_)
    {
        const glm::vec3 here(avatars_->rootFrame(*me, *world_, *originHandle_)[3]);
        for(const world::ObjectKey& key : world_->avatarKeys())
        {
            const world::Object* avatar = world_->object(key.region, key.localId);
            if(!avatar || avatar == me)
            {
                continue;
            }
            const glm::vec3 there(avatars_->rootFrame(*avatar, *world_, *originHandle_)[3]);
            if(glm::distance(here, there) > *distance)
            {
                far.insert(avatar->id);
            }
        }
    }
    if(avatars_ && (!far.empty() || rlvHadSilhouettes_))
    {
        avatars_->setSilhouettes(far);
        rlvHadSilhouettes_ = !far.empty();
    }
}

void App::rlvBlankTextures(render::Scene& scene)
{
    const auto texture = rlv_ && session_ ? rlv_->worldTexture() : std::nullopt;
    if(!texture)
    {
        return;
    }
    // Gray (the stand-in while a texture loads), or the script's texture.
    const render::GpuTexture* shown = texture->isNull() ? nullptr : textures_->get(*texture);
    for(render::ObjectDraw& draw : scene.objects)
    {
        if(draw.worn || draw.hud)
        {
            continue;
        }
        if(auto* m = std::get_if<render::BlinnPhongMaterial>(&draw.material))
        {
            m->diffuse = shown;
            m->diffuseLoading = !shown;
        }
        else if(auto* p = std::get_if<render::PbrMaterial>(&draw.material))
        {
            p->albedo = shown;
            p->albedoLoading = !shown;
        }
    }
    // The ground plain (white: its textures are arrays, not one).
    for(render::TerrainDraw& t : scene.terrain)
    {
        if(auto* m = std::get_if<render::TerrainBlinnPhongMaterial>(&t.material))
        {
            m->diffuseLayers = nullptr;
        }
        else if(auto* p = std::get_if<render::TerrainPbrMaterial>(&t.material))
        {
            p->albedoLayers = nullptr;
        }
    }
}

void App::rlvSight(render::Scene& scene) const
{
    scene.sight = {};
    scene.resolutionDivisor = rlv_ && session_ ? rlv_->resolutionDivisor() : 1;
    const auto sight = rlv_ && session_ ? rlv_->sight() : std::nullopt;
    if(!sight)
    {
        return;
    }
    // Around our head: the eyes in first person and in a headset, else the
    // point the camera looks at (behind which it's kept, inside the fog).
    const bool eyes = camera_.firstPerson() || (headset_ && headset_->running());
    scene.sight.enabled = true;
    scene.sight.center = eyes ? scene.camera.position : scene.camera.target;
    scene.sight.minDistance = sight->minDistance;
    scene.sight.maxDistance = sight->maxDistance;
    scene.sight.minAlpha = sight->minAlpha;
    scene.sight.maxAlpha = sight->maxAlpha;
    scene.sight.color = sight->color;
}

void App::rlvHideFarLabels(render::Scene& scene) const
{
    if(!scene.sight.enabled)
    {
        return;
    }
    const float limit = scene.sight.minDistance;
    std::erase_if(
        scene.labels, [&](const render::Label& label)
        { return !label.hud && glm::distance(label.position, scene.sight.center) > limit; });
}

bool App::rlvTeleport(rlv::Teleport kind)
{
    if(!rlv_ || rlv_->canTeleport(kind))
    {
        return true;
    }
    rlvTell("Teleporting there is restricted at the moment.");
    return false;
}

bool App::rlvTouch(const PointerController::Hover& hover)
{
    if(!rlv_ || !world_ || !originHandle_)
    {
        return true;
    }
    const world::Object* o = world_->object(hover.key.region, hover.key.localId);
    if(!o)
    {
        return true;
    }
    const world::Object& root = ObjectView::linkRoot(*o, *world_);
    rlv::TouchTarget t;
    t.object = o->id;
    t.root = root.id;
    t.hud = hover.hud;
    t.attachment = hover.attachment;
    if(hover.attachment)
    {
        const world::Object* wearer =
            root.parentId != 0 ? world_->object(root.region, root.parentId) : nullptr;
        t.wearer = wearer ? wearer->id : Uuid();
        const auto* login = session_ ? session_->login() : nullptr;
        t.ours = login && t.wearer == login->agentId;
    }
    if(!hover.hud)
    {
        const auto here = session_ ? agentGlobalPosition() : std::nullopt;
        const glm::dvec3 there = globalPosition(*originHandle_, hover.hit.position);
        t.distance = here ? static_cast<float>(glm::distance(*here, there)) : 0.0f;
    }
    if(rlv_->canTouch(t))
    {
        return true;
    }
    rlvTell("Touching that is restricted at the moment.");
    return false;
}

bool App::rlvSit(const world::Object& object)
{
    if(!rlv_)
    {
        return true;
    }
    const auto here = agentGlobalPosition();
    const auto there = rlvHost_->objectPosition(object.id);
    const float distance = here && there ? static_cast<float>(glm::distance(*here, *there)) : 0.0f;
    if(rlv_->canSitOn(distance))
    {
        return true;
    }
    rlvTell(rlv_->canSit() ? "That's too far away to sit on at the moment."
                           : "Sitting down is restricted at the moment.");
    return false;
}

bool App::rlvStand()
{
    if(!rlv_ || rlv_->canStand())
    {
        return true;
    }
    rlvTell("Standing up is restricted at the moment.");
    return false;
}

bool App::rlvInventoryAction(const MainMenu::InventoryAction& action)
{
    if(!rlv_)
    {
        return true;
    }
    using Kind = MainMenu::InventoryAction::Kind;
    const inventory::Item* item = inventory_->item(action.item);
    const auto removable = [&](int type)
    {
        return std::ranges::all_of(
            rlvWearing_, [&](const rlv::WornWearable& w)
            { return w.type != type || (rlv_->canTakeOff(type) && rlv_->canRemoveItem(w.item)); });
    };
    bool ok = true;
    switch(action.kind)
    {
    case Kind::Attach:
        ok = item && rlv_->canWearItem(item->id) && rlv_->canAttachAt(0);
        break;
    case Kind::Wear:
    case Kind::Add:
    {
        const int type = item ? CurrentOutfit::wearableType(*item) : -1;
        ok = item && rlv_->canWear(type) && rlv_->canWearItem(item->id);
        if(ok && (action.kind == Kind::Wear || rlv::isBodyPart(type)))
        {
            ok = removable(type); // what it replaces comes off
        }
        break;
    }
    case Kind::TakeOff:
        ok = item && rlv_->canTakeOff(CurrentOutfit::wearableType(*item)) &&
             rlv_->canRemoveItem(item->id);
        break;
    case Kind::Detach:
        ok = std::ranges::all_of(rlvWorn_, [&](const rlv::WornAttachment& a)
                                 { return a.item != action.item || rlv_->canDetach(a); });
        break;
    case Kind::WearOutfit:
        break; // what's locked stays on (rlvOutfitHolds)
    case Kind::Teleport:
        break; // @tplm: rlvTeleport, with its own notice
    }
    if(!ok)
    {
        // The item's name (a worn object's own, if its item isn't fetched).
        std::string name = item ? item->name : std::string();
        if(name.empty() && world_)
        {
            for(const rlv::WornAttachment& a : rlvWorn_)
            {
                const auto info =
                    a.item == action.item ? rlvPrims_.find(a.object) : rlvPrims_.end();
                if(info == rlvPrims_.end())
                {
                    continue;
                }
                if(const auto objects = wornObjects_.find(a.item);
                   objects != wornObjects_.end() && !objects->second.empty() && agentKey_)
                {
                    if(const ObjectInfo* o = objectProperties_.get(
                           *session_, agentKey_->region, objects->second.front(), a.object))
                    {
                        name = o->name;
                    }
                }
            }
        }
        rlvTell(name.empty()
                    ? std::string("That's locked: it can't be changed at the moment.")
                    : std::format("'{}' is locked: it can't be changed at the moment.", name));
    }
    return ok;
}

} // namespace viewer
