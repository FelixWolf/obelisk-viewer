#include "viewer/net/Osc.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <string>
#include <thread>

using namespace viewer::net;

namespace
{

std::vector<uint8_t> fromHex(std::string_view hex)
{
    std::vector<uint8_t> out;
    for(size_t i = 0; i + 1 < hex.size(); i += 2)
    {
        out.push_back(static_cast<uint8_t>(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16)));
    }
    return out;
}

} // namespace

TEST_CASE("OSC messages encode as resources/osc.py does")
{
    // osc.py: encode("/avatar/parameters/OGB/Pen/TouchSelfClose", True)
    CHECK(osc::encode({"/avatar/parameters/OGB/Pen/TouchSelfClose", {true}}) ==
          fromHex("2f6176617461722f706172616d65746572732f4f47422f50656e2f546f75636853656c66436c"
                  "6f73650000002c540000"));
    // osc.py: encode("/a", 1, 0.5, "abcd", b"\x01\x02\x03", False, None)
    CHECK(osc::encode({"/a",
                       {int32_t{1}, 0.5f, std::string("abcd"), osc::Blob{1, 2, 3}, false,
                        osc::Nil{}}}) ==
          fromHex("2f6100002c69667362464e00000000013f00000061626364000000000000000301020300"));
}

TEST_CASE("OSC messages round trip")
{
    const osc::Message message{"/avatar/parameters/Thing",
                               {int32_t{-7}, 1.25f, std::string("hi"), std::string(""),
                                osc::Blob{}, osc::Blob{9, 8, 7, 6, 5}, true, false, osc::Nil{}}};
    const std::vector<uint8_t> bytes = osc::encode(message);
    CHECK(bytes.size() % 4 == 0);
    const auto decoded = osc::decode(bytes);
    REQUIRE(decoded);
    CHECK_FALSE(decoded->bundle);
    REQUIRE(decoded->messages.size() == 1);
    CHECK(decoded->messages[0] == message);

    // No arguments, and (OSC 1.0's oldest senders) no type tags at all.
    CHECK(osc::decodeMessage(osc::encode({"/ping"}))->arguments.empty());
    CHECK(osc::decodeMessage(fromHex("2f70696e67000000"))->address == "/ping");
}

TEST_CASE("OSC arrays keep their brackets")
{
    const osc::Message message{
        "/v", {int32_t{2}, osc::ArrayBegin{}, 1.0f, 2.0f, osc::ArrayEnd{}, std::string("x")}};
    const std::vector<uint8_t> bytes = osc::encode(message);
    // ",i[ff]s": the brackets are tags, without data.
    CHECK(std::string(bytes.begin() + 4, bytes.begin() + 11) == ",i[ff]s");
    const auto decoded = osc::decodeMessage(bytes);
    REQUIRE(decoded);
    CHECK(*decoded == message);
    CHECK(osc::flattened(decoded->arguments) ==
          std::vector<osc::Argument>{int32_t{2}, 1.0f, 2.0f, std::string("x")});
    CHECK(osc::describe(message) == "/v 2, [1, 2], \"x\"");
}

TEST_CASE("OSC bundles carry their messages, nested ones too")
{
    const std::vector<osc::Message> messages{{"/a", {int32_t{1}}}, {"/b", {true}}};
    const std::vector<uint8_t> bundle = osc::encodeBundle(messages, 0x0123456789ABCDEFull);
    const auto decoded = osc::decode(bundle);
    REQUIRE(decoded);
    CHECK(decoded->bundle);
    CHECK(decoded->timeTag == 0x0123456789ABCDEFull);
    CHECK(decoded->messages == messages);

    // A bundle inside one: its messages follow the outer's.
    std::vector<uint8_t> outer = osc::encodeBundle(std::vector<osc::Message>{{"/c"}, {"/d"}});
    outer.insert(outer.end(), {0, 0, 0, static_cast<uint8_t>(bundle.size())});
    outer.insert(outer.end(), bundle.begin(), bundle.end());
    const auto nested = osc::decode(outer);
    REQUIRE(nested);
    REQUIRE(nested->messages.size() == 4);
    CHECK(nested->messages[0].address == "/c");
    CHECK(nested->messages[3].address == "/b");
    CHECK(nested->timeTag == osc::kImmediately);

    // One message isn't wrapped.
    CHECK(osc::encodeBundle(std::span(messages).first(1)) == osc::encode(messages[0]));
}

TEST_CASE("OSC refuses what's malformed")
{
    const std::vector<uint8_t> good = osc::encode({"/a", {int32_t{1}, std::string("text")}});
    CHECK_FALSE(osc::decode({}));
    // Cut short anywhere (but right after the address: a message with no
    // type tags, which OSC 1.0 allows).
    for(size_t size = 1; size < good.size(); size++)
    {
        if(size == 4)
        {
            continue;
        }
        CHECK_FALSE(osc::decode(std::span(good).first(size)));
    }
    CHECK_FALSE(osc::decode(fromHex("612f0000")));                 // no leading /
    CHECK_FALSE(osc::decode(fromHex("2f6100002c7a0000")));         // unknown tag 'z'
    CHECK_FALSE(osc::decode(fromHex("2f61000078000000")));         // no ','
    CHECK_FALSE(osc::decode(fromHex("2f6100002c6200000000ffff"))); // blob past the end
    // A bundle element that runs past the end.
    std::vector<uint8_t> bundle = osc::encodeBundle(std::vector<osc::Message>{{"/a"}, {"/b"}});
    bundle[19] = 200;
    CHECK_FALSE(osc::decode(bundle));
}

TEST_CASE("OSC sockets talk over 127.0.0.1")
{
    // Two sockets, each sending to the other's port. Port 0 asks for one
    // free; their real ports aren't known until bound, so a fixed pair is
    // tried until one is free.
    std::optional<osc::Socket> a;
    std::optional<osc::Socket> b;
    for(uint16_t port = 39200; port < 39300 && !b; port += 2)
    {
        auto first = osc::Socket::open(port, static_cast<uint16_t>(port + 1));
        auto second = osc::Socket::open(static_cast<uint16_t>(port + 1), port);
        if(first && second)
        {
            a = std::move(*first);
            b = std::move(*second);
        }
    }
    REQUIRE(b);

    // A port that's taken can't be listened on.
    CHECK_FALSE(osc::Socket::open(a->listenPort(), 1));

    REQUIRE(a->send({"/hello", {int32_t{42}}}));
    REQUIRE(a->send(std::vector<osc::Message>{{"/x", {1.0f}}, {"/y", {false}}}));

    std::vector<osc::Packet> packets;
    for(int tries = 0; tries < 100 && packets.size() < 2; tries++)
    {
        auto received = b->receive();
        CHECK(received.refused == 0);
        for(osc::Packet& packet : received.packets)
        {
            packets.push_back(std::move(packet));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(packets.size() == 2);
    CHECK(packets[0].messages == std::vector<osc::Message>{{"/hello", {int32_t{42}}}});
    CHECK(packets[1].bundle);
    CHECK(packets[1].messages.size() == 2);
    CHECK(osc::describe(packets[1].messages[0]) == "/x 1");
}
