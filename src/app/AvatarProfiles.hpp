#pragma once

// Residents' profiles, as the official viewer's LLAvatarPropertiesProcessor
// asks for them: GET <AgentProfile capability>/<avatar id> (LLSD), the
// reply's picture (sl_image_id), about text, when they were born
// (member_since, which hide_age keeps to the day and month for others),
// partner, account (charter_member: Resident, Trial, Charter Member, Linden
// Lab Employee; or a special caption), payment info, groups and picks
// (their names), and First Life's picture and text. Kept for the session;
// asked again when someone's profile is opened anew. A pick's details
// (its picture, place and description) come apart, from the region
// (PickInfoReply to "pickinforequest"): asked for each pick once its
// profile comes. No UI (ProfileView shows one).

#include "viewer/core/MessageQueue.hpp"
#include "viewer/core/Uuid.hpp"
#include "viewer/llsd/Value.hpp"
#include "viewer/net/HttpClient.hpp"

#include <glm/vec3.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace viewer
{

struct AvatarProfile
{
    Uuid id;
    Uuid image;          // the Second Life picture (null: none)
    Uuid firstLifeImage; // null: none
    Uuid partner;        // null: none
    std::string about;
    std::string firstLifeAbout;
    std::optional<std::chrono::sys_days> bornOn; // UTC (the grid's own day)
    bool hideAge = false;                        // only the day and month to others
    // charter_member: 0 Resident, 1 Trial, 2 Charter Member, 3 Linden Lab
    // Employee; or a special account's own caption (no index then).
    int captionIndex = 0;
    std::string caption;
    std::string customerType; // "Lifetime", "Premium_Plus", ... (as sent)
    bool online = false;      // as the grid tells us (only if they let us see it)
    bool identified = false;  // payment info on file
    bool transacted = false;  // payment info used
    struct Group
    {
        Uuid id;
        std::string name;
        Uuid insignia; // null: none
    };
    std::vector<Group> groups;
    struct Pick
    {
        Uuid id;
        std::string name;
    };
    std::vector<Pick> picks;
};

// A pick's details (PickInfoReply).
struct PickInfo
{
    Uuid id;
    Uuid creator;
    std::string name;
    std::string description;
    Uuid snapshot;          // null: none
    std::string parcelName; // OriginalName: the parcel's, when it was picked
    std::string simName;
    glm::dvec3 global{0.0}; // where (meters on the grid)
};
// "Parcel, Region (128, 64, 22)", leaving out what's empty
// (LLPanelPickInfo::createLocationText, without the owner).
std::string pickLocation(const PickInfo& pick);

// The capability's reply for `asked`; nothing if it isn't one (no id, or
// another's).
std::optional<AvatarProfile> parseAvatarProfile(const llsd::Value& reply, const Uuid& asked);
// "Resident", "Charter Member", ... or the special caption
// (LLAvatarPropertiesProcessor::accountType).
std::string accountType(const AvatarProfile& profile);
// "Payment info used", "Payment info on file", "No payment info on file";
// empty for Lindens and special accounts, whose isn't shown
// (LLAvatarPropertiesProcessor::paymentInfo).
std::string paymentInfo(const AvatarProfile& profile);
// The badge by their name (llpanelprofile.cpp fillAccountStatus):
// "Linden", "Beta", "Lifetime", ... ; empty: none.
std::string profileBadge(const AvatarProfile& profile);
// How long since they were born, in words ("12 years 3 months", "5
// weeks", "2 days", "Born today"), as LLDateUtil::ageFromDate.
std::string profileAge(std::chrono::sys_days bornOn, std::chrono::sys_days today);
// "June 23, 2003", or "June 23" for those hiding their age.
std::string profileBirthday(std::chrono::sys_days bornOn, bool withYear);

class AvatarProfiles
{
public:
    explicit AvatarProfiles(net::HttpClient& http);
    AvatarProfiles(const AvatarProfiles&) = delete;
    AvatarProfiles& operator=(const AvatarProfiles&) = delete;

    enum class State : uint8_t
    {
        Loading,
        Ready,
        Failed,
    };
    struct Entry
    {
        State state = State::Loading;
        AvatarProfile profile; // its last good one (Ready, or asked again)
        bool known = false;    // `profile` has come at least once
    };
    // Wants `who`'s profile: asked for at the next update() with a
    // capability, unless it's here already (`again`: asked anyway, kept
    // shown meanwhile).
    void request(const Uuid& who, bool again = false);
    // Each frame: sends what's wanted (empty capability: not yet, while
    // logging in) and takes the answers.
    void update(std::string_view capability);
    const Entry* find(const Uuid& who) const;
    // Picks whose details should be asked for (creator, pick), once.
    struct PickRequest
    {
        Uuid creator;
        Uuid pick;
    };
    std::vector<PickRequest> takePickRequests() { return std::exchange(pickRequests_, {}); }
    // A pick's details came.
    void pickInfo(PickInfo info);
    // Null until they come.
    const PickInfo* pick(const Uuid& id) const;
    // Changes whenever an answer comes.
    uint64_t version() const { return version_; }
    // Logged out: nothing kept, nothing asked.
    void clear();

private:
    struct Answer
    {
        Uuid who;
        std::optional<AvatarProfile> profile; // nothing: failed
    };
    net::HttpClient& http_;
    std::unique_ptr<net::HttpRequestGroup> requests_;
    std::shared_ptr<MessageQueue<Answer>> answers_ = std::make_shared<MessageQueue<Answer>>();
    std::unordered_map<Uuid, Entry> entries_;
    std::vector<Uuid> wanted_; // not yet sent
    std::unordered_map<Uuid, PickInfo> picks_;
    std::vector<PickRequest> pickRequests_;
    uint64_t version_ = 0;
};

} // namespace viewer
