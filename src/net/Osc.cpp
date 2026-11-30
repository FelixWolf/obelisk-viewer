#include "viewer/net/Osc.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>

namespace viewer::net::osc
{

namespace
{

constexpr uint32_t kLoopback = 0x7F000001u; // 127.0.0.1
constexpr std::string_view kBundleHead{"#bundle\0", 8};
// Bundles inside bundles, at most this deep.
constexpr int kMaxDepth = 8;

size_t aligned(size_t n)
{
    return (n + 3) & ~size_t{3};
}

void pad(std::vector<uint8_t>& out)
{
    out.resize(aligned(out.size()), 0);
}

void put32(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void put64(std::vector<uint8_t>& out, uint64_t v)
{
    put32(out, static_cast<uint32_t>(v >> 32));
    put32(out, static_cast<uint32_t>(v));
}

// A string, its terminator and its padding.
void putString(std::vector<uint8_t>& out, std::string_view s)
{
    out.insert(out.end(), s.begin(), s.end());
    out.push_back(0);
    pad(out);
}

uint32_t get32(std::span<const uint8_t> data, size_t at)
{
    return uint32_t{data[at]} << 24 | uint32_t{data[at + 1]} << 16 | uint32_t{data[at + 2]} << 8 |
           uint32_t{data[at + 3]};
}

uint64_t get64(std::span<const uint8_t> data, size_t at)
{
    return uint64_t{get32(data, at)} << 32 | get32(data, at + 4);
}

// The string at `at` (to its terminator); `at` moves past its padding.
std::expected<std::string, std::string> getString(std::span<const uint8_t> data, size_t& at,
                                                  std::string_view what)
{
    const auto begin = data.begin() + static_cast<std::ptrdiff_t>(at);
    const auto nul = std::find(begin, data.end(), uint8_t{0});
    if(nul == data.end())
    {
        return std::unexpected(std::format("{} isn't terminated", what));
    }
    std::string s(begin, nul);
    const size_t next = aligned(static_cast<size_t>(nul - data.begin()) + 1);
    if(next > data.size())
    {
        return std::unexpected(std::format("{} isn't padded", what));
    }
    at = next;
    return s;
}

std::expected<void, std::string> decodeInto(std::span<const uint8_t> data, Packet& packet,
                                            int depth, bool outer)
{
    if(data.size() >= kBundleHead.size() &&
       std::memcmp(data.data(), kBundleHead.data(), kBundleHead.size()) == 0)
    {
        if(depth >= kMaxDepth)
        {
            return std::unexpected(std::string("bundles nested too deep"));
        }
        if(data.size() < 16)
        {
            return std::unexpected(std::string("bundle too short"));
        }
        if(outer)
        {
            packet.bundle = true;
            packet.timeTag = get64(data, 8);
        }
        size_t at = 16;
        while(at < data.size())
        {
            if(at + 4 > data.size())
            {
                return std::unexpected(std::string("bundle element's size cut short"));
            }
            const uint32_t size = get32(data, at);
            at += 4;
            if(size > data.size() - at)
            {
                return std::unexpected(std::string("bundle element runs past the end"));
            }
            if(auto r = decodeInto(data.subspan(at, size), packet, depth + 1, false); !r)
            {
                return r;
            }
            at += size;
        }
        return {};
    }
    auto message = decodeMessage(data);
    if(!message)
    {
        return std::unexpected(std::move(message.error()));
    }
    packet.messages.push_back(std::move(*message));
    return {};
}

} // namespace

std::vector<uint8_t> encode(const Message& message)
{
    std::vector<uint8_t> out;
    putString(out, message.address);

    std::string tags = ",";
    for(const Argument& a : message.arguments)
    {
        std::visit(
            [&]<typename T>(const T& v)
            {
                if constexpr(std::is_same_v<T, int32_t>)
                {
                    tags += 'i';
                }
                else if constexpr(std::is_same_v<T, float>)
                {
                    tags += 'f';
                }
                else if constexpr(std::is_same_v<T, std::string>)
                {
                    tags += 's';
                }
                else if constexpr(std::is_same_v<T, Blob>)
                {
                    tags += 'b';
                }
                else if constexpr(std::is_same_v<T, bool>)
                {
                    tags += v ? 'T' : 'F';
                }
                else if constexpr(std::is_same_v<T, ArrayBegin>)
                {
                    tags += '[';
                }
                else if constexpr(std::is_same_v<T, ArrayEnd>)
                {
                    tags += ']';
                }
                else
                {
                    tags += 'N';
                }
            },
            a);
    }
    putString(out, tags);

    for(const Argument& a : message.arguments)
    {
        std::visit(
            [&]<typename T>(const T& v)
            {
                if constexpr(std::is_same_v<T, int32_t>)
                {
                    put32(out, static_cast<uint32_t>(v));
                }
                else if constexpr(std::is_same_v<T, float>)
                {
                    put32(out, std::bit_cast<uint32_t>(v));
                }
                else if constexpr(std::is_same_v<T, std::string>)
                {
                    putString(out, v);
                }
                else if constexpr(std::is_same_v<T, Blob>)
                {
                    put32(out, static_cast<uint32_t>(v.size()));
                    out.insert(out.end(), v.begin(), v.end());
                    pad(out);
                }
                // T, F, N, [ and ] are only their tags.
            },
            a);
    }
    return out;
}

std::vector<uint8_t> encodeBundle(std::span<const Message> messages, uint64_t timeTag)
{
    if(messages.empty())
    {
        return {};
    }
    if(messages.size() == 1)
    {
        return encode(messages.front());
    }
    std::vector<uint8_t> out(kBundleHead.begin(), kBundleHead.end());
    put64(out, timeTag);
    for(const Message& m : messages)
    {
        const std::vector<uint8_t> element = encode(m);
        put32(out, static_cast<uint32_t>(element.size()));
        out.insert(out.end(), element.begin(), element.end());
    }
    return out;
}

std::expected<Message, std::string> decodeMessage(std::span<const uint8_t> data)
{
    if(data.empty())
    {
        return std::unexpected(std::string("empty"));
    }
    if(data[0] != '/')
    {
        return std::unexpected(std::string("address doesn't start with /"));
    }
    size_t at = 0;
    auto address = getString(data, at, "address");
    if(!address)
    {
        return std::unexpected(std::move(address.error()));
    }
    Message message{std::move(*address)};

    // OSC 1.0 lets the oldest senders leave out the type tags: no arguments.
    if(at == data.size())
    {
        return message;
    }
    if(data[at] != ',')
    {
        return std::unexpected(std::string("expected ',' after the address"));
    }
    auto tags = getString(data, at, "type tags");
    if(!tags)
    {
        return std::unexpected(std::move(tags.error()));
    }

    for(const char tag : std::string_view(*tags).substr(1))
    {
        switch(tag)
        {
        case 'i':
        case 'f':
        {
            if(at + 4 > data.size())
            {
                return std::unexpected(std::format("'{}' argument cut short", tag));
            }
            const uint32_t bits = get32(data, at);
            at += 4;
            if(tag == 'i')
            {
                message.arguments.emplace_back(static_cast<int32_t>(bits));
            }
            else
            {
                message.arguments.emplace_back(std::bit_cast<float>(bits));
            }
            break;
        }
        case 's':
        {
            auto s = getString(data, at, "string argument");
            if(!s)
            {
                return std::unexpected(std::move(s.error()));
            }
            message.arguments.emplace_back(std::move(*s));
            break;
        }
        case 'b':
        {
            if(at + 4 > data.size())
            {
                return std::unexpected(std::string("blob's size cut short"));
            }
            const uint32_t size = get32(data, at);
            at += 4;
            if(size > data.size() - at || aligned(at + size) > data.size())
            {
                return std::unexpected(std::string("blob runs past the end"));
            }
            message.arguments.emplace_back(Blob(data.begin() + static_cast<std::ptrdiff_t>(at),
                                                data.begin() +
                                                    static_cast<std::ptrdiff_t>(at + size)));
            at = aligned(at + size);
            break;
        }
        case 'T':
            message.arguments.emplace_back(true);
            break;
        case 'F':
            message.arguments.emplace_back(false);
            break;
        case 'N':
            message.arguments.emplace_back(Nil{});
            break;
        case '[':
            message.arguments.emplace_back(ArrayBegin{});
            break;
        case ']':
            message.arguments.emplace_back(ArrayEnd{});
            break;
        default:
            return std::unexpected(std::format("unknown type tag '{}'", tag));
        }
    }
    return message;
}

std::expected<Packet, std::string> decode(std::span<const uint8_t> data)
{
    if(data.empty())
    {
        return std::unexpected(std::string("empty"));
    }
    Packet packet;
    if(auto r = decodeInto(data, packet, 0, true); !r)
    {
        return std::unexpected(std::move(r.error()));
    }
    return packet;
}

std::vector<Argument> flattened(std::span<const Argument> arguments)
{
    std::vector<Argument> out;
    out.reserve(arguments.size());
    for(const Argument& a : arguments)
    {
        if(!std::holds_alternative<ArrayBegin>(a) && !std::holds_alternative<ArrayEnd>(a))
        {
            out.push_back(a);
        }
    }
    return out;
}

std::string describe(const Message& message)
{
    std::string out = message.address;
    bool first = true;
    for(const Argument& argument : message.arguments)
    {
        if(std::holds_alternative<ArrayEnd>(argument))
        {
            out += "]";
            continue;
        }
        out += first ? " " : (out.back() == '[' ? "" : ", ");
        first = false;
        std::visit(
            [&]<typename T>(const T& v)
            {
                if constexpr(std::is_same_v<T, int32_t> || std::is_same_v<T, float>)
                {
                    out += std::format("{}", v);
                }
                else if constexpr(std::is_same_v<T, std::string>)
                {
                    out += std::format("\"{}\"", v);
                }
                else if constexpr(std::is_same_v<T, Blob>)
                {
                    out += std::format("<{} bytes>", v.size());
                }
                else if constexpr(std::is_same_v<T, bool>)
                {
                    out += v ? "true" : "false";
                }
                else if constexpr(std::is_same_v<T, ArrayBegin>)
                {
                    out += "[";
                }
                else if constexpr(std::is_same_v<T, ArrayEnd>)
                {
                    // (above)
                }
                else
                {
                    out += "nil";
                }
            },
            argument);
    }
    return out;
}

std::expected<Socket, std::string> Socket::open(uint16_t listenPort, uint16_t sendPort)
{
    auto udp = UdpSocket::open(Endpoint{kLoopback, listenPort});
    if(!udp)
    {
        return std::unexpected(std::move(udp.error()));
    }
    Socket s;
    s.socket_ = std::move(*udp);
    s.listenPort_ = listenPort;
    s.sendPort_ = sendPort;
    s.buffer_.resize(65536); // the largest a UDP datagram can be
    return s;
}

bool Socket::send(const Message& message)
{
    return socket_.sendTo(encode(message), Endpoint{kLoopback, sendPort_});
}

bool Socket::send(std::span<const Message> messages, uint64_t timeTag)
{
    if(messages.empty())
    {
        return true;
    }
    return socket_.sendTo(encodeBundle(messages, timeTag), Endpoint{kLoopback, sendPort_});
}

Socket::Received Socket::receive(size_t limit)
{
    Received received;
    for(size_t i = 0; i < limit; i++)
    {
        const auto size = socket_.receive(buffer_);
        if(!size)
        {
            break;
        }
        auto packet = decode(std::span<const uint8_t>(buffer_).first(*size));
        if(!packet)
        {
            received.refused++;
            received.lastError = std::move(packet.error());
            continue;
        }
        received.packets.push_back(std::move(*packet));
    }
    return received;
}

} // namespace viewer::net::osc
