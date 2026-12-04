#include "Search.hpp"

#include <doctest/doctest.h>

using namespace viewer;

namespace
{

const Uuid kParcelA = *Uuid::parse("aaaaaaaa-0000-0000-0000-000000000001");
const Uuid kParcelB = *Uuid::parse("aaaaaaaa-0000-0000-0000-000000000002");
const Uuid kGroup = *Uuid::parse("cccccccc-0000-0000-0000-000000000001");

} // namespace

TEST_CASE("Search: what's asked of the grid, by kind and maturity")
{
    Search s;
    CHECK_FALSE(s.find(Search::Kind::Places, " ab ", "g", 0.0)); // too short
    CHECK_FALSE(s.problem().empty());
    CHECK_FALSE(s.takeQuery());

    REQUIRE(s.find(Search::Kind::Places, "  beach  ", "gm", 0.0));
    auto q = s.takeQuery();
    REQUIRE(q);
    CHECK(q->text == "beach");
    CHECK(q->start == 0);
    CHECK((q->flags & (1u << 10)) != 0); // by traffic
    CHECK((q->flags & (1u << 24)) != 0); // general
    CHECK((q->flags & (1u << 25)) != 0); // moderate
    CHECK((q->flags & (1u << 26)) == 0); // not adult
    CHECK(s.searching());

    // Events: upcoming, any category, the text after; any text will do.
    REQUIRE(s.find(Search::Kind::Events, "", "gma", 0.0));
    q = s.takeQuery();
    REQUIRE(q);
    CHECK(q->text == "u|0|");
    CHECK((q->flags & (1u << 5)) != 0);
    CHECK((q->flags & (1u << 26)) != 0);

    REQUIRE(s.find(Search::Kind::Groups, "builders", "g", 0.0));
    q = s.takeQuery();
    REQUIRE(q);
    CHECK((q->flags & (1u << 4)) != 0);
}

TEST_CASE("Search: answers to the latest query, a page at a time")
{
    Search s;
    REQUIRE(s.find(Search::Kind::Places, "beach", "g", 0.0));
    REQUIRE(s.takeQuery());
    const Uuid query = Uuid::random();
    s.sent(query);
    // Another query's answer: not ours.
    s.places(Uuid::random(), {{kParcelA, "Elsewhere", false, 1.0f}});
    CHECK(s.results().empty());
    CHECK(s.searching());

    // A full page and one over: more to come.
    std::vector<Search::PlaceRow> rows;
    for(int i = 0; i <= Search::kPage; i++)
    {
        rows.push_back(
            {i == 0 ? kParcelA : Uuid::random(), "Beach " + std::to_string(i), i == 1, 10.0f});
    }
    s.places(query, rows);
    CHECK_FALSE(s.searching());
    CHECK(s.results().size() == static_cast<size_t>(Search::kPage));
    CHECK(s.results()[1].detail == "Traffic 10 · For sale");
    CHECK(s.hasMore());
    s.more(1.0);
    const auto next = s.takeQuery();
    REQUIRE(next);
    CHECK(next->start == Search::kPage);

    // Nothing found: said.
    REQUIRE(s.find(Search::Kind::Places, "zzzzzz", "g", 2.0));
    s.takeQuery();
    const Uuid none = Uuid::random();
    s.sent(none);
    s.places(none, {{Uuid(), "", false, 0.0f}});
    CHECK(s.results().empty());
    CHECK(s.problem().find("zzzzzz") != std::string::npos);

    // No answer at all: said once it's been quiet a while.
    REQUIRE(s.find(Search::Kind::Groups, "quiet", "g", 10.0));
    s.takeQuery();
    s.sent(Uuid::random());
    s.update(10.0 + Search::kQuietSeconds + 1.0);
    CHECK_FALSE(s.searching());
    CHECK_FALSE(s.problem().empty());
}

TEST_CASE("Search: one chosen, in full")
{
    Search s;
    REQUIRE(s.find(Search::Kind::Places, "beach", "g", 0.0));
    s.takeQuery();
    const Uuid query = Uuid::random();
    s.sent(query);
    s.places(query, {{kParcelA, "A", false, 1.0f}, {kParcelB, "B", false, 2.0f}});
    s.choose(1);
    const auto wanted = s.takeDetails();
    REQUIRE(wanted);
    CHECK(wanted->id == kParcelB);
    // Another place's details: not shown.
    s.placeInfo({kParcelA, "A", "", "Region", glm::dvec3(256100.0, 256200.0, 30.0), {}, 0, 0});
    CHECK_FALSE(s.details());
    s.placeInfo(
        {kParcelB, "B", "Sand.", "Sunny", glm::dvec3(256100.0, 256200.0, 30.0), {}, 512, 0x1});
    REQUIRE(s.details());
    CHECK(s.details()->name == "B");
    CHECK(s.details()->facts.front() == "Sunny (100, 200, 30)");
    CHECK(s.details()->facts[1] == "Moderate");
    REQUIRE(s.details()->global);
    s.back();
    CHECK_FALSE(s.chosen());

    // A group anyone may join, for a fee.
    REQUIRE(s.find(Search::Kind::Groups, "builders", "g", 0.0));
    s.takeQuery();
    const Uuid groups = Uuid::random();
    s.sent(groups);
    s.groups(groups, {{kGroup, "Builders", 40}});
    CHECK(s.results().front().detail == "40 members");
    s.choose(0);
    s.groupInfo({kGroup, "Builders", "We build.", {}, 40, 50, true});
    REQUIRE(s.details());
    CHECK(s.details()->canJoin);
    CHECK(s.details()->fee == 50);
    CHECK_FALSE(s.details()->global);
}

TEST_CASE("Search: people, by name")
{
    Search s;
    REQUIRE(s.find(Search::Kind::People, "coyote", "g", 0.0));
    const auto q = s.takeQuery();
    REQUIRE(q);
    CHECK(q->flags == 1u); // DFQ_PEOPLE alone
    const Uuid query = Uuid::random();
    s.sent(query);
    const Uuid a = Uuid::random();
    const Uuid b = Uuid::random();
    s.people(query, {{a, "coyote", "Resident", true}, {b, "Coyote", "Enthusiast", false}});
    REQUIRE(s.results().size() == 2);
    CHECK(s.results()[0].name == "coyote"); // a username alone
    CHECK(s.results()[0].detail == "Online");
    CHECK(s.results()[1].name == "Coyote Enthusiast");
    CHECK(s.ids() == std::vector<Uuid>{a, b});
}
