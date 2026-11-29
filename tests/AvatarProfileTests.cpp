#include "AvatarProfiles.hpp"

#include "viewer/llsd/Serialization.hpp"

#include <doctest/doctest.h>

#include <chrono>

using namespace viewer;
using namespace std::chrono;

namespace
{

const Uuid kAnn = *Uuid::parse("22222222-2222-2222-2222-222222222222");
const Uuid kBob = *Uuid::parse("33333333-3333-3333-3333-333333333333");
const Uuid kPicture = *Uuid::parse("44444444-4444-4444-4444-444444444444");
const Uuid kGroup = *Uuid::parse("55555555-5555-5555-5555-555555555555");

class FakeHttp final : public net::HttpClient
{
public:
    struct Sent
    {
        net::HttpRequest request;
        net::HttpCallback callback;
    };
    net::HttpRequestId send(net::HttpRequest request, net::HttpCallback callback) override
    {
        sent.push_back({std::move(request), std::move(callback)});
        return sent.size();
    }
    bool cancel(net::HttpRequestId) override { return false; }

    void answer(size_t i, std::string_view body, int status = 200)
    {
        net::HttpResponse response;
        response.requestId = i + 1;
        response.status = status;
        response.body.assign(body.begin(), body.end());
        sent[i].callback(std::move(response));
    }
    std::vector<Sent> sent;
};

llsd::Value reply(const Uuid& id)
{
    llsd::Value r;
    r["id"] = id;
    r["sl_image_id"] = kPicture;
    r["sl_about_text"] = "Hello\nthere";
    r["fl_about_text"] = "First life";
    r["partner_id"] = kBob;
    r["member_since"] = llsd::Date(sys_days(2010y / March / 14));
    r["charter_member"] = 0;
    r["customer_type"] = "Lifetime";
    r["transacted"] = true;
    llsd::Value group;
    group["id"] = kGroup;
    group["name"] = "Builders";
    r["groups"].append(group);
    llsd::Value pick;
    pick["id"] = kGroup;
    pick["name"] = "My shop";
    r["picks"].append(pick);
    return r;
}

} // namespace

TEST_CASE("Avatar profiles: the AgentProfile capability's reply")
{
    const auto p = parseAvatarProfile(reply(kAnn), kAnn);
    REQUIRE(p);
    CHECK(p->image == kPicture);
    CHECK(p->about == "Hello\nthere");
    CHECK(p->firstLifeAbout == "First life");
    CHECK(p->partner == kBob);
    REQUIRE(p->bornOn);
    CHECK(*p->bornOn == sys_days(2010y / March / 14));
    REQUIRE(p->groups.size() == 1);
    CHECK(p->groups[0].name == "Builders");
    REQUIRE(p->picks.size() == 1);
    CHECK(p->picks[0].name == "My shop");
    CHECK(accountType(*p) == "Resident");
    CHECK(paymentInfo(*p) == "Payment info used");
    CHECK(profileBadge(*p) == "Lifetime");

    // Another's reply, or none, isn't one.
    CHECK_FALSE(parseAvatarProfile(reply(kBob), kAnn));
    CHECK_FALSE(parseAvatarProfile(llsd::Value(), kAnn));
}

TEST_CASE("Avatar profiles: accounts and badges")
{
    AvatarProfile p;
    p.captionIndex = 3;
    CHECK(accountType(p) == "Linden Lab Employee");
    CHECK(paymentInfo(p).empty());
    CHECK(profileBadge(p) == "Linden");
    p.captionIndex = 9; // clamped
    CHECK(accountType(p) == "Linden Lab Employee");
    p = {};
    p.caption = "El Jefe!";
    CHECK(accountType(p) == "El Jefe!");
    CHECK(paymentInfo(p).empty());
    p = {};
    CHECK(paymentInfo(p) == "No payment info on file");
    p.identified = true;
    CHECK(paymentInfo(p) == "Payment info on file");
    p.bornOn = sys_days(2003y / June / 1);
    CHECK(profileBadge(p) == "Beta");
    p.bornOn = sys_days(2003y / June / 23);
    CHECK(profileBadge(p).empty());
}

TEST_CASE("Avatar profiles: ages and birthdays as the official viewer words them")
{
    const sys_days born = 2010y / March / 14;
    CHECK(profileAge(born, born) == "Joined today");
    CHECK(profileAge(born, sys_days(2010y / March / 15)) == "1 day");
    CHECK(profileAge(born, sys_days(2010y / March / 28)) == "2 weeks");
    CHECK(profileAge(born, sys_days(2010y / April / 13)) == "4 weeks");
    CHECK(profileAge(born, sys_days(2010y / April / 14)) == "1 month");
    CHECK(profileAge(born, sys_days(2011y / March / 14)) == "1 year");
    CHECK(profileAge(born, sys_days(2022y / June / 20)) == "12 years 3 months");
    CHECK(profileAge(born, sys_days(2022y / March / 13)) == "11 years 11 months");
    CHECK(profileBirthday(born, true) == "March 14, 2010");
    CHECK(profileBirthday(born, false) == "March 14");
}

TEST_CASE("Avatar profiles: asked for once a capability's known, kept, asked again")
{
    FakeHttp http;
    AvatarProfiles profiles(http);
    profiles.request(kAnn);
    REQUIRE(profiles.find(kAnn));
    CHECK(profiles.find(kAnn)->state == AvatarProfiles::State::Loading);
    profiles.update(""); // logging in: not yet
    CHECK(http.sent.empty());
    profiles.update("https://sim/cap/AgentProfile");
    REQUIRE(http.sent.size() == 1);
    CHECK(http.sent[0].request.url == "https://sim/cap/AgentProfile/" + kAnn.toString());

    http.answer(0, llsd::toXml(reply(kAnn)));
    profiles.update("https://sim/cap/AgentProfile");
    const AvatarProfiles::Entry* e = profiles.find(kAnn);
    REQUIRE(e);
    CHECK(e->state == AvatarProfiles::State::Ready);
    CHECK(e->profile.image == kPicture);

    // Here already: not asked again, unless it's wanted afresh; a failure
    // then keeps what was had.
    profiles.request(kAnn);
    profiles.update("https://sim/cap/AgentProfile");
    CHECK(http.sent.size() == 1);
    profiles.request(kAnn, true);
    profiles.update("https://sim/cap/AgentProfile");
    REQUIRE(http.sent.size() == 2);
    http.answer(1, "", 500);
    profiles.update("https://sim/cap/AgentProfile");
    CHECK(profiles.find(kAnn)->state == AvatarProfiles::State::Ready);
    CHECK(profiles.find(kAnn)->profile.image == kPicture);

    // Someone never had: failed (asked again when wanted).
    profiles.request(kBob);
    profiles.update("https://sim/cap/AgentProfile");
    http.answer(2, "", 404);
    profiles.update("https://sim/cap/AgentProfile");
    CHECK(profiles.find(kBob)->state == AvatarProfiles::State::Failed);
    profiles.request(kBob);
    CHECK(profiles.find(kBob)->state == AvatarProfiles::State::Loading);

    profiles.clear();
    CHECK_FALSE(profiles.find(kAnn));
}

TEST_CASE("Avatar profiles: picks' details asked for once a profile comes")
{
    FakeHttp http;
    AvatarProfiles profiles(http);
    profiles.request(kAnn);
    profiles.update("https://sim/cap/AgentProfile");
    CHECK(profiles.takePickRequests().empty());
    http.answer(0, llsd::toXml(reply(kAnn)));
    profiles.update("https://sim/cap/AgentProfile");
    const auto asked = profiles.takePickRequests();
    REQUIRE(asked.size() == 1);
    CHECK(asked[0].creator == kAnn);
    CHECK(asked[0].pick == kGroup);
    CHECK(profiles.takePickRequests().empty()); // once

    CHECK_FALSE(profiles.pick(kGroup));
    const uint64_t before = profiles.version();
    profiles.pickInfo({kGroup, kAnn, "My shop", "Come by", kPicture, "Shop parcel", "Ahern",
                       glm::dvec3(256000.0 + 128.4, 256000.0 + 64.0, 22.0)});
    CHECK(profiles.version() != before);
    const PickInfo* info = profiles.pick(kGroup);
    REQUIRE(info);
    CHECK(pickLocation(*info) == "Shop parcel, Ahern (128, 64, 22)");

    PickInfo bare;
    CHECK(pickLocation(bare).empty());
    bare.simName = "Ahern";
    CHECK(pickLocation(bare) == "Ahern");
}
