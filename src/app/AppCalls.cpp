// Voice calls in the app: the grid asked (ChatSessionRequest, a group's
// chat started), the voice client kept in the call's channel, what
// happened told in local chat (VoiceCalls has the calls themselves).

#include "App.hpp"

#include "viewer/core/Log.hpp"
#include "viewer/llsd/Serialization.hpp"

namespace viewer
{

void App::callPerson(const Uuid& who, const std::string& name)
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(!login || who.isNull() || who == login->agentId)
    {
        return;
    }
    // The conversation it's in, shown too.
    const Uuid session = ims_->start(login->agentId, who, name, std::chrono::system_clock::now());
    calls_.call(VoiceCalls::Kind::Direct, session, who, name, callNow());
    setMicrophone(true); // as the official viewer: a call starts listening to us
}

void App::callSession(const Uuid& session)
{
    const ImConversation* c = ims_ ? ims_->find(session) : nullptr;
    if(!c)
    {
        return;
    }
    if(c->kind == ImConversation::Kind::Direct)
    {
        callPerson(c->other, c->name);
        return;
    }
    // A group's session is its id; an ad-hoc chat's isn't anyone's.
    const bool group =
        std::ranges::any_of(groups_, [&](const auto& g) { return g.first == session; });
    calls_.call(group ? VoiceCalls::Kind::Group : VoiceCalls::Kind::AdHoc, session, {}, c->name,
                callNow());
}

void App::endCalls()
{
    calls_ = VoiceCalls{};
    callRequests_.reset();
    std::vector<CallAnswer> stale;
    callAnswers_->drain(stale);
    if(voice_)
    {
        voice_->leaveCall();
    }
}

void App::updateCalls()
{
    const double now = callNow();
    if(!voice_->enabled() && calls_.current())
    {
        calls_.hangUp("The call ended: voice is turned off.");
    }
    if(!callRequests_)
    {
        callRequests_ = std::make_unique<net::HttpRequestGroup>(*http_);
    }
    // What to ask the grid.
    const auto url = session_->capability("ChatSessionRequest");
    for(VoiceCalls::Post& post : calls_.takePosts())
    {
        if(!url)
        {
            calls_.answered(post.id, 0, {}, now); // can't be asked
            continue;
        }
        log::info("voice call: {}", post.body["method"].asString());
        net::HttpRequest request{.method = net::HttpMethod::Post, .url = std::string(*url)};
        request.headers.add("Content-Type", std::string(llsd::kXmlContentType));
        request.headers.add("Accept", std::string(llsd::kXmlContentType));
        const std::string xml = llsd::toXml(post.body);
        request.body.assign(xml.begin(), xml.end());
        callRequests_->send(std::move(request),
                            [answers = callAnswers_, id = post.id](net::HttpResponse&& r)
                            {
                                answers->push({id, r.error == net::HttpError::None ? r.status : 0,
                                               std::string(r.bodyText())});
                            });
    }
    // A group's chat started, for its call (IM_SESSION_GROUP_START).
    constexpr uint8_t kSessionGroupStart = 15;
    for(const Uuid& group : calls_.takeGroupStarts())
    {
        session_->sendInstantMessage(group, group, kSessionGroupStart, "");
    }
    std::vector<CallAnswer> answers;
    callAnswers_->drain(answers);
    for(const CallAnswer& a : answers)
    {
        const auto body = llsd::parse(a.body);
        if(a.status < 200 || a.status >= 300)
        {
            log::warn("voice call: the grid said HTTP {}", a.status);
        }
        calls_.answered(a.id, a.status, body ? *body : llsd::Value(), now);
    }
    // The voice client in the call's channel (or out of any).
    if(const auto channel = calls_.channel())
    {
        voice_->joinCall(*channel, calls_.current()->name);
    }
    else if(voice_->inCall())
    {
        voice_->leaveCall();
    }
    calls_.update({voice_->callUp(), voice_->callRefused(), voice_->callParticipants()}, now);
    // What happened, in local chat.
    for(std::string& note : calls_.takeNotes())
    {
        localChat_.handle(ChatSource::System, ChatType::Normal, 1, Uuid(), Uuid(), "Voice",
                          std::move(note), nullptr, LocalChat::Clock::now());
    }
}

} // namespace viewer
