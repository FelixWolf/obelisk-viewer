#include "VoiceCalls.hpp"

#include <algorithm>
#include <format>

namespace viewer
{

namespace
{

constexpr const char* kServerType = "webrtc";
// ChatterBoxInvitation's voice invitation_type (the simulator's
// EMultiAgentChatSessionType).
constexpr int kGroupSession = 0;
constexpr int kP2pSession = 2;

} // namespace

uint64_t VoiceCalls::post(Asked asked, llsd::Value body)
{
    const uint64_t id = nextPost_++;
    posts_.push_back({id, std::move(body)});
    asked_.emplace_back(id, asked);
    return id;
}

void VoiceCalls::set(State state, double now)
{
    call_->state = state;
    call_->since = now;
    changed();
}

void VoiceCalls::call(Kind kind, const Uuid& session, const Uuid& other, std::string name,
                      double now)
{
    if(session.isNull())
    {
        return;
    }
    if(call_)
    {
        hangUp({});
    }
    Call c;
    c.session = session;
    c.kind = kind;
    c.other = other;
    c.name = std::move(name);
    c.outgoing = true;
    c.since = now;
    call_ = std::move(c);
    // An invitation to this one's answered by calling.
    std::erase_if(invitations_, [&](const Invitation& i) { return i.session == session; });
    switch(kind)
    {
    case Kind::Direct:
    {
        // Ring them, then (once that's done) the channel.
        llsd::Value body;
        body["method"] = "start p2p voice";
        body["session-id"] = session;
        body["params"] = other;
        body["alt_params"]["voice_server_type"] = kServerType;
        post(Asked::Ring, std::move(body));
        break;
    }
    case Kind::Group:
        // Its chat started first (the channel's the session's).
        groupStarts_.push_back(session);
        waitingForStart_ = true;
        break;
    case Kind::AdHoc:
        askChannel();
        break;
    }
    changed();
}

void VoiceCalls::askChannel()
{
    llsd::Value body;
    body["method"] = "call";
    body["session-id"] = call_->session;
    body["alt_params"]["preferred_voice_server_type"] = kServerType;
    post(Asked::Channel, std::move(body));
}

bool VoiceCalls::invited(const llsd::Value& body, double now)
{
    if(!body.isMap() || body["voice"].isUndefined())
    {
        return false;
    }
    const llsd::Value& voice = body["voice"];
    Invitation i;
    i.session = body["session_id"].asUuid();
    i.from = body["from_id"].asUuid();
    i.fromName = body["from_name"].asString();
    i.sessionName = body["session_name"].asString();
    const int type = voice["invitation_type"].asInteger();
    i.kind = type == kP2pSession ? Kind::Direct : type == kGroupSession ? Kind::Group : Kind::AdHoc;
    const std::string channel = voice["channel_uri"].asString();
    const std::string credentials = voice["channel_credentials"].asString();
    if(!channel.empty())
    {
        i.channel = voice::CallChannel{channel, credentials};
    }
    i.at = now;
    if(i.session.isNull() || (call_ && call_->session == i.session))
    {
        return true; // (ours, or the one we're in: nothing to answer)
    }
    std::erase_if(invitations_, [&](const Invitation& o) { return o.session == i.session; });
    invitations_.push_back(std::move(i));
    changed();
    return true;
}

void VoiceCalls::answer(const Uuid& session, double now)
{
    const auto it = std::ranges::find(invitations_, session, &Invitation::session);
    if(it == invitations_.end())
    {
        return;
    }
    const Invitation i = *it;
    invitations_.erase(it);
    if(call_)
    {
        hangUp({});
    }
    Call c;
    c.session = i.session;
    c.kind = i.kind;
    c.other = i.kind == Kind::Direct ? i.from : Uuid();
    c.name = i.kind == Kind::Direct || i.sessionName.empty() ? i.fromName : i.sessionName;
    c.outgoing = false;
    c.channel = i.channel;
    c.since = now;
    call_ = std::move(c);
    llsd::Value body;
    body["method"] = "accept invitation";
    body["session-id"] = i.session;
    post(Asked::Accept, std::move(body));
    changed();
}

void VoiceCalls::decline(const Uuid& session)
{
    const auto it = std::ranges::find(invitations_, session, &Invitation::session);
    if(it == invitations_.end())
    {
        return;
    }
    llsd::Value body;
    body["method"] = it->kind == Kind::Direct ? "decline p2p voice" : "decline invitation";
    body["session-id"] = session;
    post(Asked::Other, std::move(body));
    invitations_.erase(it);
    changed();
}

void VoiceCalls::hangUp(std::string why)
{
    if(!call_)
    {
        return;
    }
    end(std::move(why));
}

void VoiceCalls::end(std::string why)
{
    if(!why.empty())
    {
        notes_.push_back(std::move(why));
    }
    call_.reset();
    waitingForStart_ = false;
    goneSince_.reset();
    // Answers still to come are no longer this call's.
    std::erase_if(asked_, [](const auto& a) { return a.second != Asked::Other; });
    changed();
}

void VoiceCalls::sessionStarted(const Uuid& session, double now)
{
    (void)now;
    if(call_ && waitingForStart_ && call_->session == session)
    {
        waitingForStart_ = false;
        askChannel();
    }
}

void VoiceCalls::answered(uint64_t id, int status, const llsd::Value& body, double now)
{
    const auto it = std::ranges::find(asked_, id, &std::pair<uint64_t, Asked>::first);
    if(it == asked_.end())
    {
        return;
    }
    const Asked asked = it->second;
    asked_.erase(it);
    if(!call_ || asked == Asked::Other)
    {
        return;
    }
    const bool ok = status >= 200 && status < 300;
    switch(asked)
    {
    case Asked::Ring:
        if(!ok)
        {
            end(std::format("{} couldn't be called.", call_->name));
            return;
        }
        askChannel();
        return;
    case Asked::Accept:
        if(!ok)
        {
            end(std::format("The call from {} has ended.", call_->name));
            return;
        }
        if(call_->channel)
        {
            set(State::Connecting, now);
        }
        else
        {
            askChannel();
        }
        return;
    case Asked::Channel:
    {
        const llsd::Value& credentials = body["voice_credentials"];
        const std::string channel = credentials["channel_uri"].asString();
        if(!ok || channel.empty())
        {
            end(status == 403 ? std::string("Voice isn't allowed in that chat.")
                              : std::format("The call with {} couldn't be started.", call_->name));
            return;
        }
        call_->channel = voice::CallChannel{channel, credentials["channel_credentials"].asString()};
        // Ours, one to one: it rings until they're in it.
        set(call_->kind == Kind::Direct && call_->outgoing ? State::Ringing : State::Connecting,
            now);
        return;
    }
    case Asked::Other:
        return;
    }
}

std::optional<voice::CallChannel> VoiceCalls::channel() const
{
    if(!call_ || !call_->channel || call_->state == State::Starting)
    {
        return std::nullopt;
    }
    return call_->channel;
}

void VoiceCalls::update(const Heard& heard, double now)
{
    // Invitations not answered in time: missed.
    const size_t before = invitations_.size();
    std::erase_if(invitations_, [&](const Invitation& i) { return now - i.at > kRingSeconds; });
    if(invitations_.size() != before)
    {
        changed();
    }
    if(!call_)
    {
        return;
    }
    if(call_->participants != heard.participants)
    {
        call_->participants = heard.participants;
        changed();
    }
    // A group's chat's start not answered: the channel's asked anyway.
    if(waitingForStart_ && now - call_->since > kGroupStartSeconds)
    {
        waitingForStart_ = false;
        askChannel();
    }
    if(heard.refused && call_->state != State::Starting)
    {
        end("You weren't let into the call.");
        return;
    }
    switch(call_->state)
    {
    case State::Starting:
        // (the grid's answers move it on)
        if(now - call_->since > kConnectSeconds)
        {
            end(std::format("The call with {} couldn't be started.", call_->name));
        }
        break;
    case State::Ringing:
        if(heard.up && !heard.participants.empty())
        {
            set(State::Connected, now);
            notes_.push_back(std::format("In a call with {}.", call_->name));
        }
        else if(now - call_->since > kRingSeconds)
        {
            end(std::format("No answer from {}.", call_->name));
        }
        break;
    case State::Connecting:
        if(heard.up)
        {
            set(State::Connected, now);
            notes_.push_back(std::format("In a call with {}.", call_->name));
        }
        else if(now - call_->since > kConnectSeconds)
        {
            end(std::format("The call with {} couldn't connect.", call_->name));
        }
        break;
    case State::Connected:
        // One to one: over once they've gone.
        if(call_->kind == Kind::Direct && heard.participants.empty())
        {
            if(!goneSince_)
            {
                goneSince_ = now;
            }
            else if(now - *goneSince_ > kGoneSeconds)
            {
                end(std::format("{} hung up.", call_->name));
            }
        }
        else
        {
            goneSince_.reset();
        }
        break;
    }
}

} // namespace viewer
