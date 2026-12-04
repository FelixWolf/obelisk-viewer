#include "VoiceCalls.hpp"

#include <doctest/doctest.h>

using namespace viewer;

namespace
{

const Uuid kSession = *Uuid::parse("11111111-0000-0000-0000-000000000001");
const Uuid kOther = *Uuid::parse("22222222-0000-0000-0000-000000000002");
const Uuid kGroup = *Uuid::parse("33333333-0000-0000-0000-000000000003");

llsd::Value credentials(const char* channel)
{
    llsd::Value body;
    body["voice_credentials"]["channel_uri"] = channel;
    body["voice_credentials"]["channel_credentials"] = "secret";
    return body;
}

} // namespace

TEST_CASE("Voice calls: ours to someone rings, connects, ends when they leave")
{
    using State = VoiceCalls::State;
    VoiceCalls c;
    c.call(VoiceCalls::Kind::Direct, kSession, kOther, "Ann", 0.0);
    REQUIRE(c.current());
    CHECK(c.current()->state == State::Starting);
    CHECK_FALSE(c.channel());
    // Ring them first.
    auto posts = c.takePosts();
    REQUIRE(posts.size() == 1);
    CHECK(posts[0].body["method"].asString() == "start p2p voice");
    CHECK(posts[0].body["session-id"].asUuid() == kSession);
    CHECK(posts[0].body["params"].asUuid() == kOther);
    c.answered(posts[0].id, 200, {}, 0.5);
    // Then the channel.
    posts = c.takePosts();
    REQUIRE(posts.size() == 1);
    CHECK(posts[0].body["method"].asString() == "call");
    c.answered(posts[0].id, 200, credentials("chan"), 1.0);
    CHECK(c.current()->state == State::Ringing);
    REQUIRE(c.channel());
    CHECK(c.channel()->channel == "chan");
    CHECK(c.channel()->credentials == "secret");

    // Up, but alone: still ringing. They join: connected.
    c.update({true, false, {}}, 5.0);
    CHECK(c.current()->state == State::Ringing);
    c.update({true, false, {kOther}}, 6.0);
    CHECK(c.current()->state == State::Connected);
    CHECK(c.takeNotes().size() == 1);
    // They leave: over, a moment later.
    c.update({true, false, {}}, 10.0);
    CHECK(c.current());
    c.update({true, false, {}}, 10.0 + VoiceCalls::kGoneSeconds + 0.5);
    CHECK_FALSE(c.current());
    const auto notes = c.takeNotes();
    REQUIRE(notes.size() == 1);
    CHECK(notes[0] == "Ann hung up.");
}

TEST_CASE("Voice calls: no answer, refused, and answers from an old call")
{
    VoiceCalls c;
    c.call(VoiceCalls::Kind::Direct, kSession, kOther, "Ann", 0.0);
    auto ring = c.takePosts();
    c.answered(ring[0].id, 200, {}, 0.0);
    auto channel = c.takePosts();
    c.answered(channel[0].id, 200, credentials("chan"), 0.0);
    c.update({true, false, {}}, VoiceCalls::kRingSeconds + 1.0);
    CHECK_FALSE(c.current());
    CHECK(c.takeNotes().front() == "No answer from Ann.");

    // A channel the grid won't give.
    c.call(VoiceCalls::Kind::AdHoc, kSession, {}, "Chat", 100.0);
    auto posts = c.takePosts();
    REQUIRE(posts.size() == 1);
    CHECK(posts[0].body["method"].asString() == "call");
    c.answered(posts[0].id, 403, {}, 100.5);
    CHECK_FALSE(c.current());
    CHECK_FALSE(c.takeNotes().empty());

    // Hung up before the answer: the answer's not the next call's.
    c.call(VoiceCalls::Kind::AdHoc, kSession, {}, "Chat", 200.0);
    posts = c.takePosts();
    c.hangUp();
    c.call(VoiceCalls::Kind::AdHoc, kSession, {}, "Chat", 201.0);
    const auto again = c.takePosts();
    c.answered(posts[0].id, 200, credentials("old"), 201.5);
    CHECK_FALSE(c.channel());
    c.answered(again[0].id, 200, credentials("new"), 202.0);
    REQUIRE(c.channel());
    CHECK(c.channel()->channel == "new");
    // Not let in, again and again: over.
    c.update({false, true, {}}, 203.0);
    CHECK_FALSE(c.current());
}

TEST_CASE("Voice calls: a group's starts its chat first")
{
    VoiceCalls c;
    c.call(VoiceCalls::Kind::Group, kGroup, {}, "Builders", 0.0);
    CHECK(c.takePosts().empty());
    const auto starts = c.takeGroupStarts();
    REQUIRE(starts.size() == 1);
    CHECK(starts[0] == kGroup);
    c.sessionStarted(kGroup, 1.0);
    auto posts = c.takePosts();
    REQUIRE(posts.size() == 1);
    CHECK(posts[0].body["method"].asString() == "call");
    c.answered(posts[0].id, 200, credentials("g"), 1.5);
    CHECK(c.current()->state == VoiceCalls::State::Connecting);
    c.update({true, false, {}}, 2.0);
    CHECK(c.current()->state == VoiceCalls::State::Connected);
    // A group's call doesn't end with nobody else in it.
    c.update({true, false, {}}, 30.0);
    CHECK(c.current());

    // The chat's start not answered: the channel's asked anyway.
    VoiceCalls d;
    d.call(VoiceCalls::Kind::Group, kGroup, {}, "Builders", 0.0);
    d.takeGroupStarts();
    d.update({}, VoiceCalls::kGroupStartSeconds + 0.5);
    CHECK(d.takePosts().size() == 1);
}

TEST_CASE("Voice calls: theirs, answered or declined")
{
    VoiceCalls c;
    llsd::Value body;
    body["session_id"] = kSession;
    body["from_id"] = kOther;
    body["from_name"] = "Ann";
    body["session_name"] = "Ann";
    body["voice"]["invitation_type"] = 2;
    body["voice"]["channel_uri"] = "chan";
    body["voice"]["channel_credentials"] = "secret";
    CHECK(c.invited(body, 0.0));
    REQUIRE(c.invitations().size() == 1);
    CHECK(c.invitations().front().kind == VoiceCalls::Kind::Direct);
    // Not a call's: not ours to take.
    llsd::Value text;
    text["instantmessage"]["message_params"]["message"] = "hi";
    CHECK_FALSE(c.invited(text, 0.0));

    c.answer(kSession, 1.0);
    CHECK(c.invitations().empty());
    REQUIRE(c.current());
    CHECK_FALSE(c.current()->outgoing);
    CHECK(c.current()->other == kOther);
    CHECK_FALSE(c.channel()); // accepted first
    auto posts = c.takePosts();
    REQUIRE(posts.size() == 1);
    CHECK(posts[0].body["method"].asString() == "accept invitation");
    c.answered(posts[0].id, 200, {}, 1.5);
    REQUIRE(c.channel()); // the invitation's own
    CHECK(c.channel()->channel == "chan");
    c.update({true, false, {kOther}}, 2.0);
    CHECK(c.current()->state == VoiceCalls::State::Connected);

    // Declined: one to one, as a p2p call's; a group's, as an invitation.
    VoiceCalls d;
    d.invited(body, 0.0);
    d.decline(kSession);
    posts = d.takePosts();
    REQUIRE(posts.size() == 1);
    CHECK(posts[0].body["method"].asString() == "decline p2p voice");
    body["voice"]["invitation_type"] = 0;
    d.invited(body, 0.0);
    d.decline(kSession);
    CHECK(d.takePosts()[0].body["method"].asString() == "decline invitation");
    // Not answered in time: missed.
    d.invited(body, 10.0);
    d.update({}, 10.0 + VoiceCalls::kRingSeconds + 1.0);
    CHECK(d.invitations().empty());
}
