#include "ChatLogs.hpp"

#include "InstantMessages.hpp"
#include "LocalChat.hpp"

#include "viewer/protocol/Messages.hpp"
#include "viewer/session/Login.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace viewer;
namespace fs = std::filesystem;
namespace msg = viewer::protocol::msg;

namespace
{

const Uuid kSelf = *Uuid::parse("11111111-1111-1111-1111-111111111111");
const Uuid kAnn = *Uuid::parse("22222222-2222-2222-2222-222222222222");
const Uuid kGroup = *Uuid::parse("6a1b2c3d-0000-4000-8000-00000000abcd");
const auto kNow = std::chrono::system_clock::time_point(std::chrono::seconds(1'700'000'000));

// A folder of its own, gone afterwards.
struct TempFolder
{
    fs::path path;
    TempFolder()
    {
        path = fs::temp_directory_path() /
               ("chatlogs-test-" + std::to_string(std::chrono::steady_clock::now()
                                                      .time_since_epoch()
                                                      .count()));
        fs::create_directories(path);
    }
    ~TempFolder()
    {
        std::error_code e;
        fs::remove_all(path, e);
    }
};

std::string read(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

void hear(LocalChat& chat, std::string text)
{
    chat.handle(ChatSource::Agent, ChatType::Normal, 1, kAnn, {}, "Ann Resident", std::move(text),
                nullptr, LocalChat::Clock::now());
}

msg::ImprovedInstantMessage im(const Uuid& from, uint8_t dialog, const Uuid& session,
                               std::string text)
{
    msg::ImprovedInstantMessage m;
    m.AgentData.AgentID = from;
    m.MessageBlock.ToAgentID = kSelf;
    m.MessageBlock.Dialog = dialog;
    m.MessageBlock.ID = session;
    m.MessageBlock.FromAgentName = protocol::fromString("Ann Resident");
    m.MessageBlock.Message = protocol::fromString(text);
    m.MessageBlock.BinaryBucket = {0};
    return m;
}

const ChatLogs::UsernameOf kNoNames = [](const Uuid&) { return std::optional<std::string>(); };

} // namespace

TEST_CASE("Chat logs: names of folders and files")
{
    CHECK(ChatLogs::accountFolder("Ann", "Resident", session::kAgniLoginUri) == "ann.resident.agni");
    CHECK(ChatLogs::accountFolder("Ann", "", session::kAditiLoginUri) == "ann.resident.aditi");
    CHECK(ChatLogs::accountFolder("Bo", "Lee", "https://user@Grid.Example.org:8002/login?x") ==
          "bo.lee.grid.example.org");
    CHECK(ChatLogs::usernameOf("Ann") == "ann");
    CHECK(ChatLogs::usernameOf("Ann Resident") == "ann");
    CHECK(ChatLogs::usernameOf("Bo Lee") == "bo.lee");
    CHECK(ChatLogs::safeFileName("A/B: c?_(group)") == "A_B_ c__(group)");
    CHECK(ChatLogs::safeFileName("..") == "_");
}

TEST_CASE("Chat logs: a line and back, several lines said as one")
{
    const std::string line = ChatLogs::formatLine(kNow, "Ann: hi");
    const auto parsed = ChatLogs::parseLine(line);
    REQUIRE(parsed);
    CHECK(parsed->when == std::chrono::floor<std::chrono::minutes>(kNow)); // to the minute
    CHECK(line.substr(18, 2) == "  ");
    CHECK(ChatLogs::formatLine(kNow, "Ann: a\nb\r\nc").substr(18) == "  Ann: a\n b\n c");
    CHECK(parsed->text == "Ann: hi");
    CHECK_FALSE(ChatLogs::parseLine("just text"));

    TempFolder dir;
    const fs::path file = dir.path / "x.txt";
    {
        std::ofstream out(file, std::ios::binary);
        out << ChatLogs::formatLine(kNow, "Ann: one\n[2018/01/12 22:30]  two") << '\n'
            << ChatLogs::formatLine(kNow, "Ann: three") << '\n';
    }
    const auto lines = ChatLogs::readTail(file, 25);
    REQUIRE(lines.size() == 2);
    CHECK(lines[0].text == "Ann: one\n[2018/01/12 22:30]  two");
    CHECK(lines[1].text == "Ann: three");
    CHECK(ChatLogs::readTail(dir.path / "none.txt", 25).empty());
}

TEST_CASE("Chat logs: only the last lines are read back, from big files too")
{
    TempFolder dir;
    const fs::path file = dir.path / "big.txt";
    {
        std::ofstream out(file, std::ios::binary);
        for(int i = 0; i < 5000; ++i)
        {
            out << ChatLogs::formatLine(kNow, "Ann: line " + std::to_string(i) +
                                                  std::string(40, 'x'))
                << '\n';
        }
    }
    const auto lines = ChatLogs::readTail(file, ChatLogs::kHistoryLines);
    REQUIRE(lines.size() == ChatLogs::kHistoryLines);
    CHECK(lines.front().text.starts_with("Ann: line 4975"));
    CHECK(lines.back().text.starts_with("Ann: line 4999"));
}

TEST_CASE("Chat logs: local chat written as heard, history read back next login")
{
    TempFolder dir;
    LocalChat chat;
    {
        ChatLogs logs(dir.path);
        logs.open("ann.resident.agni");
        CHECK(logs.history(ChatLogs::kNearby).empty());
        hear(chat, "hello");
        logs.record(chat);
        hear(chat, "/me waves");
        logs.record(chat);
        logs.record(chat); // nothing new
        logs.close();
        chat.clear();
    }
    const std::string text = read(dir.path / "ann.resident.agni" / "chat.txt");
    CHECK(text.find("]  Ann Resident: hello\n") != std::string::npos);
    CHECK(text.find("]  Ann Resident waves\n") != std::string::npos);
    CHECK(std::count(text.begin(), text.end(), '\n') == 2);

    ChatLogs logs(dir.path);
    logs.open("ann.resident.agni");
    const auto& history = logs.history(ChatLogs::kNearby);
    REQUIRE(history.size() == 2);
    CHECK(history[0].text == "Ann Resident: hello");
    // What was already heard isn't written again.
    logs.record(chat);
    CHECK(read(dir.path / "ann.resident.agni" / "chat.txt") == text);
}

TEST_CASE("Chat logs: instant messages by username, group chats marked")
{
    TempFolder dir;
    ChatLogs logs(dir.path);
    logs.open("me.resident.agni");
    InstantMessages ims;
    const Uuid session = directSession(kSelf, kAnn);
    ims.handle(im(kAnn, ImDialog::NothingSpecial, session, "hi there"), kSelf, kNow);
    llsd::Value body;
    llsd::Value& p = body["instantmessage"]["message_params"];
    p["id"] = kGroup;
    p["from_id"] = kAnn;
    p["from_name"] = "Ann Resident";
    p["message"] = "hello group";
    const std::string group = "Fun Group";
    llsd::Binary bucket(group.begin(), group.end());
    bucket.push_back(0);
    p["data"]["binary_bucket"] = bucket;
    REQUIRE(ims.invitation(body, kSelf, kNow));
    const uint64_t before = logs.version();
    logs.record(ims, kNoNames);
    CHECK(logs.version() != before);
    CHECK(logs.history(session.toString()).empty());

    const fs::path folder = dir.path / "me.resident.agni";
    CHECK(read(folder / "ann.txt").find("]  Ann: hi there\n") != std::string::npos);
    CHECK(read(folder / "Fun Group_(group).txt").find("]  Ann: hello group\n") !=
          std::string::npos);

    // Next login: the history, then only what's new.
    logs.close();
    logs.open("me.resident.agni");
    InstantMessages again;
    again.handle(im(kAnn, ImDialog::NothingSpecial, session, "back"), kSelf, kNow);
    logs.record(again, kNoNames);
    const auto& history = logs.history(session.toString());
    REQUIRE(history.size() == 1);
    CHECK(history[0].text == "Ann: hi there");
    const std::string text = read(folder / "ann.txt");
    CHECK(text.find("]  Ann: back\n") != std::string::npos);
    CHECK(std::count(text.begin(), text.end(), '\n') == 2);
}

TEST_CASE("Chat logs: a conversation we started waits for their username")
{
    TempFolder dir;
    ChatLogs logs(dir.path);
    logs.open("me.resident.agni");
    InstantMessages ims;
    const Uuid session = ims.start(kSelf, kAnn, "Annie (display)", kNow);
    ims.send(session, "hey", kSelf, "Me", kNow);
    logs.record(ims, kNoNames);
    const fs::path folder = dir.path / "me.resident.agni";
    CHECK(fs::is_empty(folder));
    logs.record(ims, [](const Uuid&) { return std::optional<std::string>("ann"); });
    CHECK(read(folder / "ann.txt").find("]  Me: hey\n") != std::string::npos);
}
