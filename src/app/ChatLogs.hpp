#pragma once

// Chat kept on this computer: every line of local chat, instant messages and
// group chats, appended as it's heard to a text file per conversation, in a
// folder per account and grid:
//   <config>/<first>.<last>.<grid>/chat.txt              local chat
//   <config>/<first>.<last>.<grid>/<username>.txt        one to one
//   <config>/<first>.<last>.<grid>/<name>_(group).txt    group and ad-hoc chats
// (<config> is ~/.config/<kDirectory> on Linux, %APPDATA%\<kDirectory> on
// Windows, as the saved logins'). Each line is
//   [2026/11/30 14:05]  Name: what was said
// (a message of several lines: the rest each on a line starting with a
// space). The first
// time a conversation is seen this login, its last lines are read back, to
// show before what's new.

#include "viewer/core/Uuid.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace viewer
{

class LocalChat;
class InstantMessages;
struct ImConversation;

struct LoggedLine
{
    std::chrono::system_clock::time_point when{};
    std::string text; // "Name: what was said", or "Name waves"
    bool operator==(const LoggedLine&) const = default;
};

class ChatLogs
{
public:
    // How many lines are read back.
    static constexpr size_t kHistoryLines = 25;
    // Local chat's key for history().
    static constexpr std::string_view kNearby = "nearby";

    // Where the accounts' folders go.
    static std::filesystem::path defaultRoot();
    // "first.last.grid" (lowercase; "resident" if there's no last name). The
    // grid: "agni" or "aditi" for Second Life's, else the login URI's host.
    static std::string accountFolder(std::string_view first, std::string_view last,
                                     std::string_view loginUri);
    // "First Last" or "First" (as names come in messages): "first.last" or
    // "first".
    static std::string usernameOf(std::string_view legacyName);
    // A file name made safe (characters no file system takes become '_').
    static std::string safeFileName(std::string_view name);

    // "[2026/11/30 14:05]  " + text (local time; each line after the first
    // starts with a space); and back (one line). Not a logged line: nothing.
    static std::string formatLine(std::chrono::system_clock::time_point when, std::string_view text);
    static std::optional<LoggedLine> parseLine(std::string_view line);
    // A log's last `count` lines (lines without a time stamp go with the one
    // before); none if there's no file.
    static std::vector<LoggedLine> readTail(const std::filesystem::path& file, size_t count);

    explicit ChatLogs(std::filesystem::path root = defaultRoot());

    // Logged in: lines go to this account's folder from now on (local
    // chat's history is read). Logged out: nothing more.
    void open(const std::string& accountFolder);
    void close();
    bool isOpen() const { return !folder_.empty(); }
    const std::filesystem::path& folder() const { return folder_; }

    // Once a frame: writes the lines heard since the last call. A
    // conversation's history is read the first time it's seen (before any
    // of its lines are written). `username`: an avatar's username, if
    // known yet (one-to-one logs are named after it); empty if it never
    // will be (the conversation's name is used).
    using UsernameOf = std::function<std::optional<std::string>(const Uuid&)>;
    void record(const LocalChat& chat);
    void record(const InstantMessages& ims, const UsernameOf& username);

    // What was read back for a conversation (kNearby, or a session's id).
    const std::vector<LoggedLine>& history(std::string_view key) const;
    // Changes whenever any history does.
    uint64_t version() const { return version_; }

    // The file a conversation is logged in, once its name is known.
    std::optional<std::filesystem::path> fileFor(const ImConversation& c,
                                                 const UsernameOf& username) const;

private:
    void append(const std::filesystem::path& file, const std::string& text);

    std::filesystem::path root_;
    std::filesystem::path folder_;
    bool localStarted_ = false;
    uint64_t localLogged_ = 0; // local chat's lines (by number) written
    struct Logged
    {
        std::filesystem::path file;
        uint64_t lines = 0; // its lines (by number) written
    };
    std::unordered_map<Uuid, Logged> ims_;
    std::unordered_map<std::string, std::vector<LoggedLine>> history_;
    uint64_t version_ = 0;
    bool warned_ = false;
};

} // namespace viewer
