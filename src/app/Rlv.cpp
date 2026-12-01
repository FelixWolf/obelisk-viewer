#include "Rlv.hpp"

#include "RlvEnvironment.hpp"
#include "RlvFolders.hpp"

#include "viewer/core/Log.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <iterator>
#include <limits>
#include <set>

namespace viewer::rlv
{

namespace
{

// What a behaviour takes: rules (y/n/add/rem), force, a channel to answer.
enum : uint8_t
{
    kRule = 1,
    kForce = 2,
    kQuery = 4,
};

struct Behaviour
{
    std::string_view name;
    uint8_t kinds;
};

constexpr std::array kBehaviours{
    // Versions, notifications, status.
    Behaviour{"version", kQuery},
    Behaviour{"versionnew", kQuery},
    Behaviour{"versionnum", kQuery},
    Behaviour{"versionnumbl", kQuery},
    Behaviour{"getblacklist", kQuery},
    Behaviour{"notify", kRule},
    Behaviour{"permissive", kRule},
    Behaviour{"getstatus", kQuery},
    Behaviour{"getstatusall", kQuery},
    // Movement.
    Behaviour{"fly", kRule},
    Behaviour{"temprun", kRule},
    Behaviour{"alwaysrun", kRule},
    Behaviour{"setrot", kForce},
    Behaviour{"adjustheight", kForce},
    Behaviour{"allowidle", kRule},
    // Camera.
    Behaviour{"camzoommax", kRule},
    Behaviour{"camzoommin", kRule},
    Behaviour{"setcam_fovmin", kRule},
    Behaviour{"setcam_fovmax", kRule},
    Behaviour{"setcam_fov", kForce},
    Behaviour{"camdistmax", kRule},
    Behaviour{"setcam_avdistmax", kRule},
    Behaviour{"camdistmin", kRule},
    Behaviour{"setcam_avdistmin", kRule},
    Behaviour{"camdrawmin", kRule},
    Behaviour{"camdrawmax", kRule},
    Behaviour{"camdrawalphamin", kRule},
    Behaviour{"camdrawalphamax", kRule},
    Behaviour{"camdrawcolor", kRule},
    Behaviour{"camunlock", kRule},
    Behaviour{"setcam_unlock", kRule},
    Behaviour{"camavdist", kRule},
    Behaviour{"camtextures", kRule},
    Behaviour{"setcam_textures", kRule},
    Behaviour{"getcam_avdistmin", kQuery},
    Behaviour{"getcam_avdistmax", kQuery},
    Behaviour{"getcam_fovmin", kQuery},
    Behaviour{"getcam_fovmax", kQuery},
    Behaviour{"getcam_zoommin", kQuery},
    Behaviour{"getcam_fov", kQuery},
    // Chat.
    Behaviour{"sendchat", kRule},
    Behaviour{"chatshout", kRule},
    Behaviour{"chatnormal", kRule},
    Behaviour{"chatwhisper", kRule},
    Behaviour{"redirchat", kRule},
    Behaviour{"rediremote", kRule},
    Behaviour{"recvchat", kRule},
    Behaviour{"recvchat_sec", kRule},
    Behaviour{"recvchatfrom", kRule},
    Behaviour{"sendgesture", kRule},
    Behaviour{"emote", kRule},
    Behaviour{"recvemote", kRule},
    Behaviour{"recvemote_sec", kRule},
    Behaviour{"recvemotefrom", kRule},
    Behaviour{"sendchannel", kRule},
    Behaviour{"sendchannel_sec", kRule},
    Behaviour{"sendchannel_except", kRule},
    // Instant messages.
    Behaviour{"sendim", kRule},
    Behaviour{"sendim_sec", kRule},
    Behaviour{"sendimto", kRule},
    Behaviour{"startim", kRule},
    Behaviour{"startimto", kRule},
    Behaviour{"recvim", kRule},
    Behaviour{"recvim_sec", kRule},
    Behaviour{"recvimfrom", kRule},
    // Teleports.
    Behaviour{"tplocal", kRule},
    Behaviour{"tplm", kRule},
    Behaviour{"tploc", kRule},
    Behaviour{"tplure", kRule},
    Behaviour{"tplure_sec", kRule},
    Behaviour{"sittp", kRule},
    Behaviour{"standtp", kRule},
    Behaviour{"tpto", kForce},
    Behaviour{"accepttp", kRule},
    Behaviour{"accepttprequest", kRule},
    Behaviour{"tprequest", kRule},
    Behaviour{"tprequest_sec", kRule},
    // Inventory, editing, rezzing.
    Behaviour{"showinv", kRule},
    Behaviour{"viewnote", kRule},
    Behaviour{"viewscript", kRule},
    Behaviour{"viewtexture", kRule},
    Behaviour{"edit", kRule},
    Behaviour{"rez", kRule},
    Behaviour{"editobj", kRule},
    Behaviour{"editworld", kRule},
    Behaviour{"editattach", kRule},
    Behaviour{"share", kRule},
    Behaviour{"share_sec", kRule},
    // Sitting.
    Behaviour{"unsit", kRule | kForce},
    Behaviour{"sit", kRule | kForce},
    Behaviour{"sitground", kForce},
    Behaviour{"getsitid", kQuery},
    // Clothing and attachments.
    Behaviour{"detach", kRule | kForce},
    Behaviour{"addattach", kRule},
    Behaviour{"remattach", kRule | kForce},
    Behaviour{"defaultwear", kRule},
    Behaviour{"addoutfit", kRule},
    Behaviour{"remoutfit", kRule | kForce},
    Behaviour{"getoutfit", kQuery},
    Behaviour{"getattach", kQuery},
    Behaviour{"acceptpermission", kRule},
    Behaviour{"denypermission", kRule},
    Behaviour{"detachme", kForce},
    // Shared folders.
    Behaviour{"unsharedwear", kRule},
    Behaviour{"unsharedunwear", kRule},
    Behaviour{"sharedwear", kRule},
    Behaviour{"sharedunwear", kRule},
    Behaviour{"getinv", kQuery},
    Behaviour{"getinvworn", kQuery},
    Behaviour{"findfolder", kQuery},
    Behaviour{"findfolders", kQuery},
    Behaviour{"attach", kForce},
    Behaviour{"attachover", kForce},
    Behaviour{"attachoverorreplace", kForce},
    Behaviour{"attachall", kForce},
    Behaviour{"attachallover", kForce},
    Behaviour{"attachalloverorreplace", kForce},
    Behaviour{"detachall", kForce},
    Behaviour{"getpath", kQuery},
    Behaviour{"getpathnew", kQuery},
    Behaviour{"attachthis", kRule | kForce},
    Behaviour{"attachthisover", kForce},
    Behaviour{"attachthisoverorreplace", kForce},
    Behaviour{"attachallthis", kRule | kForce},
    Behaviour{"attachallthisover", kForce},
    Behaviour{"attachallthisoverorreplace", kForce},
    Behaviour{"detachthis", kRule | kForce},
    Behaviour{"detachallthis", kRule | kForce},
    Behaviour{"detachthis_except", kRule},
    Behaviour{"detachallthis_except", kRule},
    Behaviour{"attachthis_except", kRule},
    Behaviour{"attachallthis_except", kRule},
    // Touching.
    Behaviour{"fartouch", kRule},
    Behaviour{"touchfar", kRule},
    Behaviour{"touchall", kRule},
    Behaviour{"touchworld", kRule},
    Behaviour{"touchthis", kRule},
    Behaviour{"touchme", kRule},
    Behaviour{"touchattach", kRule},
    Behaviour{"touchattachself", kRule},
    Behaviour{"touchattachother", kRule},
    Behaviour{"touchhud", kRule},
    Behaviour{"interact", kRule},
    // Location.
    Behaviour{"showworldmap", kRule},
    Behaviour{"showminimap", kRule},
    Behaviour{"showloc", kRule},
    // Names and floating text.
    Behaviour{"shownames", kRule},
    Behaviour{"shownames_sec", kRule},
    Behaviour{"shownametags", kRule},
    Behaviour{"shownearby", kRule},
    Behaviour{"showhovertextall", kRule},
    Behaviour{"showhovertext", kRule},
    Behaviour{"showhovertexthud", kRule},
    Behaviour{"showhovertextworld", kRule},
    // Groups.
    Behaviour{"setgroup", kRule | kForce},
    Behaviour{"getgroup", kQuery},
    // The viewer's settings and the environment.
    Behaviour{"setdebug", kRule},
    Behaviour{"setenv", kRule},
};

// Families: "setdebug_<name>", "getenv_<name>", ...
uint8_t kindsOf(std::string_view behaviour)
{
    for(const Behaviour& b : kBehaviours)
    {
        if(b.name == behaviour)
        {
            return b.kinds;
        }
    }
    if(behaviour.starts_with("setdebug_") || behaviour.starts_with("setenv_"))
    {
        return kForce;
    }
    if(behaviour.starts_with("getdebug_") || behaviour.starts_with("getenv_"))
    {
        return kQuery;
    }
    return 0;
}

// The points as RLV names them (index: the point's number).
constexpr std::array<std::string_view, kAttachPoints> kPointNames{
    "",
    "chest",
    "skull",
    "left shoulder",
    "right shoulder",
    "left hand",
    "right hand",
    "left foot",
    "right foot",
    "spine",
    "pelvis",
    "mouth",
    "chin",
    "left ear",
    "right ear",
    "left eyeball",
    "right eyeball",
    "nose",
    "r upper arm",
    "r forearm",
    "l upper arm",
    "l forearm",
    "right hip",
    "r upper leg",
    "r lower leg",
    "left hip",
    "l upper leg",
    "l lower leg",
    "stomach",
    "left pec",
    "right pec",
    "center 2",
    "top right",
    "top",
    "top left",
    "center",
    "bottom left",
    "bottom",
    "bottom right",
    "neck",
    "root",
    "left ring finger",
    "right ring finger",
    "tail base",
    "tail tip",
    "left wing",
    "right wing",
    "jaw",
    "alt left ear",
    "alt right ear",
    "alt left eye",
    "alt right eye",
    "tongue",
    "groin",
    "left hind foot",
    "right hind foot",
};

constexpr std::array<std::string_view, 17> kWearableNames{
    "shape", "skin",  "hair",   "eyes",    "shirt",      "pants",
    "shoes", "socks", "jacket", "gloves",  "undershirt", "underpants",
    "skirt", "alpha", "tattoo", "physics", "universal",
};

// @getoutfit's order: gloves, jacket, pants, shirt, shoes, skirt, socks,
// underpants, undershirt, skin, eyes, hair, shape, alpha, tattoo, physics.
constexpr std::array<int, 16> kOutfitOrder{9, 8, 5, 4, 6, 12, 7, 11, 10, 1, 3, 2, 0, 13, 14, 15};

std::optional<int32_t> parseInt(std::string_view text)
{
    int32_t value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if(ec != std::errc() || end != text.data() + text.size())
    {
        return std::nullopt;
    }
    return value;
}

std::optional<float> parseFloat(std::string_view text)
{
    float value = 0.0f;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if(ec != std::errc() || end != text.data() + text.size() || !std::isfinite(value))
    {
        return std::nullopt;
    }
    return value;
}

std::vector<std::string_view> split(std::string_view text, std::string_view separator)
{
    std::vector<std::string_view> parts;
    size_t start = 0;
    while(true)
    {
        const size_t at = text.find(separator, start);
        if(at == std::string_view::npos)
        {
            parts.push_back(text.substr(start));
            return parts;
        }
        parts.push_back(text.substr(start, at - start));
        start = at + separator.size();
    }
}

std::string formatFloat(float value)
{
    std::array<char, 32> buffer{};
    const auto [end, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return ec == std::errc() ? std::string(buffer.data(), end) : std::string("0");
}

// Cut to at most `bytes`, on a character's boundary.
std::string cutUtf8(std::string text, size_t bytes)
{
    if(text.size() <= bytes)
    {
        return text;
    }
    size_t n = bytes;
    while(n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80)
    {
        n--;
    }
    text.resize(n);
    return text;
}

constexpr std::string_view kNullKey = "00000000-0000-0000-0000-000000000000";

bool isAddParam(std::string_view p)
{
    return p == "n" || p == "add";
}
bool isRemoveParam(std::string_view p)
{
    return p == "y" || p == "rem";
}

} // namespace

std::string Command::text() const
{
    std::string out = behaviour;
    if(!option.empty())
    {
        out += ':';
        out += option;
    }
    if(!param.empty())
    {
        out += '=';
        out += param;
    }
    return out;
}

std::vector<Command> parseCommands(std::string_view text)
{
    std::vector<Command> commands;
    for(std::string_view part : split(text, ","))
    {
        if(part.empty())
        {
            continue;
        }
        Command c;
        const size_t equals = part.rfind('=');
        std::string_view head = part;
        if(equals != std::string_view::npos)
        {
            c.param = lowerCase(part.substr(equals + 1));
            head = part.substr(0, equals);
        }
        const size_t colon = head.find(':');
        c.behaviour = lowerCase(head.substr(0, colon));
        if(colon != std::string_view::npos)
        {
            c.option = std::string(head.substr(colon + 1));
        }
        commands.push_back(std::move(c));
    }
    return commands;
}

std::string lowerCase(std::string_view text)
{
    std::string out(text);
    for(char& c : out)
    {
        if(c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

bool equalsIgnoringCase(std::string_view a, std::string_view b)
{
    return a.size() == b.size() && lowerCase(a) == lowerCase(b);
}

bool containsIgnoringCase(std::string_view text, std::string_view part)
{
    return lowerCase(text).find(lowerCase(part)) != std::string::npos;
}

std::string_view attachPointName(int point)
{
    return point > 0 && point < kAttachPoints ? kPointNames[static_cast<size_t>(point)]
                                              : std::string_view();
}

std::optional<int> attachPointByName(std::string_view name)
{
    const std::string lower = lowerCase(name);
    if(lower.empty())
    {
        return std::nullopt;
    }
    if(lower == "avatar center")
    {
        return 40;
    }
    for(int i = 1; i < kAttachPoints; i++)
    {
        if(kPointNames[static_cast<size_t>(i)] == lower)
        {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<int> attachPointInName(std::string_view name)
{
    const std::string lower = lowerCase(name);
    std::optional<int> best;
    size_t bestLength = 0;
    // "(chest)" first.
    for(int pass = 0; pass < 2 && !best; pass++)
    {
        for(int i = 1; i < kAttachPoints; i++)
        {
            const std::string_view point = kPointNames[static_cast<size_t>(i)];
            const std::string wanted =
                pass == 0 ? "(" + std::string(point) + ")" : std::string(point);
            if(wanted.size() > bestLength && lower.find(wanted) != std::string::npos)
            {
                best = i;
                bestLength = wanted.size();
            }
        }
    }
    return best;
}

std::string_view wearableName(int type)
{
    return type >= 0 && type < static_cast<int>(kWearableNames.size())
               ? kWearableNames[static_cast<size_t>(type)]
               : std::string_view();
}

std::optional<int> wearableByName(std::string_view name)
{
    const std::string lower = lowerCase(name);
    for(size_t i = 0; i < kWearableNames.size(); i++)
    {
        if(kWearableNames[i] == lower)
        {
            return static_cast<int>(i);
        }
    }
    return std::nullopt;
}

std::span<const int> outfitOrder()
{
    return kOutfitOrder;
}

Engine::Engine(Host& host, std::string viewer) : host_(host), viewer_(std::move(viewer)) {}

void Engine::setBlacklist(std::string_view list)
{
    blacklist_.clear();
    for(std::string_view part : split(list, ","))
    {
        while(!part.empty() && part.front() == ' ')
        {
            part.remove_prefix(1);
        }
        while(!part.empty() && part.back() == ' ')
        {
            part.remove_suffix(1);
        }
        if(!part.empty())
        {
            blacklist_.push_back(lowerCase(part));
        }
    }
}

void Engine::clear()
{
    if(!rules_.empty())
    {
        revision_++;
    }
    rules_.clear();
    missing_.clear();
    waiting_.clear();
    resolutionDivisor_ = 1;
    if(!environment_.empty() || !skyPreset_.empty())
    {
        environment_.clear();
        skyPreset_.clear();
        environmentRevision_++;
    }
}

bool Engine::handleOwnerSay(const Uuid& object, std::string_view name, std::string_view text)
{
    if(!text.starts_with('@'))
    {
        return false;
    }
    const uint64_t before = revision_;
    std::vector<std::string> failed;
    // What objects ask of us, for finding why something did (or didn't)
    // happen; long messages cut.
    log::info("[rlv] '{}' ({}): {}", name, object.toString(), cutUtf8(std::string(text), 300));
    for(const Command& c : parseCommands(text.substr(1)))
    {
        // Blacklisted: ignored, as if it was done.
        const bool blacklisted = std::ranges::any_of(blacklist_,
                                                     [&](const std::string& b)
                                                     {
                                                         return c.behaviour == b ||
                                                                c.behaviour == b + "_sec" ||
                                                                c.behaviour == b + "_except";
                                                     });
        if(blacklisted)
        {
            continue;
        }
        // Behind one of the object's commands that waits, every later one
        // of its waits too: they're done in the order sent (a lock set,
        // a folder taken off, the lock lifted).
        const bool behind =
            std::ranges::any_of(waiting_, [&](const Waiting& w) { return w.object == object; });
        switch(behind ? Result::Waiting : execute(object, c))
        {
        case Result::Ok:
            break;
        case Result::Waiting:
            log::info("[rlv] @{} waits{}", c.text(),
                      behind ? " (behind another of the object's)" : " for the #RLV folder");
            waiting_.push_back({object, c, -1.0});
            break;
        case Result::Failed:
        case Result::Unknown:
            failed.push_back(c.text());
            break;
        }
    }
    if(!failed.empty())
    {
        std::string list;
        for(const std::string& f : failed)
        {
            list += (list.empty() ? "" : ", ") + f;
        }
        log::info("[rlv] '{}' ({}) fails command : {}", name, object.toString(), list);
    }
    if(revision_ != before)
    {
        host_.restrictionsChanged();
    }
    return true;
}

std::optional<std::string> Engine::handleInstantMessage(std::string_view text) const
{
    while(!text.empty() && (text.back() == ' ' || text.back() == '\n' || text.back() == '\r'))
    {
        text.remove_suffix(1);
    }
    if(equalsIgnoringCase(text, "@version"))
    {
        return "RestrainedLove viewer v" + std::string(kVersion) + " (" + viewer_ + ")";
    }
    if(equalsIgnoringCase(text, "@getblacklist"))
    {
        std::string list;
        for(const std::string& b : blacklist_)
        {
            list += (list.empty() ? "" : ",") + b;
        }
        return list;
    }
    return std::nullopt;
}

void Engine::update(double now)
{
    // Links in #RLV, by what they point to: every 2 s (the inventory may
    // have changed), while there are rules (only they ask).
    if(now - linksIndexedAt_ >= 2.0 && !rules_.empty())
    {
        indexLinks();
        linksIndexedAt_ = now;
    }
    if(waiting_.empty())
    {
        return;
    }
    for(Waiting& w : waiting_)
    {
        if(w.since < 0.0)
        {
            w.since = now;
        }
    }
    constexpr double kPatience = 20.0;
    if(!host_.sharedFoldersReady() && now - waiting_.front().since <= kPatience)
    {
        return;
    }
    // In the order they came; one that still waits holds up its object's
    // later ones. After 20 s, done with what's known (it may never come).
    const uint64_t before = revision_;
    std::vector<Waiting> run = std::exchange(waiting_, {});
    std::set<Uuid> held;
    for(const Waiting& w : run)
    {
        if(held.contains(w.object))
        {
            waiting_.push_back(w);
            continue;
        }
        const bool late = now - w.since > kPatience;
        const Result result = execute(w.object, w.command, !late);
        if(result == Result::Waiting)
        {
            waiting_.push_back(w);
            held.insert(w.object);
        }
        else if(result == Result::Failed || result == Result::Unknown)
        {
            log::info("[rlv] {} fails command : {}", w.object.toString(), w.command.text());
        }
        else if(late)
        {
            log::info("[rlv] @{} waited {:.0f} s for the inventory; done with what's known",
                      w.command.text(), now - w.since);
        }
    }
    if(revision_ != before)
    {
        host_.restrictionsChanged();
    }
}

void Engine::collectGarbage(const std::function<bool(const Uuid&)>& exists)
{
    const uint64_t before = revision_;
    std::vector<Uuid> gone;
    for(const auto& [object, rules] : rules_)
    {
        if(exists(object))
        {
            missing_.erase(object);
        }
        else if(++missing_[object] >= 2)
        {
            gone.push_back(object);
        }
    }
    for(const Uuid& object : gone)
    {
        log::info("[rlv] {} is gone; its rules are lifted", object.toString());
        std::vector<Command> rules = std::move(rules_[object]);
        rules_.erase(object);
        missing_.erase(object);
        revision_++;
        for(const Command& r : rules)
        {
            changed(Command{r.behaviour, r.option, {}}.text(), false);
        }
    }
    if(revision_ != before)
    {
        host_.restrictionsChanged();
    }
}

void Engine::notify(std::string_view text)
{
    // Each channel (and word) once, however many objects listen.
    std::set<std::pair<int32_t, std::string>> said;
    for(const auto& [object, rules] : rules_)
    {
        for(const Command& r : rules)
        {
            if(r.behaviour != "notify")
            {
                continue;
            }
            const size_t semicolon = r.option.find(';');
            const auto channel = parseInt(std::string_view(r.option).substr(0, semicolon));
            const std::string word =
                semicolon == std::string::npos ? std::string() : r.option.substr(semicolon + 1);
            if(!channel || *channel == 0 || (!word.empty() && !containsIgnoringCase(text, word)))
            {
                continue;
            }
            if(said.emplace(*channel, word).second)
            {
                host_.reply(*channel, "/" + std::string(text));
            }
        }
    }
}

void Engine::changed(std::string_view what, bool added)
{
    notify(std::string(what) + (added ? "=n" : "=y"));
}

Engine::Result Engine::execute(const Uuid& object, const Command& c, bool mayWait)
{
    // Wearing from folders: what their links point to known first.
    if(mayWait && c.param == "force" && needsFolders(c))
    {
        if(!host_.sharedFoldersReady())
        {
            return Result::Waiting;
        }
        if(const std::vector<Uuid> folders = folderTargets(object, c);
           !folders.empty() && !host_.folderContentsReady(folders))
        {
            return Result::Waiting;
        }
    }
    log::info("[rlv] Executing: {}", c.text());
    if(c.param == "force" && needsFolders(c))
    {
        indexLinks(); // as the inventory is now
    }
    if(c.behaviour == "clear")
    {
        // "@clear", "@clear=tp"
        clearRules(object,
                   c.param.empty() ? std::string_view(c.option) : std::string_view(c.param));
        return Result::Ok;
    }
    const uint8_t kinds = kindsOf(c.behaviour);
    if(kinds == 0)
    {
        return Result::Unknown;
    }
    if(isAddParam(c.param) || isRemoveParam(c.param))
    {
        if(!(kinds & kRule))
        {
            return Result::Failed;
        }
        return rule(object, c, isAddParam(c.param));
    }
    if(c.param == "force")
    {
        if(!(kinds & kForce))
        {
            return Result::Failed;
        }
        return force(object, c);
    }
    if(const auto channel = parseInt(c.param))
    {
        if(!(kinds & kQuery) || *channel == 0)
        {
            return Result::Failed;
        }
        if(mayWait && needsFolders(c) && !host_.sharedFoldersReady())
        {
            return Result::Waiting;
        }
        return query(object, c, *channel);
    }
    return Result::Failed;
}

Engine::Result Engine::rule(const Uuid& object, const Command& c, bool add)
{
    // Those that need an option, and a valid one.
    static constexpr std::string_view kNeedOption[]{
        "redirchat",
        "rediremote",
        "recvchatfrom",
        "recvemotefrom",
        "sendimto",
        "startimto",
        "recvimfrom",
        "touchthis",
        "showhovertext",
        "editobj",
        "sendchannel_except",
        "notify",
        "camdistmax",
        "camdistmin",
        "setcam_avdistmax",
        "setcam_avdistmin",
        "camzoommax",
        "camzoommin",
        "setcam_fovmin",
        "setcam_fovmax",
        "camdrawmin",
        "camdrawmax",
        "camdrawalphamin",
        "camdrawalphamax",
        "camdrawcolor",
        "camavdist",
        "attachthis",
        "detachthis_except",
        "detachallthis_except",
        "attachthis_except",
        "attachallthis_except",
    };
    if(add && c.option.empty() &&
       std::ranges::find(kNeedOption, c.behaviour) != std::end(kNeedOption))
    {
        return Result::Failed;
    }
    if(add && (c.behaviour == "redirchat" || c.behaviour == "rediremote" ||
               c.behaviour == "sendchannel_except"))
    {
        const auto channel = parseInt(c.option);
        if(!channel || *channel == 0)
        {
            return Result::Failed;
        }
    }
    if(add && c.behaviour == "notify")
    {
        const auto channel = parseInt(std::string_view(c.option).substr(0, c.option.find(';')));
        if(!channel || *channel == 0)
        {
            return Result::Failed;
        }
    }
    const Command stored{c.behaviour, c.option, "n"};
    auto& rules = rules_[object];
    const auto same = [&](const Command& r)
    { return r.behaviour == stored.behaviour && equalsIgnoringCase(r.option, stored.option); };
    const auto found = std::ranges::find_if(rules, same);
    if(add)
    {
        if(found == rules.end())
        {
            rules.push_back(stored);
            revision_++;
            if(c.behaviour != "notify")
            {
                changed(Command{c.behaviour, c.option, {}}.text(), true);
            }
        }
        return Result::Ok;
    }
    if(found != rules.end())
    {
        rules.erase(found);
        revision_++;
        if(c.behaviour != "notify")
        {
            changed(Command{c.behaviour, c.option, {}}.text(), false);
        }
    }
    if(rules.empty())
    {
        rules_.erase(object);
    }
    return Result::Ok;
}

void Engine::clearRules(const Uuid& object, std::string_view filter)
{
    const auto it = rules_.find(object);
    if(it == rules_.end())
    {
        return;
    }
    std::vector<Command> removed;
    std::erase_if(it->second,
                  [&](const Command& r)
                  {
                      const std::string text = Command{r.behaviour, r.option, {}}.text();
                      if(filter.empty() || containsIgnoringCase(text, filter))
                      {
                          removed.push_back(r);
                          return true;
                      }
                      return false;
                  });
    if(it->second.empty())
    {
        rules_.erase(it);
    }
    if(!removed.empty())
    {
        revision_++;
        notify(filter.empty() ? std::string("clear") : "clear:" + std::string(filter));
    }
}

// --- Asking what's held ---

bool Engine::holds(std::string_view behaviour) const
{
    for(const auto& [object, rules] : rules_)
    {
        for(const Command& r : rules)
        {
            if(r.behaviour == behaviour && r.option.empty())
            {
                return true;
            }
        }
    }
    return false;
}

bool Engine::holds(const Uuid& object, std::string_view behaviour, std::string_view option) const
{
    const auto it = rules_.find(object);
    if(it == rules_.end())
    {
        return false;
    }
    return std::ranges::any_of(
        it->second, [&](const Command& r)
        { return r.behaviour == behaviour && equalsIgnoringCase(r.option, option); });
}

bool Engine::holdsOption(std::string_view behaviour, std::string_view option) const
{
    if(option.empty())
    {
        return false;
    }
    for(const auto& [object, rules] : rules_)
    {
        for(const Command& r : rules)
        {
            if(r.behaviour == behaviour && equalsIgnoringCase(r.option, option))
            {
                return true;
            }
        }
    }
    return false;
}

bool Engine::holdsBesides(std::string_view behaviour, const Uuid& except) const
{
    for(const auto& [object, rules] : rules_)
    {
        if(object == except)
        {
            continue;
        }
        for(const Command& r : rules)
        {
            if(r.behaviour == behaviour && r.option.empty())
            {
                return true;
            }
        }
    }
    return false;
}

std::vector<std::string_view> Engine::options(std::string_view behaviour) const
{
    std::vector<std::string_view> out;
    for(const auto& [object, rules] : rules_)
    {
        for(const Command& r : rules)
        {
            if(r.behaviour == behaviour && !r.option.empty() &&
               std::ranges::find(out, std::string_view(r.option)) == out.end())
            {
                out.push_back(r.option);
            }
        }
    }
    return out;
}

bool Engine::restricted(std::string_view behaviour, std::string_view option) const
{
    const std::string o(option);
    return restricted(behaviour, std::span<const std::string>(&o, 1));
}

bool Engine::restricted(std::string_view behaviour, std::span<const std::string> exceptions) const
{
    const std::string secure = std::string(behaviour) + "_sec";
    const bool permissive = holds("permissive");
    for(const auto& [object, rules] : rules_)
    {
        for(const Command& r : rules)
        {
            if(!r.option.empty() || (r.behaviour != behaviour && r.behaviour != secure))
            {
                continue;
            }
            // Secure: only this object's exceptions lift it.
            const bool sameOnly = permissive || r.behaviour == secure;
            const bool excepted = std::ranges::any_of(
                exceptions, [&](const std::string& e)
                { return sameOnly ? holds(object, behaviour, e) : holdsOption(behaviour, e); });
            if(!excepted)
            {
                return true;
            }
        }
    }
    return false;
}

std::optional<float> Engine::least(std::string_view behaviour, std::optional<float> none) const
{
    std::optional<float> out;
    for(const auto& [object, rules] : rules_)
    {
        for(const Command& r : rules)
        {
            if(r.behaviour != behaviour)
            {
                continue;
            }
            const std::optional<float> v = r.option.empty() ? none : parseFloat(r.option);
            if(v && (!out || *v < *out))
            {
                out = v;
            }
        }
    }
    return out;
}

std::optional<float> Engine::greatest(std::string_view behaviour, std::optional<float> none) const
{
    std::optional<float> out;
    for(const auto& [object, rules] : rules_)
    {
        for(const Command& r : rules)
        {
            if(r.behaviour != behaviour)
            {
                continue;
            }
            const std::optional<float> v = r.option.empty() ? none : parseFloat(r.option);
            if(v && (!out || *v > *out))
            {
                out = v;
            }
        }
    }
    return out;
}

// --- Chat and instant messages ---

std::vector<Engine::Chat> Engine::filterChat(std::string_view text, int32_t channel,
                                             uint8_t type) const
{
    const bool emote = text.starts_with("/me ") || text.starts_with("/me'");
    if(channel != 0)
    {
        if(restricted("sendchannel", std::to_string(channel)) ||
           holdsOption("sendchannel_except", std::to_string(channel)))
        {
            return {};
        }
        return {{std::string(text), channel, type}};
    }
    // Said on another channel instead (each of them).
    std::vector<Chat> out;
    for(const std::string_view o : options(emote ? "rediremote" : "redirchat"))
    {
        if(const auto to = parseInt(o); to && *to != 0)
        {
            out.push_back({std::string(text), *to, type});
        }
    }
    if(!out.empty())
    {
        return out;
    }
    std::string said(text);
    if(holds("sendchat"))
    {
        // Only emotes, short and without speech in them.
        if(!emote)
        {
            return {};
        }
        if(!holds("emote"))
        {
            std::string body = said.substr(3);
            if(body.find_first_of("()\"-*=_^") != std::string::npos)
            {
                return {};
            }
            if(const size_t period = body.find('.'); period != std::string::npos)
            {
                body.resize(period);
            }
            said = "/me" + cutUtf8(std::move(body), 30);
        }
    }
    // Louder or quieter than allowed: said as allowed.
    if(type == 2 && holds("chatshout"))
    {
        type = 1;
    }
    if(type == 1 && holds("chatnormal"))
    {
        type = 0;
    }
    if(type == 0 && holds("chatwhisper"))
    {
        type = 1;
    }
    return {{std::move(said), 0, type}};
}

bool Engine::canHearChat(const Uuid& from) const
{
    const std::string id = from.toString();
    return from == host_.self() ||
           (!restricted("recvchat", id) && !holdsOption("recvchatfrom", id));
}

bool Engine::canSeeEmote(const Uuid& from) const
{
    const std::string id = from.toString();
    return from == host_.self() ||
           (!restricted("recvemote", id) && !holdsOption("recvemotefrom", id));
}

bool Engine::canSendGesture() const
{
    return !holds("sendgesture");
}

namespace
{

std::vector<std::string> imExceptions(const Uuid& who, std::string_view group)
{
    std::vector<std::string> out{who.toString()};
    if(!group.empty())
    {
        out.emplace_back(group);
        out.emplace_back("allgroups");
    }
    return out;
}

} // namespace

bool Engine::canSendIm(const Uuid& to, std::string_view group) const
{
    const auto names = imExceptions(to, group);
    return !restricted("sendim", names) &&
           !std::ranges::any_of(names,
                                [&](const std::string& n) { return holdsOption("sendimto", n); });
}

bool Engine::canStartIm(const Uuid& to) const
{
    const std::string id = to.toString();
    return !restricted("startim", id) && !holdsOption("startimto", id);
}

bool Engine::canReceiveIm(const Uuid& from, std::string_view group) const
{
    const auto names = imExceptions(from, group);
    return !restricted("recvim", names) &&
           !std::ranges::any_of(names,
                                [&](const std::string& n) { return holdsOption("recvimfrom", n); });
}

// --- Teleports, sitting, moving ---

bool Engine::canTeleport(Teleport kind) const
{
    if(host_.sitting() && holds("unsit"))
    {
        return false;
    }
    switch(kind)
    {
    case Teleport::Landmark:
        return !holds("tplm");
    case Teleport::Location:
        return !holds("tploc");
    case Teleport::Lure:
        return !holds("tplure") && !holds("tplure_sec");
    }
    return true;
}

bool Engine::acceptsLure(const Uuid& from) const
{
    return holds("accepttp") || holdsOption("accepttp", from.toString());
}

bool Engine::refusesLure(const Uuid& from) const
{
    if(acceptsLure(from))
    {
        return false;
    }
    return restricted("tplure", from.toString()) || (host_.sitting() && holds("unsit"));
}

bool Engine::acceptsTeleportRequest(const Uuid& from) const
{
    return holds("accepttprequest") || holdsOption("accepttprequest", from.toString());
}

bool Engine::refusesTeleportRequest(const Uuid& from) const
{
    return !acceptsTeleportRequest(from) && restricted("tprequest", from.toString());
}

bool Engine::standTeleport() const
{
    return holds("standtp");
}

bool Engine::canSit() const
{
    return !holds("sit") && !holds("interact") && !(host_.sitting() && holds("unsit"));
}

bool Engine::canSitOn(float distance, const Uuid& by) const
{
    if(!canSit())
    {
        return false;
    }
    // The nearest limit of those not the asking object's own.
    std::optional<float> limit;
    for(const auto& [object, rules] : rules_)
    {
        if(!by.isNull() && object == by)
        {
            continue;
        }
        for(const Command& r : rules)
        {
            if(r.behaviour != "sittp")
            {
                continue;
            }
            const std::optional<float> v = r.option.empty() ? 1.5f : parseFloat(r.option);
            if(v && (!limit || *v < *limit))
            {
                limit = v;
            }
        }
    }
    return !limit || distance <= *limit;
}

bool Engine::canStand() const
{
    return !holds("unsit");
}

bool Engine::canTouch(const TouchTarget& t) const
{
    if(holds("interact"))
    {
        return false;
    }
    const std::array ids{t.object.toString(), t.root.toString()};
    for(const std::string& id : ids)
    {
        if(holdsOption("touchthis", id))
        {
            return false;
        }
    }
    if(t.hud)
    {
        return !holds("touchhud") && !holdsOption("touchhud", ids[0]) &&
               !holdsOption("touchhud", ids[1]);
    }
    // Its own @touchme lets it be touched whatever else holds.
    const auto touchMe = [&](const Uuid& id) { return !id.isNull() && holds(id, "touchme", ""); };
    if(touchMe(t.object) || touchMe(t.root))
    {
        return true;
    }
    if(holds("touchall"))
    {
        return false;
    }
    if(t.attachment)
    {
        if(holds("touchattach") || (t.ours && holds("touchattachself")))
        {
            return false;
        }
        if(!t.ours &&
           (holds("touchattachother") || holdsOption("touchattachother", t.wearer.toString())))
        {
            return false;
        }
    }
    else if(restricted("touchworld", std::span<const std::string>(ids)))
    {
        return false;
    }
    std::optional<float> far = least("fartouch", 1.5f);
    if(const auto other = least("touchfar", 1.5f); other && (!far || *other < *far))
    {
        far = other;
    }
    return !far || t.distance <= *far || t.ours;
}

bool Engine::canFly() const
{
    return !holds("fly");
}

bool Engine::canRun() const
{
    return !holds("alwaysrun") && !holds("temprun");
}

bool Engine::acceptsPermissions() const
{
    return holds("acceptpermission");
}

bool Engine::canChangeEnvironment() const
{
    return !holds("setenv");
}

// --- Names, floating text, places ---

bool Engine::namesHidden(const Uuid& avatar) const
{
    bool active = false;
    const std::string id = avatar.isNull() ? std::string() : avatar.toString();
    for(const auto& [object, rules] : rules_)
    {
        for(const Command& r : rules)
        {
            if(r.behaviour != "shownames" && r.behaviour != "shownames_sec")
            {
                continue;
            }
            active = true;
            if(!id.empty() && equalsIgnoringCase(r.option, id))
            {
                return false; // shown: an exception
            }
        }
    }
    return active;
}

bool Engine::nameTagsHidden(const Uuid& avatar) const
{
    if(namesHidden(avatar))
    {
        return true;
    }
    bool active = false;
    const std::string id = avatar.toString();
    for(const auto& [object, rules] : rules_)
    {
        for(const Command& r : rules)
        {
            if(r.behaviour != "shownametags")
            {
                continue;
            }
            active = true;
            if(equalsIgnoringCase(r.option, id))
            {
                return false;
            }
        }
    }
    return active;
}

bool Engine::nearbyHidden() const
{
    return namesHidden() || holds("shownearby") ||
           std::ranges::any_of(rules_,
                               [](const auto& entry)
                               {
                                   return std::ranges::any_of(
                                       entry.second, [](const Command& r)
                                       { return r.behaviour == "shownametags"; });
                               });
}

std::string Engine::dummyName(const Uuid& avatar)
{
    static constexpr std::array<std::string_view, 12> kNames{
        "Someone", "Somebody", "A resident", "A person",   "An individual", "A stranger",
        "A soul",  "A figure", "A being",    "A passerby", "A citizen",     "An unknown person",
    };
    return std::string(kNames[std::hash<Uuid>{}(avatar) % kNames.size()]);
}

bool Engine::hoverTextHidden(const Uuid& object, bool hud) const
{
    if(holds("showhovertextall") || holdsOption("showhovertext", object.toString()))
    {
        return true;
    }
    return hud ? holds("showhovertexthud") : holds("showhovertextworld");
}

bool Engine::inventoryHidden() const
{
    return holds("showinv");
}

bool Engine::mapHidden() const
{
    return holds("showworldmap") || holds("showminimap") || holds("showloc");
}

bool Engine::locationHidden() const
{
    return holds("showloc");
}

CameraLimits Engine::camera() const
{
    // The field of view the zoom multipliers are of (the official viewer's
    // default, 60 degrees).
    constexpr float kDefaultFov = 1.0472f;
    CameraLimits c;
    const auto lower = [](std::optional<float> a, std::optional<float> b)
    {
        return a && b ? std::optional(std::min(*a, *b)) : a ? a : b;
    };
    const auto higher = [](std::optional<float> a, std::optional<float> b)
    {
        return a && b ? std::optional(std::max(*a, *b)) : a ? a : b;
    };
    c.maxDistance =
        lower(least("camdistmax", std::nullopt), least("setcam_avdistmax", std::nullopt));
    // Nor out of the fog's first sphere (a little inside it).
    if(const auto fog = sight())
    {
        c.maxDistance = lower(c.maxDistance, std::max(fog->minDistance - 0.1f, 0.3f));
    }
    c.minDistance =
        higher(greatest("camdistmin", std::nullopt), greatest("setcam_avdistmin", std::nullopt));
    c.locked = holds("camunlock") || holds("setcam_unlock");
    c.minFov = greatest("setcam_fovmin", std::nullopt);
    c.maxFov = least("setcam_fovmax", std::nullopt);
    if(const auto zoomIn = least("camzoommax", std::nullopt); zoomIn && *zoomIn > 0.0f)
    {
        c.minFov = higher(c.minFov, kDefaultFov / *zoomIn);
    }
    if(const auto zoomOut = greatest("camzoommin", std::nullopt); zoomOut && *zoomOut > 0.0f)
    {
        c.maxFov = lower(c.maxFov, kDefaultFov / *zoomOut);
    }
    return c;
}

std::optional<Uuid> Engine::worldTexture() const
{
    if(!holds("camtextures") && !holds("setcam_textures") && options("camtextures").empty() &&
       options("setcam_textures").empty())
    {
        return std::nullopt;
    }
    for(const std::string_view behaviour : {"camtextures", "setcam_textures"})
    {
        for(const std::string_view o : options(behaviour))
        {
            if(const auto id = Uuid::parse(o))
            {
                return *id;
            }
        }
    }
    return Uuid();
}

std::optional<float> Engine::silhouetteDistance() const
{
    return least("camavdist", std::nullopt);
}

std::optional<Sight> Engine::sight() const
{
    // The nearest limits win: the greatest minimums, the least maximums.
    const std::optional<float> near = greatest("camdrawmin", std::nullopt);
    const std::optional<float> far = least("camdrawmax", std::nullopt);
    if(!near && !far)
    {
        return std::nullopt;
    }
    constexpr float kNearest = 0.4f; // the spec's: not a way to force first person
    Sight s;
    s.minDistance = std::max(near ? *near : *far, kNearest);
    s.maxDistance = std::max(far ? *far : s.minDistance, s.minDistance);
    // Two distances: a fog fading in between them, from clear (or
    // alphamin) to solid (or alphamax). One: a sphere there, solid (or
    // alphamax).
    const std::optional<float> alphaMin = greatest("camdrawalphamin", std::nullopt);
    const std::optional<float> alphaMax = least("camdrawalphamax", std::nullopt);
    s.maxAlpha = std::clamp(alphaMax.value_or(1.0f), 0.0f, 1.0f);
    s.minAlpha = s.maxDistance > s.minDistance ? std::clamp(alphaMin.value_or(0.0f), 0.0f, 1.0f)
                                               : s.maxAlpha;
    // Several objects' colors: mixed.
    glm::vec3 sum(0.0f);
    int colors = 0;
    for(const std::string_view o : options("camdrawcolor"))
    {
        const auto parts = split(o, ";");
        if(parts.size() != 3)
        {
            continue;
        }
        glm::vec3 c(0.0f);
        bool ok = true;
        for(int i = 0; i < 3; i++)
        {
            const auto v = parseFloat(parts[static_cast<size_t>(i)]);
            ok = ok && v.has_value();
            c[i] = v ? std::clamp(*v, 0.0f, 1.0f) : 0.0f;
        }
        if(ok)
        {
            sum += c;
            colors++;
        }
    }
    if(colors > 0)
    {
        s.color = sum / static_cast<float>(colors);
    }
    return s;
}

// --- Wearing ---

std::vector<Uuid> Engine::sharedFoldersOf(const Uuid& itemId) const
{
    // Where it is in #RLV: its own folder, and its links' (refreshed by
    // update()).
    std::vector<Uuid> out;
    const inventory::Model* model = host_.inventory();
    const inventory::Item* item = model ? model->item(itemId) : nullptr;
    const Uuid root = host_.sharedRoot();
    if(item && isUnder(*model, root, item->parent))
    {
        out.push_back(item->parent);
    }
    if(const auto links = linkFolders_.find(itemId); links != linkFolders_.end())
    {
        out.insert(out.end(), links->second.begin(), links->second.end());
    }
    return out;
}

bool Engine::inShared(const Uuid& itemId) const
{
    return !sharedFoldersOf(itemId).empty();
}

void Engine::indexLinks()
{
    linkFolders_.clear();
    const inventory::Model* model = host_.inventory();
    const Uuid root = host_.sharedRoot();
    if(!model || root.isNull())
    {
        return;
    }
    std::vector<Uuid> open{root};
    for(size_t guard = 0; !open.empty() && guard < 100000; guard++)
    {
        const Uuid folder = open.back();
        open.pop_back();
        for(const inventory::Item* item : model->items(folder))
        {
            if(item->type == inventory::kLink && !item->linkedId.isNull())
            {
                linkFolders_[item->linkedId].push_back(folder);
            }
        }
        for(const inventory::Folder* child : visibleFolders(*model, folder))
        {
            open.push_back(child->id);
        }
    }
}

bool Engine::canDetach(const WornAttachment& a) const
{
    const std::string_view point = attachPointName(a.point);
    for(const auto& [object, rules] : rules_)
    {
        for(const Command& r : rules)
        {
            if(r.behaviour == "detach" && r.option.empty())
            {
                // The object's own lock.
                if(const auto held = host_.attachmentOf(object); held && held->item == a.item)
                {
                    return false;
                }
            }
            else if((r.behaviour == "detach" || r.behaviour == "remattach") && !point.empty() &&
                    equalsIgnoringCase(r.option, point))
            {
                return false;
            }
            else if(r.behaviour == "remattach" && r.option.empty())
            {
                return false;
            }
        }
    }
    return canRemoveItem(a.item);
}

bool Engine::canAttachAt(int point) const
{
    if(holds("addattach"))
    {
        return false;
    }
    const std::string_view name = attachPointName(point);
    return name.empty() || (!holdsOption("addattach", name) && !holdsOption("detach", name));
}

bool Engine::canWearItem(const Uuid& itemId) const
{
    const bool shared = inShared(itemId);
    if(shared ? holds("sharedwear") : holds("unsharedwear"))
    {
        return false;
    }
    return std::ranges::none_of(sharedFoldersOf(itemId),
                                [&](const Uuid& f) { return folderLocked(f, false); });
}

bool Engine::canRemoveItem(const Uuid& itemId) const
{
    const bool shared = inShared(itemId);
    if(shared ? holds("sharedunwear") : holds("unsharedunwear"))
    {
        return false;
    }
    return std::ranges::none_of(sharedFoldersOf(itemId),
                                [&](const Uuid& f) { return folderLocked(f, true); });
}

bool Engine::canWear(int type) const
{
    return !holds("addoutfit") && !holdsOption("addoutfit", wearableName(type));
}

bool Engine::canTakeOff(int type) const
{
    return !holds("remoutfit") && !holdsOption("remoutfit", wearableName(type));
}

std::vector<Uuid> Engine::foldersOf(const Uuid& object, std::string_view option) const
{
    const inventory::Model* model = host_.inventory();
    if(!model)
    {
        return {};
    }
    std::vector<Uuid> items;
    if(option.empty())
    {
        if(const auto a = host_.attachmentOf(object))
        {
            items.push_back(a->item);
        }
    }
    else if(const auto point = attachPointByName(option))
    {
        for(const WornAttachment& a : host_.attachments())
        {
            if(a.point == *point)
            {
                items.push_back(a.item);
            }
        }
    }
    else if(const auto layer = wearableByName(option))
    {
        for(const WornWearable& w : host_.wearables())
        {
            if(w.type == *layer)
            {
                items.push_back(w.item);
            }
        }
    }
    else if(const auto id = Uuid::parse(option))
    {
        if(const auto a = host_.attachmentOf(*id))
        {
            items.push_back(a->item);
        }
    }
    std::vector<Uuid> folders;
    for(const Uuid& id : items)
    {
        const inventory::Item* item = model->item(id);
        if(item && std::ranges::find(folders, item->parent) == folders.end())
        {
            folders.push_back(item->parent);
        }
    }
    return folders;
}

std::vector<Uuid> Engine::lockFolders(const Uuid& object, const Command& r) const
{
    const inventory::Model* model = host_.inventory();
    if(!model)
    {
        return {};
    }
    // A point, a layer, or nothing: where what's worn there is; else a path.
    if(r.option.empty() || attachPointByName(r.option) || wearableByName(r.option))
    {
        return foldersOf(object, r.option);
    }
    if(const inventory::Folder* f = findPath(*model, host_.sharedRoot(), r.option))
    {
        return {f->id};
    }
    return {};
}

bool Engine::folderLocked(const Uuid& folder, bool detaching) const
{
    const inventory::Model* model = host_.inventory();
    const Uuid root = host_.sharedRoot();
    if(!model || root.isNull() || !isUnder(*model, root, folder))
    {
        return false;
    }
    const std::string_view one = detaching ? "detachthis" : "attachthis";
    const std::string_view all = detaching ? "detachallthis" : "attachallthis";
    const std::string oneExcept = std::string(one) + "_except";
    const std::string allExcept = std::string(all) + "_except";
    // Per object, the nearest folder above (or at) this one that's locked
    // or excepted decides.
    for(const auto& [object, rules] : rules_)
    {
        int lockDepth = std::numeric_limits<int>::max();
        int exceptDepth = std::numeric_limits<int>::max();
        for(const Command& r : rules)
        {
            const bool lock = r.behaviour == one || r.behaviour == all;
            const bool except = r.behaviour == oneExcept || r.behaviour == allExcept;
            if(!lock && !except)
            {
                continue;
            }
            const bool recursive = r.behaviour == all || r.behaviour == allExcept;
            std::vector<Uuid> folders;
            if(lock)
            {
                folders = lockFolders(object, r);
            }
            else if(const inventory::Folder* f = findPath(*model, root, r.option))
            {
                folders.push_back(f->id);
            }
            for(const Uuid& f : folders)
            {
                const auto depth = depthBelow(*model, f, folder);
                if(!depth || (!recursive && *depth != 0))
                {
                    continue;
                }
                int& best = lock ? lockDepth : exceptDepth;
                best = std::min(best, *depth);
            }
        }
        if(lockDepth < exceptDepth)
        {
            return true;
        }
    }
    return false;
}

std::vector<Uuid> Engine::folderTargets(const Uuid& object, const Command& c) const
{
    const inventory::Model* model = host_.inventory();
    const Uuid root = host_.sharedRoot();
    if(!model || root.isNull())
    {
        return {};
    }
    const std::string_view b = c.behaviour;
    std::vector<Uuid> out;
    const auto add = [&](const Uuid& folder, bool recursive)
    {
        const std::vector<Uuid> folders = foldersToWear(*model, folder, recursive);
        out.insert(out.end(), folders.begin(), folders.end());
    };
    if(b.starts_with("attachthis") || b.starts_with("attachallthis") || b == "detachthis" ||
       b == "detachallthis")
    {
        const bool all = b.starts_with("attachallthis") || b == "detachallthis";
        for(const Uuid& f : foldersOf(object, c.option))
        {
            if(isUnder(*model, root, f))
            {
                add(f, all);
            }
        }
    }
    else if(const inventory::Folder* f = findPath(*model, root, c.option))
    {
        add(f->id, b.starts_with("attachall") || b == "detachall");
    }
    return out;
}

bool Engine::needsFolders(const Command& c) const
{
    static constexpr std::string_view kFolderCommands[]{
        "getinv",
        "getinvworn",
        "findfolder",
        "findfolders",
        "getpath",
        "getpathnew",
        "attach",
        "attachover",
        "attachoverorreplace",
        "attachall",
        "attachallover",
        "attachalloverorreplace",
        "detachall",
        "attachthis",
        "attachthisover",
        "attachthisoverorreplace",
        "attachallthis",
        "attachallthisover",
        "attachallthisoverorreplace",
        "detachthis",
        "detachallthis",
    };
    if(std::ranges::find(kFolderCommands, c.behaviour) != std::end(kFolderCommands))
    {
        return true;
    }
    // @detach:<folder>=force (a point isn't one).
    return c.behaviour == "detach" && !c.option.empty() && !attachPointByName(c.option);
}

void Engine::attachFolder(const Uuid& folderId, bool recursive, bool replace)
{
    Replaced replaced;
    attachFolder(folderId, recursive, replace, replaced);
}

void Engine::attachFolder(const Uuid& folderId, bool recursive, bool replace, Replaced& replaced)
{
    const inventory::Model* model = host_.inventory();
    const inventory::Folder* folder = model ? model->folder(folderId) : nullptr;
    if(!folder)
    {
        return;
    }
    // A folder whose name starts with '+' adds to what's worn.
    const bool add = !replace || folder->name.starts_with('+');
    const std::vector<WornAttachment> attachments = host_.attachments();
    const std::vector<WornWearable> wearables = host_.wearables();
    std::vector<Host::Attach> attach;
    const auto skip = [](const inventory::Item& item, std::string_view why)
    { log::info("[rlv] Not attaching '{}': {}", item.name, why); };
    const auto wearIn = [&](const inventory::Folder& f)
    {
        if(const size_t unknown = unknownLinks(*model, f.id))
        {
            log::info("[rlv] '{}': {} link(s) to items that aren't known", f.name, unknown);
        }
        // Locked where it's worn from (a link's folder, not its item's).
        if(folderLocked(f.id, false))
        {
            log::info("[rlv] Not attaching from '{}': the folder is locked", f.name);
            return;
        }
        for(const inventory::Item* item : wearableItems(*model, f.id))
        {
            const bool worn =
                std::ranges::any_of(attachments,
                                    [&](const auto& a) { return a.item == item->id; }) ||
                std::ranges::any_of(wearables, [&](const auto& w) { return w.item == item->id; });
            if(worn)
            {
                skip(*item, "already worn");
                continue;
            }
            if(!canWearItem(item->id))
            {
                skip(*item, "the shared folder rules don't allow it");
                continue;
            }
            if(item->type == inventory::kObject)
            {
                // Its point from its name, or (no-modify items, one to a
                // folder) its folder's.
                const int point =
                    attachPointInName(item->name).value_or(attachPointInName(f.name).value_or(0));
                if(!canAttachAt(point))
                {
                    skip(*item, std::format("{} is locked", point ? attachPointName(point)
                                                                  : std::string_view("attaching")));
                    continue;
                }
                // The first for a point replaces what's there; the rest
                // (several on one point) are added beside it.
                bool replacing = !add && point != 0 && replaced.points.insert(point).second;
                for(const WornAttachment& a : attachments)
                {
                    if(replacing && a.point == point && !canDetach(a))
                    {
                        replacing = false; // a locked one stays: added beside it
                    }
                }
                attach.push_back({item->id, point, replacing});
            }
            else
            {
                const int type = static_cast<int>(item->flags & 0xff);
                if(!canWear(type))
                {
                    skip(*item, std::format("the {} layer is locked", wearableName(type)));
                    continue;
                }
                // Body parts always replace (one of each); so does the first
                // clothing of a layer unless added. What's replaced must be
                // able to come off.
                const bool replacing =
                    isBodyPart(type) || (!add && replaced.layers.insert(type).second);
                bool removable = true;
                for(const WornWearable& w : wearables)
                {
                    if(w.type == type && (!canTakeOff(type) || !canRemoveItem(w.item)))
                    {
                        removable = false;
                    }
                }
                if(replacing && !removable)
                {
                    if(isBodyPart(type))
                    {
                        skip(*item, std::format("the {} worn is locked", wearableName(type)));
                        continue;
                    }
                    host_.wear(item->id, false);
                }
                else
                {
                    host_.wear(item->id, replacing);
                }
            }
        }
    };
    wearIn(*folder);
    for(const inventory::Folder* child : visibleFolders(*model, folderId))
    {
        if(recursive)
        {
            attachFolder(child->id, true, replace, replaced);
        }
        else if(attachPointInName(child->name))
        {
            wearIn(*child); // a no-modify item's folder
        }
    }
    if(!attach.empty())
    {
        host_.attach(attach);
    }
}

void Engine::detachFolder(const Uuid& folderId, bool recursive)
{
    const inventory::Model* model = host_.inventory();
    if(!model || !model->folder(folderId))
    {
        return;
    }
    const std::vector<WornAttachment> attachments = host_.attachments();
    const std::vector<WornWearable> wearables = host_.wearables();
    std::vector<WornAttachment> off;
    const auto removeIn = [&](const Uuid& f)
    {
        const inventory::Folder* folder = model->folder(f);
        const std::string_view name = folder ? std::string_view(folder->name) : "?";
        if(const size_t unknown = unknownLinks(*model, f))
        {
            log::info("[rlv] '{}': {} link(s) to items that aren't known", name, unknown);
        }
        if(folderLocked(f, true))
        {
            log::info("[rlv] Not taking off what's in '{}': the folder is locked", name);
            return;
        }
        for(const inventory::Item* item : wearableItems(*model, f))
        {
            for(const WornAttachment& a : attachments)
            {
                if(a.item == item->id)
                {
                    off.push_back(a);
                }
            }
            for(const WornWearable& w : wearables)
            {
                if(w.item != item->id)
                {
                    continue;
                }
                if(isBodyPart(w.type))
                {
                    log::info("[rlv] Not taking off '{}': a body part", item->name);
                }
                else if(!canTakeOff(w.type) || !canRemoveItem(w.item))
                {
                    log::info("[rlv] Not taking off '{}': it's locked", item->name);
                }
                else
                {
                    host_.takeOff(w.item);
                }
            }
        }
    };
    removeIn(folderId);
    for(const inventory::Folder* child : visibleFolders(*model, folderId))
    {
        if(recursive)
        {
            detachFolder(child->id, true);
        }
        else if(attachPointInName(child->name))
        {
            removeIn(child->id);
        }
    }
    detachItems(off);
}

void Engine::detachItems(std::span<const WornAttachment> items)
{
    std::vector<Uuid> off;
    const inventory::Model* model = host_.inventory();
    for(const WornAttachment& a : items)
    {
        if(!canDetach(a))
        {
            const inventory::Item* item = model ? model->item(a.item) : nullptr;
            log::info("[rlv] Not detaching '{}': it's locked",
                      item ? item->name : a.item.toString());
        }
        else if(std::ranges::find(off, a.item) == off.end())
        {
            off.push_back(a.item);
        }
    }
    if(!off.empty())
    {
        host_.detach(off);
    }
}

// --- One-shot commands ---

Engine::Result Engine::force(const Uuid& object, const Command& c)
{
    const std::string_view b = c.behaviour;
    const inventory::Model* model = host_.inventory();
    const Uuid root = host_.sharedRoot();
    const auto sharedFolder = [&](std::string_view path) -> const inventory::Folder*
    {
        const inventory::Folder* f =
            model && !root.isNull() ? findPath(*model, root, path) : nullptr;
        if(!f)
        {
            log::info("[rlv] No shared folder '{}'{}", path,
                      root.isNull() ? " (there's no #RLV folder)" : "");
        }
        return f;
    };

    if(b == "sit")
    {
        const auto target = Uuid::parse(c.option);
        if(!target)
        {
            return Result::Failed;
        }
        const auto here = host_.agentPosition();
        const auto there = host_.objectPosition(*target);
        if(!there)
        {
            return Result::Failed;
        }
        const float distance = here ? static_cast<float>(glm::distance(*here, *there)) : 0.0f;
        if(canSitOn(distance, object))
        {
            host_.sit(*target);
        }
        return Result::Ok;
    }
    if(b == "unsit")
    {
        if(host_.sitting() && canStand())
        {
            host_.standUp();
        }
        return Result::Ok;
    }
    if(b == "sitground")
    {
        if(!holds("sit") && (!host_.sitting() || canStand()))
        {
            host_.sitOnGround();
        }
        return Result::Ok;
    }
    if(b == "tpto")
    {
        if(holdsBesides("tploc", object) || (host_.sitting() && holdsBesides("unsit", object)))
        {
            return Result::Ok; // not allowed: silently not done
        }
        std::string_view where = c.option;
        std::optional<float> lookAt;
        if(const size_t semicolon = where.find(';'); semicolon != std::string_view::npos)
        {
            lookAt = parseFloat(where.substr(semicolon + 1));
            where = where.substr(0, semicolon);
        }
        const auto parts = split(where, "/");
        if(parts.size() < 3)
        {
            return Result::Failed;
        }
        std::array<float, 3> xyz{};
        for(size_t i = 0; i < 3; i++)
        {
            const auto v = parseFloat(parts[parts.size() - 3 + i]);
            if(!v)
            {
                return Result::Failed;
            }
            xyz[i] = *v;
        }
        if(parts.size() == 3)
        {
            host_.teleportTo(glm::dvec3(xyz[0], xyz[1], xyz[2]), lookAt);
        }
        else
        {
            std::string region;
            for(size_t i = 0; i + 3 < parts.size(); i++)
            {
                region += (i ? "/" : "") + std::string(parts[i]);
            }
            host_.teleportTo(region, glm::vec3(xyz[0], xyz[1], xyz[2]), lookAt);
        }
        return Result::Ok;
    }
    if(b == "setrot")
    {
        const auto angle = parseFloat(c.option);
        if(!angle)
        {
            return Result::Failed;
        }
        host_.setRotation(*angle);
        return Result::Ok;
    }
    if(b == "adjustheight")
    {
        // "<cm>", or "<pelvis to foot>;<factor>[;<delta>]": floating by how
        // much shorter our legs are than that (scaled), plus the delta.
        const auto parts = split(c.option, ";");
        float height = 0.0f;
        if(parts.size() == 1)
        {
            const auto cm = parseFloat(parts[0]);
            if(!cm)
            {
                return Result::Failed;
            }
            height = *cm / 100.0f;
        }
        else if(parts.size() <= 3)
        {
            const auto reference = parseFloat(parts[0]);
            const auto factor = parseFloat(parts[1]);
            const auto delta = parts.size() == 3 ? parseFloat(parts[2]) : std::optional(0.0f);
            const auto ours = host_.pelvisToFoot();
            if(!reference || !factor || !delta)
            {
                return Result::Failed;
            }
            if(!ours)
            {
                log::info("[rlv] @adjustheight: our shape isn't known yet");
                return Result::Ok;
            }
            height = (*reference - *ours) * *factor + *delta;
        }
        else
        {
            return Result::Failed;
        }
        host_.setHoverHeight(std::clamp(height, -3.0f, 3.0f));
        return Result::Ok;
    }
    if(b == "setcam_fov")
    {
        auto fov = parseFloat(c.option);
        if(!fov || *fov <= 0.0f)
        {
            return Result::Failed;
        }
        const CameraLimits limits = camera();
        if(limits.minFov)
        {
            fov = std::max(*fov, *limits.minFov);
        }
        if(limits.maxFov)
        {
            fov = std::min(*fov, *limits.maxFov);
        }
        host_.setCameraFov(*fov);
        return Result::Ok;
    }
    if(b == "detachme")
    {
        if(const auto a = host_.attachmentOf(object))
        {
            detachItems(std::span(&*a, 1));
        }
        return Result::Ok;
    }
    if(b == "detach" || b == "remattach")
    {
        const std::vector<WornAttachment> worn = host_.attachments();
        std::vector<WornAttachment> off;
        if(c.option.empty())
        {
            off = worn;
        }
        else if(const auto point = attachPointByName(c.option))
        {
            std::ranges::copy_if(worn, std::back_inserter(off),
                                 [&](const WornAttachment& a) { return a.point == *point; });
        }
        else if(const auto id = b == "remattach" ? Uuid::parse(c.option) : std::nullopt)
        {
            if(const auto a = host_.attachmentOf(*id))
            {
                off.push_back(*a);
            }
        }
        else if(b == "detach")
        {
            // A shared folder.
            if(const inventory::Folder* f = sharedFolder(c.option))
            {
                detachFolder(f->id, false);
            }
            return Result::Ok;
        }
        else
        {
            return Result::Failed;
        }
        detachItems(off);
        return Result::Ok;
    }
    if(b == "remoutfit")
    {
        std::optional<int> layer;
        if(!c.option.empty())
        {
            layer = wearableByName(c.option);
            if(!layer)
            {
                return Result::Failed;
            }
        }
        for(const WornWearable& w : host_.wearables())
        {
            if((!layer || w.type == *layer) && !isBodyPart(w.type) && canTakeOff(w.type) &&
               canRemoveItem(w.item))
            {
                host_.takeOff(w.item);
            }
        }
        return Result::Ok;
    }
    if(b == "attach" || b == "attachoverorreplace" || b == "attachover" || b == "attachall" ||
       b == "attachalloverorreplace" || b == "attachallover" || b == "detachall")
    {
        const inventory::Folder* f = sharedFolder(c.option);
        if(!f || c.option.empty())
        {
            return Result::Failed;
        }
        if(b == "detachall")
        {
            detachFolder(f->id, true);
        }
        else
        {
            const bool all = b.starts_with("attachall");
            const bool over = b == "attachover" || b == "attachallover";
            attachFolder(f->id, all, !over);
        }
        return Result::Ok;
    }
    if(b.starts_with("attachthis") || b.starts_with("attachallthis") || b == "detachthis" ||
       b == "detachallthis")
    {
        const bool all = b.starts_with("attachallthis") || b == "detachallthis";
        const std::vector<Uuid> folders = foldersOf(object, c.option);
        if(folders.empty())
        {
            log::info("[rlv] @{}: nothing worn there, so no folder", c.text());
        }
        for(const Uuid& f : folders)
        {
            if(!model || root.isNull() || !isUnder(*model, root, f))
            {
                log::info("[rlv] @{}: its folder isn't in #RLV", c.text());
                continue;
            }
            if(b.starts_with("detach"))
            {
                detachFolder(f, all);
            }
            else
            {
                const bool over = b.ends_with("thisover");
                attachFolder(f, all, !over);
            }
        }
        return Result::Ok;
    }
    if(b == "setgroup")
    {
        if(!holdsBesides("setgroup", object))
        {
            host_.setGroup(c.option);
        }
        return Result::Ok;
    }
    if(b.starts_with("setdebug_"))
    {
        if(holdsBesides("setdebug", object))
        {
            return Result::Ok;
        }
        const std::string_view name = b.substr(9);
        if(name == "avatarsex")
        {
            debugAvatarSex_ = c.option;
        }
        else if(name == "restrainedloveforbidgivetorlv")
        {
            debugForbidGive_ = c.option == "1" || equalsIgnoringCase(c.option, "true") ? "1" : "0";
        }
        else if(name == "renderresolutiondivisor")
        {
            const auto n = parseInt(c.option);
            if(!n)
            {
                return Result::Failed;
            }
            resolutionDivisor_ = static_cast<uint32_t>(std::clamp(*n, 1, 64));
            revision_++; // seen as a change
        }
        else
        {
            log::info("[rlv] @setdebug_{} isn't a setting scripts may change", name);
        }
        return Result::Ok;
    }
    if(b.starts_with("setenv_"))
    {
        if(holdsBesides("setenv", object))
        {
            return Result::Ok;
        }
        const std::string_view name = b.substr(7);
        // The time of day, a preset and resetting start over: what was set
        // before goes.
        const auto startOver = [&]
        {
            environment_.clear();
            environmentRevision_++;
        };
        if(name == "daytime")
        {
            const auto t = parseFloat(c.option);
            if(!t)
            {
                return Result::Failed;
            }
            startOver();
            if(*t < 0.0f && !skyPreset_.empty())
            {
                skyPreset_.clear();
                host_.setSkyPreset({});
            }
            host_.setDayTime(*t < 0.0f ? -1.0f : std::min(*t, 1.0f));
        }
        else if(name == "reset")
        {
            startOver();
            if(!skyPreset_.empty())
            {
                skyPreset_.clear();
                host_.setSkyPreset({});
            }
            host_.setDayTime(-1.0f);
        }
        else if(name == "preset" || name == "asset")
        {
            startOver();
            skyPreset_ = c.option;
            host_.setSkyPreset(c.option);
        }
        else if(isSkySetting(name))
        {
            // Checked on a sky of its own (the value must read).
            environment::SkySettings test;
            if(!applySkySetting(test, name, c.option))
            {
                return Result::Failed;
            }
            std::erase_if(environment_, [&](const auto& e) { return e.first == name; });
            environment_.emplace_back(std::string(name), c.option);
            environmentRevision_++;
        }
        else
        {
            return Result::Failed;
        }
        return Result::Ok;
    }
    return Result::Failed;
}

// --- Questions ---

Engine::Result Engine::query(const Uuid& object, const Command& c, int32_t channel)
{
    const std::string_view b = c.behaviour;
    const inventory::Model* model = host_.inventory();
    const Uuid root = host_.sharedRoot();
    const auto answer = [&](std::string_view text)
    {
        host_.reply(channel, text);
        return Result::Ok;
    };

    if(b == "version")
    {
        return answer("RestrainedLife viewer v" + std::string(kVersion) + " (" + viewer_ + ")");
    }
    if(b == "versionnew")
    {
        return answer("RestrainedLove viewer v" + std::string(kVersion) + " (" + viewer_ + ")");
    }
    if(b == "versionnum" || b == "versionnumbl")
    {
        std::string text = std::to_string(kVersionNumber);
        if(b == "versionnumbl")
        {
            for(const std::string& bl : blacklist_)
            {
                text += "," + bl;
            }
        }
        return answer(text);
    }
    if(b == "getblacklist")
    {
        std::string text;
        for(const std::string& bl : blacklist_)
        {
            if(c.option.empty() || bl.find(lowerCase(c.option)) != std::string::npos)
            {
                text += (text.empty() ? "" : ",") + bl;
            }
        }
        return answer(text);
    }
    if(b == "getstatus" || b == "getstatusall")
    {
        std::string_view part = c.option;
        std::string separator = "/";
        if(const size_t semicolon = part.find(';'); semicolon != std::string_view::npos)
        {
            if(semicolon + 1 < part.size())
            {
                separator = std::string(part.substr(semicolon + 1));
            }
            part = part.substr(0, semicolon);
        }
        std::string text;
        std::vector<std::string> seen;
        for(const auto& [holder, rules] : rules_)
        {
            if(b == "getstatus" && holder != object)
            {
                continue;
            }
            for(const Command& r : rules)
            {
                const std::string rule = Command{r.behaviour, r.option, {}}.text();
                if((!part.empty() && !containsIgnoringCase(rule, part)) ||
                   std::ranges::find(seen, rule) != seen.end())
                {
                    continue;
                }
                seen.push_back(rule);
                text += separator + rule;
            }
        }
        return answer(text);
    }
    if(b == "getsitid")
    {
        const Uuid on = host_.sittingOn();
        return answer(on.isNull() ? std::string(kNullKey) : on.toString());
    }
    if(b == "getoutfit")
    {
        const std::vector<WornWearable> worn = host_.wearables();
        const auto wearing = [&](int type)
        {
            return std::ranges::any_of(worn, [&](const WornWearable& w) { return w.type == type; });
        };
        if(!c.option.empty())
        {
            const auto layer = wearableByName(c.option);
            return layer ? answer(wearing(*layer) ? "1" : "0") : Result::Failed;
        }
        std::string text;
        for(const int type : outfitOrder())
        {
            text += wearing(type) ? '1' : '0';
        }
        return answer(text);
    }
    if(b == "getattach")
    {
        const std::vector<WornAttachment> worn = host_.attachments();
        const auto on = [&](int point)
        {
            return std::ranges::any_of(worn,
                                       [&](const WornAttachment& a) { return a.point == point; });
        };
        if(!c.option.empty())
        {
            const auto point = attachPointByName(c.option);
            return point ? answer(on(*point) ? "1" : "0") : Result::Failed;
        }
        std::string text = "0";
        for(int point = 1; point < kAttachPoints; point++)
        {
            text += on(point) ? '1' : '0';
        }
        return answer(text);
    }
    if(b == "getinv" || b == "getinvworn")
    {
        const inventory::Folder* f =
            model && !root.isNull() ? findPath(*model, root, c.option) : nullptr;
        if(!f)
        {
            return answer("");
        }
        if(b == "getinv")
        {
            return answer(listFolders(*model, f->id));
        }
        const std::vector<WornAttachment> attachments = host_.attachments();
        const std::vector<WornWearable> wearables = host_.wearables();
        return answer(listWorn(*model, f->id,
                               [&](const Uuid& item)
                               {
                                   return std::ranges::any_of(attachments, [&](const auto& a)
                                                              { return a.item == item; }) ||
                                          std::ranges::any_of(wearables, [&](const auto& w)
                                                              { return w.item == item; });
                               }));
    }
    if(b == "findfolder" || b == "findfolders")
    {
        std::string_view terms = c.option;
        std::string separator = ",";
        if(b == "findfolders")
        {
            if(const size_t semicolon = terms.find(';'); semicolon != std::string_view::npos)
            {
                separator = std::string(terms.substr(semicolon + 1));
                terms = terms.substr(0, semicolon);
            }
        }
        std::vector<std::string> words;
        for(std::string_view t : split(terms, "&&"))
        {
            if(!t.empty())
            {
                words.emplace_back(t);
            }
        }
        if(!model || root.isNull())
        {
            return answer("");
        }
        std::string text;
        for(const std::string& path : findFolders(*model, root, words, b == "findfolders"))
        {
            text += (text.empty() ? "" : separator) + path;
        }
        return answer(text);
    }
    if(b == "getpath" || b == "getpathnew")
    {
        std::string text;
        if(model && !root.isNull())
        {
            for(const Uuid& f : foldersOf(object, c.option))
            {
                if(const auto path = pathOf(*model, root, f))
                {
                    text += (text.empty() ? "" : ",") + *path;
                    if(b == "getpath")
                    {
                        break;
                    }
                }
            }
        }
        return answer(text);
    }
    if(b == "getgroup")
    {
        const std::string group = host_.activeGroup();
        return answer(group.empty() ? "none" : group);
    }
    if(b.starts_with("getcam_"))
    {
        const CameraLimits limits = camera();
        const std::string_view what = b.substr(7);
        if(what == "avdistmin")
        {
            return answer(formatFloat(limits.minDistance.value_or(0.0f)));
        }
        if(what == "avdistmax")
        {
            return answer(formatFloat(limits.maxDistance.value_or(1000.0f)));
        }
        if(what == "fovmin")
        {
            return answer(formatFloat(limits.minFov.value_or(0.1745f)));
        }
        if(what == "fovmax")
        {
            return answer(formatFloat(limits.maxFov.value_or(3.0f)));
        }
        if(what == "zoommin")
        {
            return answer(formatFloat(greatest("camzoommin", std::nullopt).value_or(1.0f)));
        }
        if(what == "fov")
        {
            return answer(formatFloat(host_.cameraFov()));
        }
        return Result::Failed;
    }
    if(b.starts_with("getdebug_"))
    {
        const std::string_view name = b.substr(9);
        if(name == "avatarsex")
        {
            return answer(debugAvatarSex_);
        }
        if(name == "restrainedloveforbidgivetorlv")
        {
            return answer(debugForbidGive_);
        }
        if(name == "restrainedlovenosetenv")
        {
            return answer("0");
        }
        if(name == "renderresolutiondivisor")
        {
            return answer(std::to_string(resolutionDivisor_));
        }
        if(name == "windlightuseatmosshaders")
        {
            return answer("1");
        }
        return answer("");
    }
    if(b.starts_with("getenv_"))
    {
        const std::string_view name = b.substr(7);
        if(name == "daytime")
        {
            const auto t = host_.dayTime();
            return answer(formatFloat(t.value_or(-1.0f)));
        }
        if(name == "preset" || name == "asset")
        {
            return answer(skyPreset_);
        }
        // What a script set (the rainbow's too, which the sky doesn't
        // keep), else the sky as it is.
        for(auto it = environment_.rbegin(); it != environment_.rend(); ++it)
        {
            if(it->first == name)
            {
                return answer(it->second);
            }
        }
        return answer(host_.environmentValue(name));
    }
    return Result::Failed;
}

} // namespace viewer::rlv
