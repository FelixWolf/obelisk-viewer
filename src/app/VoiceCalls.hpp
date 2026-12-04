#pragma once

// Voice calls: one to one, a group's, an ad-hoc chat's, as the official
// viewer makes them over WebRTC (llimview.cpp, llvoicechannel.cpp; its
// one-to-one calls as ad-hoc ones). One at a time.
//
// Ours: a call to someone asks the grid to ring them (ChatSessionRequest
// "start p2p voice"); a group's first starts its chat (an instant message,
// IM_SESSION_GROUP_START); then the session's channel is asked for ("call":
// its credentials), and the voice client joins it. One to one, it rings
// until they're in it, and ends when they leave.
// Theirs: an invitation comes on the event queue (ChatterBoxInvitation
// with "voice": its channel), shown to answer or decline ("accept
// invitation", then joined; "decline p2p voice" or "decline invitation").
//
// What to ask the grid is taken (takePosts, takeGroupStarts) and sent by
// the app, which gives back the answers, and what the voice client says
// of the call (update). Times are seconds on any one clock.

#include "viewer/core/Uuid.hpp"
#include "viewer/llsd/Value.hpp"
#include "viewer/voice/Messages.hpp"

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace viewer
{

class VoiceCalls
{
public:
    // Ringing this long without an answer: none's coming.
    static constexpr double kRingSeconds = 60.0;
    // Joining a channel this long without its being up: it won't be.
    static constexpr double kConnectSeconds = 30.0;
    // One to one, the other gone this long: they've hung up.
    static constexpr double kGoneSeconds = 3.0;
    // A group's chat's start answered by this, or the channel's asked anyway.
    static constexpr double kGroupStartSeconds = 4.0;

    enum class Kind : uint8_t
    {
        Direct, // one to one
        Group,
        AdHoc,
    };
    enum class State : uint8_t
    {
        Starting,   // asking for the channel
        Ringing,    // ours, one to one: in it, waiting for them
        Connecting, // joining the channel
        Connected,
    };
    struct Call
    {
        Uuid session;
        Kind kind = Kind::Direct;
        Uuid other; // one to one: who with
        std::string name;
        bool outgoing = true;
        State state = State::Starting;
        double since = 0.0; // in this state
        std::optional<voice::CallChannel> channel;
        std::vector<Uuid> participants; // others in it
    };
    struct Invitation
    {
        Uuid session;
        Kind kind = Kind::Direct;
        Uuid from;
        std::string fromName;
        std::string sessionName; // a group's, an ad-hoc chat's
        std::optional<voice::CallChannel> channel;
        double at = 0.0;
    };

    // Calls (hanging up one we're in). `session`: the conversation's (one
    // to one: the two ids XORed; a group's: its id).
    void call(Kind kind, const Uuid& session, const Uuid& other, std::string name, double now);
    // ChatterBoxInvitation's body, if it's a call's (else false).
    bool invited(const llsd::Value& body, double now);
    void answer(const Uuid& session, double now);
    void decline(const Uuid& session);
    void hangUp(std::string why = "You hung up.");

    // What the voice client says of the call's channel.
    struct Heard
    {
        bool up = false;
        bool refused = false;
        std::vector<Uuid> participants; // others in it
    };
    void update(const Heard& heard, double now);

    // To send: ChatSessionRequest posts (their ids, to give back with the
    // answer), and groups' chats to start.
    struct Post
    {
        uint64_t id = 0;
        llsd::Value body;
    };
    std::vector<Post> takePosts() { return std::exchange(posts_, {}); }
    std::vector<Uuid> takeGroupStarts() { return std::exchange(groupStarts_, {}); }
    // A post's answer (status 200..299: ok).
    void answered(uint64_t id, int status, const llsd::Value& body, double now);
    // A chat's start answered (ChatterBoxSessionStartReply).
    void sessionStarted(const Uuid& session, double now);

    // The channel to be in (nothing: none).
    std::optional<voice::CallChannel> channel() const;
    const std::optional<Call>& current() const { return call_; }
    const std::deque<Invitation>& invitations() const { return invitations_; }
    // What happened, to tell (a call started or ended, and why), once.
    std::vector<std::string> takeNotes() { return std::exchange(notes_, {}); }
    // Changes when anything shown might have.
    uint64_t version() const { return version_; }

private:
    enum class Asked : uint8_t
    {
        Ring,    // start p2p voice
        Channel, // call
        Accept,  // accept invitation
        Other,   // declines: their answers don't matter
    };
    uint64_t post(Asked asked, llsd::Value body);
    void askChannel();
    void end(std::string why);
    void set(State state, double now);
    void changed() { version_++; }

    std::optional<Call> call_;
    std::deque<Invitation> invitations_;
    std::vector<Post> posts_;
    std::vector<std::pair<uint64_t, Asked>> asked_; // posts out, what for
    std::vector<Uuid> groupStarts_;
    bool waitingForStart_ = false; // a group's chat's start
    std::optional<double> goneSince_;
    std::vector<std::string> notes_;
    uint64_t nextPost_ = 1;
    uint64_t version_ = 0;
};

} // namespace viewer
