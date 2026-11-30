#pragma once

// Open Sound Control (OSC 1.0) over UDP: messages (an address like
// "/avatar/parameters/Foo" and typed arguments), bundles of them, and a
// socket that listens on one port of 127.0.0.1 and sends to another.
//
// Arguments are 32-bit integers (i), 32-bit floats (f), strings (s), blobs
// (b), true and false (T, F), nil (N) and arrays ([ and ], OSC 1.1: kept
// as markers among the arguments, as they are among the type tags); a
// packet with any other type is refused whole. Numbers are big-endian, and
// every part is padded to a multiple of 4 bytes. A bundle's time tag is
// NTP's (seconds since 1900 in
// the upper 32 bits, the fraction in the lower; 1: at once).

#include "viewer/net/UdpSocket.hpp"

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace viewer::net::osc
{

struct Nil
{
    bool operator==(const Nil&) const = default;
};
// An array's start ([) and end (]).
struct ArrayBegin
{
    bool operator==(const ArrayBegin&) const = default;
};
struct ArrayEnd
{
    bool operator==(const ArrayEnd&) const = default;
};

using Blob = std::vector<uint8_t>;
using Argument = std::variant<int32_t, float, std::string, Blob, bool, Nil, ArrayBegin, ArrayEnd>;

// Arguments without array markers: [1, [2, 3]] as 1, 2, 3.
std::vector<Argument> flattened(std::span<const Argument> arguments);

struct Message
{
    std::string address;
    std::vector<Argument> arguments{};
    bool operator==(const Message&) const = default;
};

inline constexpr uint64_t kImmediately = 1;

// What a datagram held: one message (timeTag kImmediately), or a bundle's
// messages, those of bundles inside it included, in order (timeTag the
// outer bundle's).
struct Packet
{
    uint64_t timeTag = kImmediately;
    bool bundle = false;
    std::vector<Message> messages{};
};

std::vector<uint8_t> encode(const Message& message);
// One message is sent as is; more as a bundle.
std::vector<uint8_t> encodeBundle(std::span<const Message> messages,
                                  uint64_t timeTag = kImmediately);

std::expected<Message, std::string> decodeMessage(std::span<const uint8_t> data);
// A message or a bundle.
std::expected<Packet, std::string> decode(std::span<const uint8_t> data);

// A message's arguments as "1, 0.5, "text", true", for logs.
std::string describe(const Message& message);

// Listens on 127.0.0.1:listenPort and sends to 127.0.0.1:sendPort. Not
// thread safe: one thread polls and sends.
class Socket
{
public:
    static std::expected<Socket, std::string> open(uint16_t listenPort, uint16_t sendPort);

    uint16_t listenPort() const { return listenPort_; }
    uint16_t sendPort() const { return sendPort_; }

    bool send(const Message& message);
    bool send(std::span<const Message> messages, uint64_t timeTag = kImmediately);

    struct Received
    {
        std::vector<Packet> packets;
        // Datagrams that weren't OSC, and why the last of them wasn't.
        size_t refused = 0;
        std::string lastError;
    };
    // Non-blocking: what's arrived since last asked (at most `limit`
    // datagrams, so a flood can't hold up the caller).
    Received receive(size_t limit = 256);

private:
    UdpSocket socket_;
    uint16_t listenPort_ = 0;
    uint16_t sendPort_ = 0;
    std::vector<uint8_t> buffer_;
};

} // namespace viewer::net::osc
