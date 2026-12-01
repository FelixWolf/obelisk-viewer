#include "TextLinks.hpp"

#include <doctest/doctest.h>

using namespace viewer;

namespace
{

const char* kBob = "a2e76fcd-9360-4f6d-a924-000000000003";

} // namespace

TEST_CASE("Text links: plain text is one span")
{
    CHECK(splitLinks("").empty());
    const auto spans = splitLinks("hello there");
    REQUIRE(spans.size() == 1);
    CHECK(spans[0].text == "hello there");
    CHECK(spans[0].link.empty());
}

TEST_CASE("Text links: web links, less what ends a sentence")
{
    const auto spans = splitLinks("see https://example.com/a_(b)?q=1. And (http://x.org/y), ok");
    REQUIRE(spans.size() == 5);
    CHECK(spans[0].text == "see ");
    CHECK(spans[1].link == "https://example.com/a_(b)?q=1");
    CHECK(spans[1].text == "https://example.com/a_(b)?q=1");
    CHECK(spans[2].text == ". And (");
    CHECK(spans[3].link == "http://x.org/y");
    CHECK(spans[4].text == "), ok");
    CHECK(plainText(spans) == "see https://example.com/a_(b)?q=1. And (http://x.org/y), ok");

    // Not in the middle of a word, and not a scheme alone.
    CHECK(splitLinks("xhttps://example.com").size() == 1);
    CHECK(splitLinks("https:// nothing").size() == 1);
    // Case doesn't matter; quotes and angle brackets end it.
    const auto quoted = splitLinks("\"HTTPS://Example.com\"<b>");
    REQUIRE(quoted.size() == 3);
    CHECK(quoted[1].link == "HTTPS://Example.com");
}

TEST_CASE("Text links: labelled links")
{
    const auto spans = splitLinks("go to [https://example.com/shop  the shop ] now");
    REQUIRE(spans.size() == 3);
    CHECK(spans[0].text == "go to ");
    CHECK(spans[1].text == "the shop");
    CHECK(spans[1].link == "https://example.com/shop");
    CHECK(spans[2].text == " now");

    // No label: the brackets stay, the link is found inside them.
    const auto bare = splitLinks("[https://example.com]");
    REQUIRE(bare.size() == 3);
    CHECK(bare[0].text == "[");
    CHECK(bare[1].link == "https://example.com");
    CHECK(bare[2].text == "]");

    // Not a link at all: text.
    CHECK(splitLinks("[not a link]").size() == 1);
    // One the viewer doesn't follow: its label, as text.
    const auto group =
        splitLinks("[secondlife:///app/group/a2e76fcd-9360-4f6d-a924-000000000003/about Join us]!");
    REQUIRE(group.size() == 1);
    CHECK(group[0].text == "Join us!");
    CHECK(group[0].link.empty());
}

TEST_CASE("Text links: places and teleports")
{
    const auto spans = splitLinks(
        "at secondlife://Ahern%20Bay/128/64/22 or secondlife:///app/teleport/Ahern/1/2/3 "
        "or https://maps.secondlife.com/secondlife/Da%20Boom/10/20/30/?title=x");
    REQUIRE(spans.size() == 6);
    CHECK(spans[1].text == "Ahern Bay (128,64,22)");
    CHECK(spans[3].text == "Teleport to Ahern (1,2,3)");
    CHECK(spans[5].text == "Da Boom (10,20,30)");

    auto a = linkAction(spans[1].link);
    REQUIRE(a);
    CHECK(a->kind == LinkAction::Kind::Teleport);
    CHECK(a->location.region == "Ahern Bay");
    CHECK(a->location.x == doctest::Approx(128.0f));
    CHECK(a->location.z == doctest::Approx(22.0f));
    a = linkAction(spans[5].link);
    REQUIRE(a);
    CHECK(a->kind == LinkAction::Kind::Teleport);
    CHECK(a->location.region == "Da Boom");
    CHECK(a->location.y == doctest::Approx(20.0f));

    a = linkAction("secondlife:///app/worldmap/Ahern");
    REQUIRE(a);
    CHECK(a->location.region == "Ahern");
    CHECK(a->location.x == doctest::Approx(128.0f));
    CHECK(linkAction("secondlife:///app/region/Ahern/5/6")->location.y == doctest::Approx(6.0f));
    // A web page on the same site is a web page.
    CHECK(linkAction("https://secondlife.com/destinations")->kind == LinkAction::Kind::Web);
}

TEST_CASE("Text links: residents show their names")
{
    const std::string about = std::string("secondlife:///app/agent/") + kBob + "/about";
    const std::string im = std::string("secondlife:///app/agent/") + kBob + "/im";
    bool pending = false;
    auto spans = splitLinks("hi " + about, {}, &pending);
    REQUIRE(spans.size() == 2);
    CHECK(spans[1].text == "Loading...");
    CHECK(pending);

    AvatarName bob{"Bobby", "bob.smith", "Bob", "Smith"};
    AgentLabels names = [&](const Uuid& who, std::string_view verb)
    { return who == *Uuid::parse(kBob) ? agentLabel(bob, verb) : std::string(); };
    spans = splitLinks("hi " + about + " [" + im + " talk to him]", names, &pending);
    REQUIRE(spans.size() == 4);
    CHECK_FALSE(pending);
    CHECK(spans[1].text == "Bobby (bob.smith)");
    CHECK(spans[3].text == "talk to him");
    CHECK(agentLabel(bob, "displayname") == "Bobby");
    CHECK(agentLabel(bob, "username") == "bob.smith");
    CHECK(agentLabel(bob, "legacyname") == "Bob Smith");

    auto a = linkAction(about);
    REQUIRE(a);
    CHECK(a->kind == LinkAction::Kind::Profile);
    CHECK(a->who == *Uuid::parse(kBob));
    a = linkAction(im);
    REQUIRE(a);
    CHECK(a->kind == LinkAction::Kind::Message);
    CHECK_FALSE(linkAction("secondlife:///app/agent/not-an-id/about"));
}

TEST_CASE("Text links: chat commands")
{
    const auto a = linkAction("secondlife:///app/chat/42/hello%20there");
    REQUIRE(a);
    CHECK(a->kind == LinkAction::Kind::Chat);
    CHECK(a->channel == 42);
    CHECK(a->text == "hello there");
    // Never on public chat or the debug channel.
    CHECK_FALSE(linkAction("secondlife:///app/chat/0/hello"));
    CHECK_FALSE(linkAction("secondlife:///app/chat/2147483647/hello"));
    CHECK_FALSE(linkAction("secondlife:///app/chat/-5/hello"));
    CHECK_FALSE(linkAction("secondlife:///app/chat/5/"));
}

TEST_CASE("Text links: what isn't followed, and <nolink>")
{
    CHECK_FALSE(linkAction("secondlife:///app/inventory/x/select"));
    CHECK_FALSE(linkAction("javascript:alert(1)"));
    CHECK_FALSE(linkAction("secondlife:///"));
    const auto spans = splitLinks("a <nolink>https://example.com</nolink> b");
    REQUIRE(spans.size() == 1);
    CHECK(spans[0].text == "a https://example.com b");
    // An unfollowed one, written as it is.
    const auto other = splitLinks("x secondlife:///app/inventory/abc/select y");
    REQUIRE(other.size() == 1);
    CHECK(other[0].text == "x secondlife:///app/inventory/abc/select y");
}
