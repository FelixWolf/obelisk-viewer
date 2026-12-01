#include "Rlv.hpp"
#include "RlvEnvironment.hpp"
#include "RlvFolders.hpp"

#include <doctest/doctest.h>

#include <format>
#include <string>
#include <vector>

using namespace viewer;
using namespace viewer::rlv;

namespace
{

Uuid id(int n)
{
    return *Uuid::parse(std::format("00000000-0000-4000-8000-{:012}", n));
}

const Uuid kSelf = id(1);
const Uuid kCollar = id(10); // an attachment of ours (its root prim)
const Uuid kCollarChild = id(11);
const Uuid kGag = id(12);
const Uuid kAnn = id(20);
const Uuid kBob = id(21);
const Uuid kRoot = id(100); // the inventory's
const Uuid kShared = id(101);

// What the engine asked for and was told, and a world to ask about.
struct FakeHost : Host
{
    std::vector<std::pair<int32_t, std::string>> replies;
    std::vector<std::string> told;
    Uuid sitOn;
    bool seated = false;
    glm::dvec3 here{128.0, 128.0, 20.0};
    std::map<Uuid, glm::dvec3> positions;
    std::vector<WornAttachment> worn;
    std::vector<WornWearable> wearing;
    inventory::Model model;
    Uuid shared = kShared;
    bool ready = true;
    std::optional<float> day;

    std::vector<Uuid> satOn;
    int stood = 0;
    int groundSits = 0;
    std::vector<std::string> teleports;
    std::vector<Attach> attached;
    std::vector<Uuid> detached;
    std::vector<std::pair<Uuid, bool>> wore;
    std::vector<Uuid> tookOff;
    std::optional<float> rotation;
    int changes = 0;

    void reply(int32_t channel, std::string_view text) override
    {
        replies.emplace_back(channel, std::string(text));
    }
    void tell(std::string_view text) override { told.emplace_back(text); }
    Uuid self() const override { return kSelf; }
    Uuid sittingOn() const override { return sitOn; }
    bool sitting() const override { return seated; }
    std::optional<glm::dvec3> agentPosition() const override { return here; }
    std::optional<glm::dvec3> objectPosition(const Uuid& object) const override
    {
        const auto it = positions.find(object);
        return it == positions.end() ? std::nullopt : std::optional(it->second);
    }
    std::vector<WornAttachment> attachments() const override { return worn; }
    std::vector<WornWearable> wearables() const override { return wearing; }
    std::optional<WornAttachment> attachmentOf(const Uuid& prim) const override
    {
        const Uuid root = prim == kCollarChild ? kCollar : prim;
        for(const WornAttachment& a : worn)
        {
            if(a.object == root)
            {
                return a;
            }
        }
        return std::nullopt;
    }
    const inventory::Model* inventory() const override { return &model; }
    Uuid sharedRoot() const override { return shared; }
    bool sharedFoldersReady() override { return ready; }
    float cameraFov() const override { return 1.0f; }
    std::string activeGroup() const override { return "Builders"; }
    void sit(const Uuid& object) override { satOn.push_back(object); }
    void sitOnGround() override { groundSits++; }
    void standUp() override { stood++; }
    void teleportTo(const glm::dvec3& global, std::optional<float>) override
    {
        teleports.push_back(std::format("{} {} {}", global.x, global.y, global.z));
    }
    void teleportTo(const std::string& region, const glm::vec3& p, std::optional<float>) override
    {
        teleports.push_back(std::format("{}/{}/{}/{}", region, p.x, p.y, p.z));
    }
    void attach(std::span<const Attach> items) override
    {
        attached.insert(attached.end(), items.begin(), items.end());
    }
    void detach(std::span<const Uuid> items) override
    {
        detached.insert(detached.end(), items.begin(), items.end());
    }
    void wear(const Uuid& item, bool replace) override { wore.emplace_back(item, replace); }
    void takeOff(const Uuid& item) override { tookOff.push_back(item); }
    void setRotation(float radians) override { rotation = radians; }
    void setCameraFov(float) override {}
    void setGroup(std::string_view) override {}
    void setDayTime(float t) override { day = t; }
    std::optional<float> dayTime() const override { return day; }
    void restrictionsChanged() override { changes++; }
    std::string preset;
    std::optional<float> hover;
    std::optional<float> legs = 0.9f;
    void setSkyPreset(std::string_view name) override { preset = name; }
    std::string environmentValue(std::string_view name) const override
    {
        return rlv::readSkySetting(environment::SkySettings{}, name).value_or("");
    }
    void setHoverHeight(float meters) override { hover = meters; }
    std::optional<float> pelvisToFoot() const override { return legs; }
};

inventory::Item item(int n, const Uuid& parent, std::string name, int type, uint32_t flags = 0)
{
    inventory::Item i;
    i.id = id(n);
    i.parent = parent;
    i.name = std::move(name);
    i.type = type;
    i.flags = flags;
    return i;
}

void folder(inventory::Model& model, int n, const Uuid& parent, std::string name)
{
    model.put(inventory::Folder{id(n), parent, std::move(name), -1, 1, {}});
}

// #RLV
//   Restraints
//     Cuffs: "left cuff (l forearm)", "right cuff (r forearm)"
//     Collar: "collar (neck)"
//   Jewelry/Gold (one folder, a slash in its name): "ring"
//   Shoes: "shoe base", pants (clothing), "left shoe (left foot)/" (a
//   no-modify item's folder): "left shoe"
//   .hidden
void sharedFolders(inventory::Model& model)
{
    model.put(inventory::Folder{kRoot, Uuid(), "My Inventory", 8, 1, {}});
    model.put(inventory::Folder{kShared, kRoot, "#RLV", -1, 1, {}});
    folder(model, 200, kShared, "Restraints");
    folder(model, 201, id(200), "Cuffs");
    folder(model, 202, id(200), "Collar");
    folder(model, 203, kShared, "Jewelry/Gold");
    folder(model, 204, kShared, "Shoes");
    folder(model, 205, id(204), "left shoe (left foot)");
    folder(model, 206, kShared, ".hidden");
    model.put(item(300, id(201), "left cuff (l forearm)", inventory::kObject));
    model.put(item(301, id(201), "right cuff (r forearm)", inventory::kObject));
    model.put(item(302, id(202), "collar (neck)", inventory::kObject));
    model.put(item(303, id(203), "ring", inventory::kObject));
    model.put(item(304, id(204), "shoe base", inventory::kObject));
    model.put(item(305, id(204), "jeans", inventory::kClothingAsset, 5)); // pants
    model.put(item(306, id(205), "left shoe", inventory::kObject));
}

} // namespace

TEST_CASE("RLV commands are parsed")
{
    const auto c = parseCommands("Detach=n,sendim:abc=add,clear,tpto:Region Name/1/2/3=FORCE");
    REQUIRE(c.size() == 4);
    CHECK(c[0].behaviour == "detach");
    CHECK(c[0].option.empty());
    CHECK(c[0].param == "n");
    CHECK(c[1].behaviour == "sendim");
    CHECK(c[1].option == "abc");
    CHECK(c[1].param == "add");
    CHECK(c[2].behaviour == "clear");
    CHECK(c[2].param.empty());
    CHECK(c[3].option == "Region Name/1/2/3");
    CHECK(c[3].param == "force");
}

TEST_CASE("RLV attachment points and layers by name")
{
    CHECK(attachPointByName("Chest") == 1);
    CHECK(attachPointByName("root") == 40);
    CHECK(attachPointByName("avatar center") == 40);
    CHECK(attachPointName(21) == "l forearm");
    CHECK_FALSE(attachPointByName("elbow"));
    CHECK(attachPointInName("left cuff (l forearm)") == 21);
    // The longest name in it: "alt left ear" over "left ear".
    CHECK(attachPointInName("Alt Left Ear stud") == 48);
    // "(center)" over "center 2" contained elsewhere.
    CHECK(attachPointInName("center 2 thing (center)") == 35);
    CHECK_FALSE(attachPointInName("ring"));
    CHECK(wearableByName("Pants") == 5);
    CHECK(wearableName(15) == "physics");
    CHECK(outfitOrder().size() == 16);
}

TEST_CASE("RLV only takes owner says starting with @")
{
    FakeHost host;
    Engine rlv(host, "Test 1.0");
    CHECK_FALSE(rlv.handleOwnerSay(kCollar, "Collar", "hello"));
    CHECK(rlv.handleOwnerSay(kCollar, "Collar", "@sendchat=n"));
    CHECK(host.changes == 1);
    CHECK(rlv.filterChat("hello", 0, 1).empty());
}

TEST_CASE("RLV versions answer on their channel")
{
    FakeHost host;
    Engine rlv(host, "Test 1.0");
    rlv.handleOwnerSay(kCollar, "Collar", "@versionnum=123,versionnew=-45,version=0");
    REQUIRE(host.replies.size() == 2);
    CHECK(host.replies[0] == std::pair<int32_t, std::string>{123, "2092900"});
    CHECK(host.replies[1].first == -45);
    CHECK(host.replies[1].second == "RestrainedLove viewer v2.9.29.0 (Test 1.0)");
    CHECK(rlv.handleInstantMessage("@version")->starts_with("RestrainedLove viewer"));
    CHECK_FALSE(rlv.handleInstantMessage("hello"));
}

TEST_CASE("RLV rules are kept per object, cleared and reported")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Collar", "@tploc=n,tplure=n,sittp=n,detach=n");
    rlv.handleOwnerSay(kGag, "Gag", "@sendim=n,tploc=n");
    rlv.handleOwnerSay(kCollar, "Collar", "@getstatus:tpl=1");
    REQUIRE(host.replies.size() == 1);
    CHECK(host.replies[0].second == "/tploc/tplure");
    rlv.handleOwnerSay(kCollar, "Collar", "@getstatusall:;#=2");
    CHECK(host.replies[1].second == "#tploc#tplure#sittp#detach#sendim");

    // Both hold tploc: lifted only when both lift it.
    CHECK_FALSE(rlv.canTeleport(Teleport::Location));
    rlv.handleOwnerSay(kGag, "Gag", "@clear");
    CHECK_FALSE(rlv.canTeleport(Teleport::Location));
    rlv.handleOwnerSay(kCollar, "Collar", "@clear=tp");
    CHECK(rlv.canTeleport(Teleport::Location));
}

TEST_CASE("RLV @clear with a filter takes what contains it")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Collar", "@tploc=n,sittp=n,detach=n");
    rlv.handleOwnerSay(kCollar, "Collar", "@clear=tp");
    REQUIRE(rlv.rules().at(kCollar).size() == 1);
    CHECK(rlv.rules().at(kCollar)[0].behaviour == "detach");
}

TEST_CASE("RLV exceptions, secure restrictions and permissive")
{
    FakeHost host;
    Engine rlv(host, "Test");
    const std::string ann = kAnn.toString();
    rlv.handleOwnerSay(kCollar, "Collar", "@sendim=n");
    rlv.handleOwnerSay(kGag, "Gag", "@sendim:" + ann + "=add");
    CHECK(rlv.canSendIm(kAnn));
    CHECK_FALSE(rlv.canSendIm(kBob));

    // Secure: another object's exception doesn't count.
    rlv.handleOwnerSay(kCollar, "Collar", "@sendim=y,sendim_sec=n");
    CHECK_FALSE(rlv.canSendIm(kAnn));
    rlv.handleOwnerSay(kCollar, "Collar", "@sendim:" + ann + "=add");
    CHECK(rlv.canSendIm(kAnn));

    // Permissive denied: every restriction is secure.
    rlv.handleOwnerSay(kCollar, "Collar", "@clear");
    rlv.handleOwnerSay(kCollar, "Collar", "@recvim=n,permissive=n");
    rlv.handleOwnerSay(kGag, "Gag", "@recvim:" + ann + "=add");
    CHECK_FALSE(rlv.canReceiveIm(kAnn));

    // Groups by name, or all of them.
    rlv.handleOwnerSay(kCollar, "Collar", "@clear");
    rlv.handleOwnerSay(kGag, "Gag", "@clear");
    rlv.handleOwnerSay(kCollar, "Collar", "@sendim=n,sendim:allgroups=add");
    CHECK(rlv.canSendIm(id(99), "Builders"));
    CHECK_FALSE(rlv.canSendIm(kAnn));
    rlv.handleOwnerSay(kCollar, "Collar", "@sendimto:" + ann + "=n");
    rlv.handleOwnerSay(kCollar, "Collar", "@sendim=y");
    CHECK_FALSE(rlv.canSendIm(kAnn));
    CHECK(rlv.canSendIm(kBob));
}

TEST_CASE("RLV filters what's said")
{
    FakeHost host;
    Engine rlv(host, "Test");
    using Chat = Engine::Chat;
    const auto one = [](const std::vector<Chat>& c) { return c.size() == 1 ? c[0].text : "?"; };

    rlv.handleOwnerSay(kGag, "Gag", "@sendchat=n");
    CHECK(rlv.filterChat("hello", 0, 1).empty());
    CHECK(one(rlv.filterChat("/me nods. And says things", 0, 1)) == "/me nods");
    CHECK(rlv.filterChat("/me \"speaks\"", 0, 1).empty());
    CHECK(one(rlv.filterChat("/me is very very very very very very long", 0, 1)) ==
          "/me is very very very very very v");
    rlv.handleOwnerSay(kGag, "Gag", "@emote=add");
    CHECK(one(rlv.filterChat("/me nods. Twice.", 0, 1)) == "/me nods. Twice.");
    // Other channels aren't sendchat's.
    CHECK(one(rlv.filterChat("hi", 5, 1)) == "hi");

    rlv.handleOwnerSay(kGag, "Gag", "@clear");
    rlv.handleOwnerSay(kGag, "Gag",
                       "@sendchannel=n,sendchannel:7=add,redirchat:9=add,redirchat:8=add");
    CHECK(rlv.filterChat("hi", 5, 1).empty());
    CHECK(one(rlv.filterChat("hi", 7, 1)) == "hi");
    const auto redirected = rlv.filterChat("hello", 0, 1);
    REQUIRE(redirected.size() == 2);
    CHECK(redirected[0].channel + redirected[1].channel == 17);
    // Emotes aren't redirchat's.
    CHECK(one(rlv.filterChat("/me waves", 0, 1)) == "/me waves");

    rlv.handleOwnerSay(kGag, "Gag", "@clear");
    rlv.handleOwnerSay(kGag, "Gag", "@chatshout=n,chatnormal=n");
    const auto quiet = rlv.filterChat("HEY", 0, 2);
    REQUIRE(quiet.size() == 1);
    CHECK(quiet[0].type == 0);
}

TEST_CASE("RLV filters what's heard")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kGag, "Gag", "@recvchat=n,recvchat:" + kAnn.toString() + "=add");
    CHECK(rlv.canHearChat(kAnn));
    CHECK_FALSE(rlv.canHearChat(kBob));
    CHECK(rlv.canHearChat(kSelf));
    CHECK(rlv.canSeeEmote(kBob));
    rlv.handleOwnerSay(kGag, "Gag", "@recvemotefrom:" + kBob.toString() + "=n");
    CHECK_FALSE(rlv.canSeeEmote(kBob));
}

TEST_CASE("RLV notifications")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Collar", "@notify:2222;detach=add,notify:3333=add");
    rlv.handleOwnerSay(kGag, "Gag", "@detach=n,sendchat=n");
    // detach to both, sendchat to the one without a word.
    std::vector<std::pair<int32_t, std::string>> expected{
        {2222, "/detach=n"}, {3333, "/detach=n"}, {3333, "/sendchat=n"}};
    CHECK(host.replies == expected);
    host.replies.clear();
    rlv.notify("sat object legally " + kAnn.toString());
    REQUIRE(host.replies.size() == 1);
    CHECK(host.replies[0].first == 3333);
}

TEST_CASE("RLV teleports")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Collar", "@tplure=n,tplure:" + kAnn.toString() + "=add");
    CHECK_FALSE(rlv.refusesLure(kAnn));
    CHECK(rlv.refusesLure(kBob));
    rlv.handleOwnerSay(kCollar, "Collar", "@accepttp:" + kBob.toString() + "=add");
    CHECK(rlv.acceptsLure(kBob));
    CHECK_FALSE(rlv.refusesLure(kBob));

    // Sitting under unsit: no teleports.
    host.seated = true;
    rlv.handleOwnerSay(kCollar, "Collar", "@unsit=n");
    CHECK_FALSE(rlv.canTeleport(Teleport::Landmark));
    host.seated = false;
    CHECK(rlv.canTeleport(Teleport::Landmark));

    rlv.handleOwnerSay(kCollar, "Collar", "@tpto:1000/2000/30=force");
    rlv.handleOwnerSay(kCollar, "Collar", "@tpto:Some Region/128/64/22;1.5=force");
    REQUIRE(host.teleports.size() == 2);
    CHECK(host.teleports[0] == "1000 2000 30");
    CHECK(host.teleports[1] == "Some Region/128/64/22");
    // Another object's tploc stops it; the same object's doesn't.
    rlv.handleOwnerSay(kCollar, "Collar", "@tploc=n");
    rlv.handleOwnerSay(kCollar, "Collar", "@tpto:1/2/3=force");
    CHECK(host.teleports.size() == 3);
    rlv.handleOwnerSay(kGag, "Gag", "@tpto:1/2/3=force");
    CHECK(host.teleports.size() == 3);
}

TEST_CASE("RLV sitting")
{
    FakeHost host;
    Engine rlv(host, "Test");
    host.positions[kAnn] = host.here + glm::dvec3(3.0, 0.0, 0.0);
    rlv.handleOwnerSay(kCollar, "Collar", "@sit:" + kAnn.toString() + "=force");
    CHECK(host.satOn.size() == 1);
    // sittp: not 3 m away, unless the one asking holds it.
    rlv.handleOwnerSay(kCollar, "Collar", "@sittp=n");
    rlv.handleOwnerSay(kGag, "Gag", "@sit:" + kAnn.toString() + "=force");
    CHECK(host.satOn.size() == 1);
    rlv.handleOwnerSay(kCollar, "Collar", "@sit:" + kAnn.toString() + "=force");
    CHECK(host.satOn.size() == 2);
    CHECK(rlv.canSitOn(1.0f));
    CHECK_FALSE(rlv.canSitOn(2.0f));

    host.seated = true;
    host.sitOn = kAnn;
    rlv.handleOwnerSay(kCollar, "Collar", "@getsitid=4");
    CHECK(host.replies.back().second == kAnn.toString());
    rlv.handleOwnerSay(kCollar, "Collar", "@unsit=n");
    rlv.handleOwnerSay(kCollar, "Collar", "@unsit=force");
    CHECK(host.stood == 0);
    rlv.handleOwnerSay(kCollar, "Collar", "@unsit=y");
    rlv.handleOwnerSay(kCollar, "Collar", "@unsit=force");
    CHECK(host.stood == 1);
}

TEST_CASE("RLV touching")
{
    FakeHost host;
    Engine rlv(host, "Test");
    TouchTarget world{id(50), id(50), false, false, false, {}, 5.0f};
    TouchTarget hud{id(51), id(51), true, true, true, kSelf, 0.0f};
    TouchTarget theirs{id(52), id(53), false, true, false, kAnn, 1.0f};
    CHECK(rlv.canTouch(world));
    rlv.handleOwnerSay(kCollar, "Collar", "@fartouch=n");
    CHECK_FALSE(rlv.canTouch(world));
    CHECK(rlv.canTouch(hud));
    CHECK(rlv.canTouch(theirs));
    rlv.handleOwnerSay(kCollar, "Collar", "@fartouch:6=n");
    CHECK_FALSE(rlv.canTouch(world)); // the nearest limit holds
    rlv.handleOwnerSay(kCollar, "Collar", "@fartouch=y");
    CHECK(rlv.canTouch(world));
    rlv.handleOwnerSay(kCollar, "Collar", "@touchattachother:" + kAnn.toString() + "=n");
    CHECK_FALSE(rlv.canTouch(theirs));
    rlv.handleOwnerSay(kCollar, "Collar", "@touchworld=n");
    CHECK_FALSE(rlv.canTouch(world));
    rlv.handleOwnerSay(kCollar, "Collar", "@touchworld:" + id(50).toString() + "=add");
    CHECK(rlv.canTouch(world));
    // Its own touchme lets it be touched.
    rlv.handleOwnerSay(id(53), "Bracelet", "@touchme=add");
    CHECK(rlv.canTouch(theirs));
    rlv.handleOwnerSay(kCollar, "Collar", "@touchhud=n");
    CHECK_FALSE(rlv.canTouch(hud));
    rlv.handleOwnerSay(kCollar, "Collar", "@interact=n");
    CHECK_FALSE(rlv.canTouch(theirs));
}

TEST_CASE("RLV names and floating text")
{
    FakeHost host;
    Engine rlv(host, "Test");
    CHECK_FALSE(rlv.nameTagsHidden(kAnn));
    rlv.handleOwnerSay(kCollar, "Collar", "@shownametags=n");
    CHECK(rlv.nameTagsHidden(kAnn));
    CHECK_FALSE(rlv.namesHidden(kAnn));
    CHECK(rlv.nearbyHidden());
    rlv.handleOwnerSay(kCollar, "Collar", "@shownames:" + kBob.toString() + "=n");
    CHECK(rlv.namesHidden(kAnn));
    CHECK_FALSE(rlv.namesHidden(kBob));
    CHECK(Engine::dummyName(kAnn) == Engine::dummyName(kAnn));

    rlv.handleOwnerSay(kCollar, "Collar", "@showhovertexthud=n");
    CHECK(rlv.hoverTextHidden(kAnn, true));
    CHECK_FALSE(rlv.hoverTextHidden(kAnn, false));
    rlv.handleOwnerSay(kCollar, "Collar", "@showhovertext:" + kBob.toString() + "=n");
    CHECK(rlv.hoverTextHidden(kBob, false));
}

TEST_CASE("RLV camera limits")
{
    FakeHost host;
    Engine rlv(host, "Test");
    CHECK_FALSE(rlv.camera().maxDistance);
    rlv.handleOwnerSay(kCollar, "Collar", "@camdistmax:5=n,setcam_avdistmax:3=n,camdistmin:1=n");
    rlv.handleOwnerSay(kGag, "Gag", "@camdistmin:2=n,camunlock=n");
    const CameraLimits c = rlv.camera();
    CHECK(c.maxDistance == doctest::Approx(3.0f));
    CHECK(c.minDistance == doctest::Approx(2.0f));
    CHECK(c.locked);
    rlv.handleOwnerSay(kGag, "Gag", "@getcam_avdistmin=9");
    CHECK(host.replies.back().second == "2");
    // A rule that needs a number, without one, fails.
    rlv.handleOwnerSay(kGag, "Gag", "@camdistmax=n");
    CHECK(rlv.rules().at(kGag).size() == 2);
}

TEST_CASE("RLV locks what's worn")
{
    FakeHost host;
    sharedFolders(host.model);
    Engine rlv(host, "Test");
    host.worn = {{id(302), kCollar, 39}, {id(300), kGag, 21}, {id(999), id(998), 2}};
    const WornAttachment collar = host.worn[0];
    const WornAttachment cuff = host.worn[1];
    const WornAttachment hat = host.worn[2];

    // A child prim's script locks its attachment.
    rlv.handleOwnerSay(kCollarChild, "Collar", "@detach=n");
    CHECK_FALSE(rlv.canDetach(collar));
    CHECK(rlv.canDetach(cuff));
    rlv.handleOwnerSay(kCollarChild, "Collar", "@detach=y");
    CHECK(rlv.canDetach(collar));

    rlv.handleOwnerSay(kCollar, "Collar", "@detach:l forearm=n,addattach:skull=n");
    CHECK_FALSE(rlv.canDetach(cuff));
    CHECK_FALSE(rlv.canAttachAt(21));
    CHECK_FALSE(rlv.canAttachAt(2));
    CHECK(rlv.canAttachAt(1));
    CHECK(rlv.canDetach(hat));

    // Not in #RLV: unsharedunwear holds it.
    rlv.handleOwnerSay(kCollar, "Collar", "@unsharedunwear=n");
    CHECK_FALSE(rlv.canDetach(hat));
    CHECK(rlv.canDetach(collar));

    rlv.handleOwnerSay(kCollar, "Collar", "@remoutfit:pants=n");
    CHECK_FALSE(rlv.canTakeOff(5));
    CHECK(rlv.canTakeOff(4));
}

TEST_CASE("RLV forces taking off")
{
    FakeHost host;
    sharedFolders(host.model);
    Engine rlv(host, "Test");
    host.worn = {{id(302), kCollar, 39}, {id(300), kGag, 21}, {id(301), id(13), 19}};
    host.wearing = {{id(305), 5}, {id(400), 0}};
    rlv.handleOwnerSay(kCollar, "Collar", "@detach=n");
    rlv.handleOwnerSay(kCollar, "Collar", "@remattach=force");
    CHECK(host.detached == std::vector<Uuid>{id(300), id(301)});
    host.detached.clear();
    rlv.handleOwnerSay(kGag, "Gag", "@detach:r forearm=force");
    CHECK(host.detached == std::vector<Uuid>{id(301)});
    host.detached.clear();
    rlv.handleOwnerSay(kGag, "Gag", "@detachme=force");
    CHECK(host.detached == std::vector<Uuid>{id(300)});
    // Body parts don't come off.
    rlv.handleOwnerSay(kGag, "Gag", "@remoutfit=force");
    CHECK(host.tookOff == std::vector<Uuid>{id(305)});
}

TEST_CASE("RLV shared folders are listed")
{
    FakeHost host;
    sharedFolders(host.model);
    Engine rlv(host, "Test");
    host.worn = {{id(300), kGag, 21}};
    rlv.handleOwnerSay(kCollar, "Collar", "@getinv=1");
    CHECK(host.replies.back().second == "Jewelry/Gold,Restraints,Shoes");
    rlv.handleOwnerSay(kCollar, "Collar", "@getinv:restraints=1");
    CHECK(host.replies.back().second == "Collar,Cuffs");
    // A name with a slash in it.
    rlv.handleOwnerSay(kCollar, "Collar", "@getinv:Jewelry/Gold=1");
    CHECK(host.replies.back().second == "");
    CHECK(findPath(host.model, kShared, "jewelry/gold") == host.model.folder(id(203)));
    rlv.handleOwnerSay(kCollar, "Collar", "@getinvworn:Restraints=1");
    CHECK(host.replies.back().second == "|02,Collar|10,Cuffs|20");
    rlv.handleOwnerSay(kCollar, "Collar", "@findfolder:cuf=1");
    CHECK(host.replies.back().second == "Restraints/Cuffs");
    rlv.handleOwnerSay(kCollar, "Collar", "@findfolders:o;|=1");
    CHECK(host.replies.back().second ==
          "Jewelry/Gold|Restraints/Collar|Shoes|Shoes/left shoe (left foot)");
    rlv.handleOwnerSay(kGag, "Gag", "@getpath=1");
    CHECK(host.replies.back().second == "Restraints/Cuffs");
    rlv.handleOwnerSay(kGag, "Gag", "@getpathnew:l forearm=1");
    CHECK(host.replies.back().second == "Restraints/Cuffs");
    rlv.handleOwnerSay(kGag, "Gag", "@getattach:l forearm=1");
    CHECK(host.replies.back().second == "1");
}

TEST_CASE("RLV shared folders are worn and taken off")
{
    FakeHost host;
    sharedFolders(host.model);
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Collar", "@attach:Restraints/Cuffs=force");
    REQUIRE(host.attached.size() == 2);
    CHECK(host.attached[0].item == id(300));
    CHECK(host.attached[0].point == 21);
    CHECK(host.attached[0].replace);
    host.attached.clear();

    // A point locked empty isn't attached to; "over" adds.
    rlv.handleOwnerSay(kCollar, "Collar", "@addattach:r forearm=n");
    rlv.handleOwnerSay(kCollar, "Collar", "@attachover:restraints/cuffs=force");
    REQUIRE(host.attached.size() == 1);
    CHECK_FALSE(host.attached[0].replace);
    host.attached.clear();

    // The shoes: their base, the jeans, and the no-modify shoe in its
    // folder (its point from the folder's name).
    rlv.handleOwnerSay(kCollar, "Collar", "@attach:shoes=force");
    REQUIRE(host.attached.size() == 2);
    CHECK(host.attached[1].item == id(306));
    CHECK(host.attached[1].point == 7);
    REQUIRE(host.wore.size() == 1);
    CHECK(host.wore[0].first == id(305));
    host.attached.clear();

    // Recursive: everything under Restraints (not the locked point).
    rlv.handleOwnerSay(kCollar, "Collar", "@attachall:Restraints=force");
    CHECK(host.attached.size() == 2);

    host.worn = {{id(300), kGag, 21}, {id(302), kCollar, 39}};
    rlv.handleOwnerSay(kCollar, "Collar", "@detachall:Restraints=force");
    CHECK(host.detached.size() == 2);
}

TEST_CASE("RLV folder locks: the nearest folder decides")
{
    FakeHost host;
    sharedFolders(host.model);
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Collar", "@attachallthis:Restraints=n");
    CHECK_FALSE(rlv.canWearItem(id(300)));
    CHECK(rlv.canWearItem(id(303)));
    rlv.handleOwnerSay(kCollar, "Collar", "@attachthis_except:Restraints/Cuffs=add");
    CHECK(rlv.canWearItem(id(300)));
    CHECK_FALSE(rlv.canWearItem(id(302)));
    // Another object's exception doesn't lift it.
    rlv.handleOwnerSay(kGag, "Gag", "@attachallthis_except:Restraints=add");
    CHECK_FALSE(rlv.canWearItem(id(302)));
    // Forced attaching follows it.
    rlv.handleOwnerSay(kGag, "Gag", "@attachall:Restraints=force");
    REQUIRE(host.attached.size() == 2);
    CHECK(host.attached[0].item == id(300));
}

TEST_CASE("RLV waits for the shared folders")
{
    FakeHost host;
    sharedFolders(host.model);
    host.ready = false;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Collar", "@getinv=5");
    CHECK(host.replies.empty());
    rlv.update(1.0);
    CHECK(host.replies.empty());
    host.ready = true;
    rlv.update(2.0);
    REQUIRE(host.replies.size() == 1);
    CHECK(host.replies[0].first == 5);
}

TEST_CASE("RLV garbage collection")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Collar", "@sendchat=n");
    rlv.handleOwnerSay(kGag, "Gag", "@sendchat=n,notify:5=add");
    const auto exists = [](const Uuid& object) { return object == kGag; };
    rlv.collectGarbage(exists);
    CHECK(rlv.rules().size() == 2);
    rlv.collectGarbage(exists);
    CHECK(rlv.rules().size() == 1);
    CHECK(host.replies.back() == std::pair<int32_t, std::string>{5, "/sendchat=y"});
}

TEST_CASE("RLV blacklist")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.setBlacklist("sendim, recvim");
    rlv.handleOwnerSay(kCollar, "Collar", "@sendim=n,sendim_sec=n,versionnumbl=3");
    CHECK(rlv.canSendIm(kAnn));
    CHECK(host.replies.back().second == "2092900,sendim,recvim");
}

TEST_CASE("RLV unknown commands fail; the rest still run")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Collar", "@nosuchthing=n,fly=n,sit=12,setrot:1.5=force");
    CHECK_FALSE(rlv.canFly());
    CHECK(host.replies.empty());
    CHECK(host.rotation == doctest::Approx(1.5f));
}

TEST_CASE("RLV: an object's commands keep their order while some wait for the folders")
{
    // As an outfit HUD changes outfits: a folder locked, the outfit taken
    // off around it, another put on, the lock lifted, in one message.
    FakeHost host;
    sharedFolders(host.model);
    host.ready = false;
    Engine rlv(host, "Test");
    host.worn = {{id(300), kGag, 21}, {id(302), id(14), 39}};
    rlv.handleOwnerSay(kCollar, "HUD",
                       "@detachallthis:restraints/collar=n,detachall:Restraints=force,"
                       "attachallover:Shoes=force,detachallthis:restraints/collar=y");
    // The lock is set (it needs no folders); the rest waits, its lifting too.
    CHECK(rlv.rules().contains(kCollar));
    CHECK(host.detached.empty());
    // Another object's rules aren't held up.
    rlv.handleOwnerSay(kGag, "Gag", "@sendchat=n");
    CHECK(rlv.filterChat("hi", 0, 1).empty());

    host.ready = true;
    rlv.update(1.0);
    rlv.update(2.0);
    CHECK(host.detached == std::vector<Uuid>{id(300)}); // the collar's folder was locked
    CHECK(host.attached.size() == 2);                   // the shoes
    CHECK_FALSE(rlv.rules().contains(kCollar));         // and the lock lifted after
}

TEST_CASE("RLV: several items for one point in a folder all go on")
{
    FakeHost host;
    sharedFolders(host.model);
    host.model.put(item(307, id(201), "bracelet (l forearm)", inventory::kObject));
    host.model.put(item(308, id(201), "alpha one", inventory::kClothingAsset, 13));
    host.model.put(item(309, id(201), "alpha two", inventory::kClothingAsset, 13));
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "HUD", "@attach:Restraints/Cuffs=force");
    // The first for l forearm replaces what's there, the next is added.
    REQUIRE(host.attached.size() == 3);
    CHECK(host.attached[0].item == id(307));
    CHECK(host.attached[0].replace);
    CHECK(host.attached[1].item == id(300));
    CHECK_FALSE(host.attached[1].replace);
    CHECK(host.attached[2].replace); // r forearm: its own point
    // Likewise the first alpha replaces, the second is added.
    REQUIRE(host.wore.size() == 2);
    CHECK(host.wore[0].second);
    CHECK_FALSE(host.wore[1].second);
}

TEST_CASE("RLV: links in shared folders (outfits made of links)")
{
    // #RLV/Outfit/Top (a link to Clothes/jacket), #RLV/Outfit/Keep (a link
    // to Clothes/necklace): what the links point to isn't fetched at first.
    struct LinkHost : FakeHost
    {
        int asked = 0;
        bool fetched = false;
        bool folderContentsReady(std::span<const Uuid>) override
        {
            asked++;
            return fetched;
        }
    } host;
    sharedFolders(host.model);
    folder(host.model, 210, kShared, "Outfit");
    folder(host.model, 211, id(210), "Top");
    folder(host.model, 212, id(210), "Keep");
    folder(host.model, 213, kRoot, "Clothes");
    const auto link = [&](int n, int parent, int target)
    {
        inventory::Item l = item(n, id(parent), "link", inventory::kLink);
        l.linkedId = id(target);
        host.model.put(l);
    };
    link(330, 211, 320);
    link(331, 212, 321);
    Engine rlv(host, "Test");

    rlv.handleOwnerSay(kCollar, "HUD", "@attachall:Outfit=force");
    CHECK(host.attached.empty()); // waits for what the links point to
    CHECK(host.asked > 0);
    host.model.put(item(320, id(213), "jacket (chest)", inventory::kObject));
    host.model.put(item(321, id(213), "necklace (neck)", inventory::kObject));
    host.fetched = true;
    rlv.update(1.0);
    REQUIRE(host.attached.size() == 2);
    CHECK(host.attached[0].item == id(321)); // Keep's, then Top's (by name)
    CHECK(host.attached[0].point == 39);

    // Worn through links, they're shared: Keep's lock holds them.
    host.worn = {{id(320), id(60), 1}, {id(321), id(61), 39}};
    rlv.update(10.0); // the links indexed
    CHECK(rlv.canRemoveItem(id(320)));
    rlv.handleOwnerSay(kCollar, "HUD", "@detachallthis:Outfit/Keep=n,detachall:Outfit=force");
    CHECK(host.detached == std::vector<Uuid>{id(320)});
    CHECK_FALSE(rlv.canRemoveItem(id(321)));
    rlv.handleOwnerSay(kCollar, "HUD", "@unsharedunwear=n");
    CHECK_FALSE(rlv.canRemoveItem(id(999)));
    CHECK(rlv.canRemoveItem(id(320))); // shared, through its link
}

TEST_CASE("RLV: how far can be seen (@camdraw*)")
{
    FakeHost host;
    Engine rlv(host, "Test");
    CHECK_FALSE(rlv.sight());

    // One sphere: everything past it covered.
    rlv.handleOwnerSay(kCollar, "Blindfold", "@camdrawmax:3=n");
    auto s = rlv.sight();
    REQUIRE(s);
    CHECK(s->minDistance == doctest::Approx(3.0f));
    CHECK(s->maxDistance == doctest::Approx(3.0f));
    CHECK(s->maxAlpha == doctest::Approx(1.0f));
    // The camera kept inside it.
    CHECK(*rlv.camera().maxDistance < 3.0f);

    // A gradient: both alphas, different; the nearest limits win.
    rlv.handleOwnerSay(kCollar, "Blindfold",
                       "@camdrawmin:1=n,camdrawalphamin:0.2=n,camdrawalphamax:0.9=n,"
                       "camdrawcolor:1;0;0=n");
    rlv.handleOwnerSay(kGag, "Hood", "@camdrawmin:0.1=n,camdrawmax:5=n,camdrawcolor:0;0;1=n");
    s = rlv.sight();
    REQUIRE(s);
    CHECK(s->minDistance == doctest::Approx(1.0f));
    CHECK(s->maxDistance == doctest::Approx(3.0f));
    CHECK(s->minAlpha == doctest::Approx(0.2f));
    CHECK(s->maxAlpha == doctest::Approx(0.9f));
    CHECK(s->color.r == doctest::Approx(0.5f)); // the colors mixed
    CHECK(s->color.b == doctest::Approx(0.5f));

    // Not nearer than 0.4 m.
    rlv.handleOwnerSay(kCollar, "Blindfold", "@clear");
    rlv.handleOwnerSay(kGag, "Hood", "@clear");
    rlv.handleOwnerSay(kGag, "Hood", "@camdrawmin:0.1=n,camdrawalphamax:0.5=n");
    s = rlv.sight();
    REQUIRE(s);
    CHECK(s->minDistance == doctest::Approx(0.4f));
    CHECK(s->maxAlpha == doctest::Approx(0.5f));
}

TEST_CASE("RLV: a fog with two distances and no alphas fades from clear to solid")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Blindfold", "@camdrawmin:1=n,camdrawmax:4=n");
    auto s = rlv.sight();
    REQUIRE(s);
    CHECK(s->minAlpha == doctest::Approx(0.0f));
    CHECK(s->maxAlpha == doctest::Approx(1.0f));
    CHECK(s->maxDistance == doctest::Approx(4.0f));
    // Only the far alpha said: from clear to it.
    rlv.handleOwnerSay(kCollar, "Blindfold", "@camdrawalphamax:0.8=n");
    s = rlv.sight();
    REQUIRE(s);
    CHECK(s->minAlpha == doctest::Approx(0.0f));
    CHECK(s->maxAlpha == doctest::Approx(0.8f));
}

TEST_CASE("RLV: debug settings scripts may set")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(
        kCollar, "Blindfold",
        "@getdebug_AvatarSex=1,setdebug_AvatarSex:1=force,getdebug_avatarsex=2,"
        "setdebug_RenderResolutionDivisor:16=force,getdebug_renderresolutiondivisor=3");
    REQUIRE(host.replies.size() == 3);
    CHECK(host.replies[0].second == "0");
    CHECK(host.replies[1].second == "1");
    CHECK(host.replies[2].second == "16");
    CHECK(rlv.resolutionDivisor() == 16);
    // Another object's @setdebug stops changes, the holder's own don't.
    rlv.handleOwnerSay(kGag, "Gag", "@setdebug=n");
    rlv.handleOwnerSay(kCollar, "Blindfold", "@setdebug_renderresolutiondivisor:1=force");
    CHECK(rlv.resolutionDivisor() == 16);
    rlv.handleOwnerSay(kGag, "Gag", "@setdebug_renderresolutiondivisor:1=force");
    CHECK(rlv.resolutionDivisor() == 1);
    CHECK_FALSE(rlv.forbidsGiveToShared());
    rlv.handleOwnerSay(kGag, "Gag", "@setdebug_RestrainedLoveForbidGiveToRLV:1=force");
    CHECK(rlv.forbidsGiveToShared());
    rlv.clear();
    CHECK(rlv.resolutionDivisor() == 1);
}

TEST_CASE("RLV: the sky's settings by the editor's names")
{
    environment::SkySettings sky;
    CHECK(isSkySetting("ambient"));
    CHECK(isSkySetting("bluehorizoni"));
    CHECK(isSkySetting("SunAzimuth")); // a synonym
    CHECK_FALSE(isSkySetting("nosuchthing"));

    CHECK(applySkySetting(sky, "ambient", "0.1;0.2;0.4"));
    CHECK(sky.ambient.b == doctest::Approx(0.4f));
    CHECK(applySkySetting(sky, "ambienti", "0.8")); // scaled so its largest is 0.8
    CHECK(sky.ambient.r == doctest::Approx(0.2f));
    CHECK(sky.ambient.b == doctest::Approx(0.8f));
    CHECK(*readSkySetting(sky, "ambientg") == "0.4");
    CHECK(applySkySetting(sky, "cloudd", "0.7"));
    CHECK(sky.cloudPosDensity1.z == doctest::Approx(0.7f));
    CHECK(applySkySetting(sky, "densitymultiplier", "0.5")); // a thousandth of it
    CHECK(sky.densityMultiplier == doctest::Approx(0.0005f));
    CHECK(*readSkySetting(sky, "densitymultiplier") == "0.5");
    CHECK(applySkySetting(sky, "starbrightness", "2"));
    CHECK(sky.starBrightness == doctest::Approx(500.0f));
    CHECK(applySkySetting(sky, "sunglowsize", "1.5"));
    CHECK(*readSkySetting(sky, "sunglowsize") == "1.5");
    const Uuid cloud = id(77);
    CHECK(applySkySetting(sky, "cloudimage", cloud.toString()));
    CHECK(sky.cloudTexture == cloud);
    CHECK_FALSE(applySkySetting(sky, "ambient", "red"));

    // The sun by azimuth and elevation (0 east, counter-clockwise).
    CHECK(applySkySetting(sky, "sunazim", "1.5707963"));
    CHECK(applySkySetting(sky, "sunelev", "0.5"));
    const glm::vec3 sun = sky.sunRotation * glm::vec3(1.0f, 0.0f, 0.0f);
    CHECK(sun.x == doctest::Approx(0.0f).epsilon(0.001));
    CHECK(sun.y > 0.8f); // north
    CHECK(sun.z == doctest::Approx(std::sin(0.5f)));

    // The sun's position round its circle, turned by the east angle.
    std::vector<std::pair<std::string, std::string>> settings{{"sunmoonposition", "0.25"},
                                                              {"eastangle", "0.25"}};
    applySkySettings(sky, settings);
    const glm::vec3 noon = sky.sunRotation * glm::vec3(1.0f, 0.0f, 0.0f);
    CHECK(noon.z == doctest::Approx(1.0f));
    settings = {{"eastangle", "0.25"}, {"sunmoonposition", "0"}};
    applySkySettings(sky, settings);
    const glm::vec3 rising = sky.sunRotation * glm::vec3(1.0f, 0.0f, 0.0f);
    CHECK(rising.y == doctest::Approx(1.0f)); // turned a quarter: rising in the north
    const glm::vec3 moon = sky.moonRotation * glm::vec3(1.0f, 0.0f, 0.0f);
    CHECK(moon.y == doctest::Approx(-1.0f)); // opposite
}

TEST_CASE("RLV: @setenv and @getenv")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Hood",
                       "@setenv_ambient:0.1;0.1;0.1=force,setenv_hazedensity:2=force");
    REQUIRE(rlv.environment().size() == 2);
    rlv.handleOwnerSay(kCollar, "Hood", "@setenv_hazedensity:3=force,setenv_nosuch:1=force");
    REQUIRE(rlv.environment().size() == 2); // replaced, and the unknown one refused
    CHECK(rlv.environment().back().second == "3");
    rlv.handleOwnerSay(kCollar, "Hood",
                       "@getenv_hazedensity=1,getenv_cloudscale=2,getenv_icelevel=3");
    REQUIRE(host.replies.size() == 3);
    CHECK(host.replies[0].second == "3");      // as set
    CHECK(host.replies[1].second == "0.4199"); // the sky's own
    CHECK(host.replies[2].second.empty());     // not one the sky keeps

    // A preset, then the time of day: each starts over.
    rlv.handleOwnerSay(kCollar, "Hood", "@setenv_preset:Midnight=force");
    CHECK(host.preset == "Midnight");
    CHECK(rlv.environment().empty());
    rlv.handleOwnerSay(kCollar, "Hood", "@setenv_ambient:0;0;0=force,setenv_daytime:0.5=force");
    CHECK(rlv.environment().empty());
    CHECK(host.day == doctest::Approx(0.5f));
    rlv.handleOwnerSay(kCollar, "Hood", "@setenv_reset=force");
    CHECK(host.preset.empty());
    CHECK(host.day == doctest::Approx(-1.0f));

    // Another object's @setenv holds them off.
    rlv.handleOwnerSay(kGag, "Gag", "@setenv=n");
    rlv.handleOwnerSay(kCollar, "Hood", "@setenv_ambient:0;0;0=force");
    CHECK(rlv.environment().empty());
    CHECK_FALSE(rlv.canChangeEnvironment());
}

TEST_CASE("RLV: @adjustheight, @camtextures, @camavdist, @denypermission")
{
    FakeHost host;
    Engine rlv(host, "Test");
    rlv.handleOwnerSay(kCollar, "Anim", "@adjustheight:25=force");
    CHECK(host.hover == doctest::Approx(0.25f)); // centimeters
    rlv.handleOwnerSay(kCollar, "Anim", "@adjustheight:1.0;0.5;0.1=force");
    CHECK(host.hover == doctest::Approx((1.0f - 0.9f) * 0.5f + 0.1f));
    rlv.handleOwnerSay(kCollar, "Anim", "@adjustheight:900=force");
    CHECK(host.hover == doctest::Approx(3.0f)); // as far as it goes

    CHECK_FALSE(rlv.worldTexture());
    rlv.handleOwnerSay(kCollar, "Blindfold", "@camtextures=n");
    REQUIRE(rlv.worldTexture());
    CHECK(rlv.worldTexture()->isNull());
    rlv.handleOwnerSay(kGag, "Hood", "@setcam_textures:" + id(88).toString() + "=n");
    CHECK(rlv.worldTexture() == id(88));

    CHECK_FALSE(rlv.silhouetteDistance());
    rlv.handleOwnerSay(kCollar, "Blindfold", "@camavdist:5=n");
    rlv.handleOwnerSay(kGag, "Hood", "@camavdist:3=n");
    CHECK(rlv.silhouetteDistance() == doctest::Approx(3.0f));

    CHECK_FALSE(rlv.deniesPermissions());
    rlv.handleOwnerSay(kGag, "Hood", "@denypermission=n");
    CHECK(rlv.deniesPermissions());
}
