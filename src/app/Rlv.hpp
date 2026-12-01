#pragma once

// RLV (RestrainedLove): scripts in what we wear (and other objects of ours)
// restrain our avatar through the viewer, with commands in llOwnerSay:
// "@behaviour[:option]=param,behaviour[:option]=param,...". Written from
// the RestrainedLove viewer specification (v2.9); where it leaves things
// open, behaving as other RLV viewers do.
//
// A command is one of:
//  - a rule, param "n" or "add" (kept, tied to the object that sent it) or
//    "y" or "rem" (dropped). Rules restrict ("sendchat": no chatting) or
//    make exceptions to restrictions ("sendim:<uuid>": IMs to them go).
//    An exception counts whoever made it, unless the restriction is a
//    secure one ("sendim_sec") or "permissive" is held: then only the same
//    object's exceptions count.
//  - a one-shot command, param "force" ("sit:<uuid>=force").
//  - a question, param a channel (not 0): the answer is said on it
//    ("versionnum=1234").
//  - "clear" (all the object's rules) or "clear=<text>" (those containing
//    it).
//
// Engine keeps the rules and answers what's allowed; it does nothing to the
// world itself. What it needs to know or do goes through Host (the app;
// tests give it a fake one). Shared folders (#RLV, what scripts may make us
// wear and take off) are RlvFolders'. Off unless the rlv.enabled setting
// is on; nothing is kept between logins (objects send their rules again as
// they're worn).

#include "viewer/core/Uuid.hpp"
#include "viewer/inventory/Model.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace viewer::rlv
{

// The API version we implement, as @version and @versionnum give it
// (X.Y.Z.P is X*10^6 + Y*10^4 + Z*10^2 + P).
inline constexpr std::string_view kVersion = "2.9.29.0";
inline constexpr int32_t kVersionNumber = 2092900;

// One command of a message, its behaviour in lower case.
struct Command
{
    std::string behaviour;
    std::string option;
    std::string param;
    // As written (for logs, and @getstatus).
    std::string text() const;
};
// A message's commands (the text after the '@'). A command without '='
// has no param.
std::vector<Command> parseCommands(std::string_view text);

// Attachment points: RLV's names for them (the official viewer's, lower
// case; 40 is "root"), 1 to 55; empty for others.
inline constexpr int kAttachPoints = 56; // 0 is "none"
std::string_view attachPointName(int point);
std::optional<int> attachPointByName(std::string_view name);
// The point an item's (or a folder's) name names: "(name)" first, else the
// longest name it contains (ignoring case).
std::optional<int> attachPointInName(std::string_view name);
inline bool isHudPoint(int point)
{
    return point >= 31 && point <= 38;
}

// Clothing layers and body parts (llwearabletype.h's numbers): their
// names, and @getoutfit's order of them.
std::string_view wearableName(int type);
std::optional<int> wearableByName(std::string_view name);
std::span<const int> outfitOrder();
inline bool isBodyPart(int type)
{
    return type >= 0 && type <= 3; // shape, skin, hair, eyes
}

// Case-insensitive comparisons (ASCII).
bool equalsIgnoringCase(std::string_view a, std::string_view b);
bool containsIgnoringCase(std::string_view text, std::string_view part);
std::string lowerCase(std::string_view text);

// What we wear: an attachment (its item, its root prim, the point), a
// piece of clothing or body part (its item, its layer).
struct WornAttachment
{
    Uuid item;
    Uuid object;
    int point = 0;
};
struct WornWearable
{
    Uuid item;
    int type = -1;
};

// What's to be touched.
struct TouchTarget
{
    Uuid object; // the prim
    Uuid root;   // its link set's root
    bool hud = false;
    bool attachment = false; // worn (a HUD too)
    bool ours = false;       // worn by us
    Uuid wearer;             // an attachment's avatar
    float distance = 0.0f;   // from our avatar (m)
};

// Teleports we start ourselves, by what they're to.
enum class Teleport
{
    Landmark, // a landmark, a pick, a destination: somewhere saved
    Location, // coordinates, the map; home
    Lure,     // someone's offer
};

// Where the camera may go (desktop only: a headset's view is the head's).
struct CameraLimits
{
    std::optional<float> minDistance; // from the avatar (m)
    std::optional<float> maxDistance; // 0: first person only
    bool locked = false;              // no focusing elsewhere, no panning
    std::optional<float> minFov;      // radians
    std::optional<float> maxFov;
};

// How far can be seen (@camdrawmin/max, @camdrawalphamin/max,
// @camdrawcolor): fog in spheres around the avatar, clear nearer than
// `minDistance`, `minAlpha` there (0 unless said) rising to `maxAlpha`
// (1 unless said) at `maxDistance` and beyond. With one distance, one
// sphere there.
struct Sight
{
    float minDistance = 0.4f;
    float maxDistance = 0.4f;
    float minAlpha = 1.0f;
    float maxAlpha = 1.0f;
    glm::vec3 color{0.0f}; // 0..1, black unless said
};

// What's around the engine: what it asks about and has done.
class Host
{
public:
    virtual ~Host() = default;

    // Says an answer on a channel (never restricted: answers aren't the
    // user's chat).
    virtual void reply(int32_t channel, std::string_view text) = 0;
    // A line for the user to see (local chat, marked as the viewer's).
    virtual void tell(std::string_view text) = 0;

    // Our avatar.
    virtual Uuid self() const = 0;
    // What we sit on (null: nothing, or the ground).
    virtual Uuid sittingOn() const = 0;
    virtual bool sitting() const = 0;
    // Where we are and where an object is (global meters), if known.
    virtual std::optional<glm::dvec3> agentPosition() const = 0;
    virtual std::optional<glm::dvec3> objectPosition(const Uuid& object) const = 0;
    // What we wear.
    virtual std::vector<WornAttachment> attachments() const = 0;
    virtual std::vector<WornWearable> wearables() const = 0;
    // The attachment of ours a prim is part of (nothing: not ours, or not
    // worn).
    virtual std::optional<WornAttachment> attachmentOf(const Uuid& prim) const = 0;
    // The inventory as fetched, and the #RLV folder in it (null: none).
    virtual const inventory::Model* inventory() const = 0;
    virtual Uuid sharedRoot() const = 0;
    // The shared folders are fetched and up to date; if not, fetching
    // them starts (commands that need them wait: Engine::update).
    virtual bool sharedFoldersReady() = 0;
    // What the links in these folders point to is known; if not, it's
    // fetched (commands that wear or take off from them wait).
    virtual bool folderContentsReady(std::span<const Uuid> folders)
    {
        (void)folders;
        return true;
    }
    // The view's field of view (radians), our active group's name (empty:
    // none).
    virtual float cameraFov() const = 0;
    virtual std::string activeGroup() const = 0;

    // Actions (each already allowed by the rules).
    virtual void sit(const Uuid& object) = 0;
    virtual void sitOnGround() = 0;
    virtual void standUp() = 0;
    virtual void teleportTo(const glm::dvec3& global, std::optional<float> lookAt) = 0;
    virtual void teleportTo(const std::string& region, const glm::vec3& position,
                            std::optional<float> lookAt) = 0;
    // Wear objects (at a point; 0: where each was last; `replace`: what's
    // there comes off), clothing and body parts (`replace`: others of the
    // layer come off).
    struct Attach
    {
        Uuid item;
        int point = 0;
        bool replace = false;
    };
    virtual void attach(std::span<const Attach> items) = 0;
    virtual void detach(std::span<const Uuid> items) = 0;
    virtual void wear(const Uuid& item, bool replace) = 0;
    virtual void takeOff(const Uuid& item) = 0;
    // The body faces this way (radians clockwise from north).
    virtual void setRotation(float radians) = 0;
    virtual void setCameraFov(float radians) = 0;
    virtual void setGroup(std::string_view name) = 0;
    // The sky's time of day (0..1; negative: the region's).
    virtual void setDayTime(float dayTime) = 0;
    virtual std::optional<float> dayTime() const = 0;
    // The sky: an inventory sky setting by name instead of the region's
    // (empty: the region's again), and a setting of it now
    // (RlvEnvironment's names; empty: none such). Engine::environment()
    // has what's set over it.
    virtual void setSkyPreset(std::string_view name) { (void)name; }
    virtual std::string environmentValue(std::string_view name) const
    {
        (void)name;
        return {};
    }
    // Our avatar: how high above the ground it floats (m, as the official
    // hover height), and its shape's pelvis-to-foot distance (nothing: not
    // known yet).
    virtual void setHoverHeight(float meters) { (void)meters; }
    virtual std::optional<float> pelvisToFoot() const { return std::nullopt; }

    // The rules changed (to put restrictions into effect: stop flying,
    // close what may not be open).
    virtual void restrictionsChanged() {}
};

class Engine
{
public:
    // `viewer`: the viewer's name and version, for @version's answer.
    Engine(Host& host, std::string viewer);

    // An object's llOwnerSay: true if it was RLV commands ("@...", which
    // aren't shown). `name`: the object's.
    bool handleOwnerSay(const Uuid& object, std::string_view name, std::string_view text);
    // An instant message from someone: "@version" and "@getblacklist" are
    // answered by IM (the answer; not shown either).
    std::optional<std::string> handleInstantMessage(std::string_view text) const;

    // Commands not to obey (acknowledged all the same), comma separated.
    void setBlacklist(std::string_view list);
    // Forgets every rule (RLV turned off, logged out).
    void clear();
    // Drops the rules of objects that are gone (`exists` false for them on
    // two calls in a row: they may be between regions). Every 30 s or so.
    void collectGarbage(const std::function<bool(const Uuid&)>& exists);
    // Runs what waited for the shared folders. Once a frame (`now` in
    // seconds); after 20 s they run with what's known.
    void update(double now);
    // Says something to the scripts listening (@notify), e.g. "sat object
    // legally <uuid>".
    void notify(std::string_view text);

    // The rules, by object (for showing).
    const std::map<Uuid, std::vector<Command>>& rules() const { return rules_; }
    bool empty() const { return rules_.empty(); }
    // Bumped whenever the rules change.
    uint64_t revision() const { return revision_; }

    // Chat. What to send for a line typed (`channel`, `type`: 0 whisper,
    // 1 say, 2 shout): nothing (blocked), it, it changed, or it redirected
    // to other channels.
    struct Chat
    {
        std::string text;
        int32_t channel = 0;
        uint8_t type = 1;
    };
    std::vector<Chat> filterChat(std::string_view text, int32_t channel, uint8_t type) const;
    bool canHearChat(const Uuid& from) const;
    bool canSeeEmote(const Uuid& from) const;
    bool canSendGesture() const;

    // Instant messages: to and from a person (`group` empty) or a group
    // chat (its name).
    bool canSendIm(const Uuid& to, std::string_view group = {}) const;
    bool canStartIm(const Uuid& to) const;
    bool canReceiveIm(const Uuid& from, std::string_view group = {}) const;
    static constexpr std::string_view kImBlocked = "*** IM blocked by sender's viewer";
    static constexpr std::string_view kImUnread =
        "The Resident you messaged is prevented from reading your instant messages at the "
        "moment, please try again later.";

    // Teleports.
    bool canTeleport(Teleport kind) const;
    // A teleport offered by `from`: taken without asking, or refused.
    bool acceptsLure(const Uuid& from) const;
    bool refusesLure(const Uuid& from) const;
    // Asked by `from` to offer them one: offered without asking, or refused.
    bool acceptsTeleportRequest(const Uuid& from) const;
    bool refusesTeleportRequest(const Uuid& from) const;
    // Standing up takes us back where we sat down.
    bool standTeleport() const;

    // Sitting: at all, on an object `distance` m away (`by`: the object
    // asking, whose own sittp doesn't count), standing up.
    bool canSit() const;
    bool canSitOn(float distance, const Uuid& by = {}) const;
    bool canStand() const;

    bool canTouch(const TouchTarget& target) const;
    bool canFly() const;
    bool canRun() const;
    bool acceptsPermissions() const; // attaching, taking controls
    bool canChangeEnvironment() const;

    // Names: none shown (and chat's are made up), none over heads, nobody
    // listed nearby; a made-up name for someone.
    bool namesHidden(const Uuid& avatar = {}) const;
    bool nameTagsHidden(const Uuid& avatar) const;
    bool nearbyHidden() const;
    static std::string dummyName(const Uuid& avatar);
    bool hoverTextHidden(const Uuid& object, bool hud) const;

    bool inventoryHidden() const;
    bool mapHidden() const;
    bool locationHidden() const;

    CameraLimits camera() const;
    std::optional<Sight> sight() const;
    // The sky's settings scripts set (@setenv_*; RlvEnvironment's names),
    // in order, and the preset (empty: none). Bumped when they change.
    const std::vector<std::pair<std::string, std::string>>& environment() const
    {
        return environment_;
    }
    const std::string& skyPreset() const { return skyPreset_; }
    uint64_t environmentRevision() const { return environmentRevision_; }
    // @camtextures: world textures replaced (by this texture; null: plain
    // gray). @camavdist: avatars further than this are black silhouettes.
    std::optional<Uuid> worldTexture() const;
    std::optional<float> silhouetteDistance() const;
    // @denypermission: attaching and taking controls refused unasked.
    bool deniesPermissions() const { return holds("denypermission"); }
    // The debug settings scripts set (@setdebug_*): the view's resolution
    // divisor (1: sharp), and whether folders given to #RLV stay out of it.
    uint32_t resolutionDivisor() const { return resolutionDivisor_; }
    bool forbidsGiveToShared() const { return debugForbidGive_ == "1"; }

    // Wearing and taking off (by the user, or a script's force).
    bool canDetach(const WornAttachment& attachment) const;
    bool canAttachAt(int point) const;
    bool canWearItem(const Uuid& item) const;   // shared folder rules
    bool canRemoveItem(const Uuid& item) const; // likewise
    bool canWear(int type) const;
    bool canTakeOff(int type) const;

private:
    enum class Result
    {
        Ok,
        Failed,
        Unknown,
        Waiting, // for the shared folders
    };
    // `mayWait`: a command that needs the shared folders waits for them
    // (false: done with what's known).
    Result execute(const Uuid& object, const Command& command, bool mayWait = true);
    Result rule(const Uuid& object, const Command& command, bool add);
    Result force(const Uuid& object, const Command& command);
    Result query(const Uuid& object, const Command& command, int32_t channel);
    void clearRules(const Uuid& object, std::string_view filter);
    void changed(std::string_view what, bool added);

    // Whoever holds a behaviour (option empty: only without one).
    bool holds(std::string_view behaviour) const;
    bool holds(const Uuid& object, std::string_view behaviour, std::string_view option) const;
    bool holdsOption(std::string_view behaviour, std::string_view option) const;
    // Held by an object other than `except`.
    bool holdsBesides(std::string_view behaviour, const Uuid& except) const;
    std::vector<std::string_view> options(std::string_view behaviour) const;
    // A restriction (or its secure form) not lifted for `option` by an
    // exception of the same behaviour.
    bool restricted(std::string_view behaviour, std::string_view option) const;
    bool restricted(std::string_view behaviour, std::span<const std::string> options) const;
    // The least (or greatest) number given as options (`none`: for a
    // rule without one).
    std::optional<float> least(std::string_view behaviour, std::optional<float> none) const;
    std::optional<float> greatest(std::string_view behaviour, std::optional<float> none) const;

    // Shared folders.
    bool needsFolders(const Command& command) const;
    // The folders a one-shot command wears or takes off from.
    std::vector<Uuid> folderTargets(const Uuid& object, const Command& command) const;
    bool inShared(const Uuid& item) const;
    // The #RLV folders an item is in: its own, and its links' (an item
    // linked into #RLV is shared where its links are).
    std::vector<Uuid> sharedFoldersOf(const Uuid& item) const;
    void indexLinks();
    std::unordered_map<Uuid, std::vector<Uuid>> linkFolders_;
    double linksIndexedAt_ = -1e9;
    // A folder of #RLV locked by @attachthis/@detachthis and the like.
    bool folderLocked(const Uuid& folder, bool detaching) const;
    std::vector<Uuid> lockFolders(const Uuid& object, const Command& rule) const;
    std::vector<Uuid> foldersOf(const Uuid& object, std::string_view option) const;
    void attachFolder(const Uuid& folder, bool recursive, bool replace);
    // The points and layers whose first item replaced what was there (the
    // rest are added beside it), across the folders of one command.
    struct Replaced
    {
        std::set<int> points;
        std::set<int> layers;
    };
    void attachFolder(const Uuid& folder, bool recursive, bool replace, Replaced& replaced);
    void detachFolder(const Uuid& folder, bool recursive);
    void detachItems(std::span<const WornAttachment> items);

    Host& host_;
    std::string viewer_;
    std::vector<std::string> blacklist_;
    std::map<Uuid, std::vector<Command>> rules_;
    std::map<Uuid, int> missing_; // garbage collection: calls not found
    uint64_t revision_ = 0;
    struct Waiting
    {
        Uuid object;
        Command command;
        double since = -1.0; // set on the first update
    };
    std::vector<Waiting> waiting_;
    std::string debugAvatarSex_ = "0";
    std::string debugForbidGive_ = "0";
    uint32_t resolutionDivisor_ = 1;
    std::vector<std::pair<std::string, std::string>> environment_;
    std::string skyPreset_;
    uint64_t environmentRevision_ = 0;
};

} // namespace viewer::rlv
