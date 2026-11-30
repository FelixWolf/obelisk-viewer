#include "ChatLogs.hpp"

#include "InstantMessages.hpp"
#include "LocalChat.hpp"
#include "SavedLogins.hpp"

#include "viewer/core/Log.hpp"
#include "viewer/session/Login.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <format>
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace viewer
{

namespace
{

// Names are UTF-8; a path made from one must say so (Windows).
fs::path utf8Path(std::string_view name)
{
    return fs::path(std::u8string(name.begin(), name.end()));
}

std::string lower(std::string_view s)
{
    std::string out(s);
    for(char& c : out)
    {
        if(c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

std::tm localTime(std::chrono::system_clock::time_point when)
{
    const std::time_t t = std::chrono::system_clock::to_time_t(when);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    return local;
}

// A local chat line as written: "Name: text", or the text alone for emotes
// (the name is in it) and lines without a name.
std::string localText(const ChatLine& c)
{
    if(c.emote || c.fromName.empty())
    {
        return c.text;
    }
    return c.fromName + ": " + c.text;
}

std::string imText(const ImMessage& m)
{
    const bool emote = m.text.starts_with("/me ") || m.text.starts_with("/me'");
    std::string text = emote ? m.fromName + m.text.substr(3)
                       : m.fromName.empty() ? m.text
                                            : m.fromName + ": " + m.text;
    if(m.saved)
    {
        text = "(saved) " + text;
    }
    if(m.response)
    {
        text = "(automatic answer) " + text;
    }
    return text;
}

const std::vector<LoggedLine> kNone;

} // namespace

fs::path ChatLogs::defaultRoot()
{
    return SavedLogins::defaultListFile().parent_path();
}

std::string ChatLogs::accountFolder(std::string_view first, std::string_view last,
                                    std::string_view loginUri)
{
    std::string grid;
    if(loginUri == session::kAgniLoginUri)
    {
        grid = "agni";
    }
    else if(loginUri == session::kAditiLoginUri)
    {
        grid = "aditi";
    }
    else
    {
        // The host: after "scheme://" (and any "user@"), before the port or
        // path.
        std::string_view host = loginUri;
        if(const size_t scheme = host.find("://"); scheme != std::string_view::npos)
        {
            host.remove_prefix(scheme + 3);
        }
        host = host.substr(0, host.find_first_of("/?#"));
        if(const size_t at = host.rfind('@'); at != std::string_view::npos)
        {
            host.remove_prefix(at + 1);
        }
        host = host.substr(0, host.find(':'));
        grid = host.empty() ? std::string("grid") : lower(host);
    }
    return safeFileName(lower(first) + "." + (last.empty() ? std::string("resident") : lower(last)) +
                        "." + grid);
}

std::string ChatLogs::usernameOf(std::string_view legacyName)
{
    std::string name = lower(legacyName);
    while(!name.empty() && name.back() == ' ')
    {
        name.pop_back();
    }
    if(name.ends_with(" resident"))
    {
        name.resize(name.size() - 9);
    }
    std::replace(name.begin(), name.end(), ' ', '.');
    return name;
}

std::string ChatLogs::safeFileName(std::string_view name)
{
    std::string out;
    out.reserve(name.size());
    for(const char c : name)
    {
        const auto u = static_cast<unsigned char>(c);
        const bool bad = u < 0x20 || u == 0x7f || c == '/' || c == '\\' || c == ':' || c == '*' ||
                         c == '?' || c == '"' || c == '<' || c == '>' || c == '|';
        out.push_back(bad ? '_' : c);
    }
    // Windows takes neither trailing dots and spaces nor "." and "..".
    while(!out.empty() && (out.back() == '.' || out.back() == ' '))
    {
        out.pop_back();
    }
    while(!out.empty() && out.front() == '.')
    {
        out.erase(out.begin());
    }
    return out.empty() ? std::string("_") : out;
}

std::string ChatLogs::formatLine(std::chrono::system_clock::time_point when, std::string_view text)
{
    const std::tm t = localTime(when);
    std::string out = std::format("[{:04}/{:02}/{:02} {:02}:{:02}]  ", t.tm_year + 1900,
                                  t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min);
    // A message's lines after its first start with a space (none of the
    // stamped ones do).
    for(const char c : text)
    {
        if(c == '\r')
        {
            continue;
        }
        out += c;
        if(c == '\n')
        {
            out += ' ';
        }
    }
    return out;
}

std::optional<LoggedLine> ChatLogs::parseLine(std::string_view line)
{
    // "[YYYY/MM/DD HH:MM]" then text (after two spaces, or one).
    if(line.size() < 18 || line[0] != '[' || line[17] != ']')
    {
        return std::nullopt;
    }
    auto number = [&](size_t at, size_t digits) -> int
    {
        int n = 0;
        for(size_t i = 0; i < digits; ++i)
        {
            const char c = line[at + i];
            if(c < '0' || c > '9')
            {
                return -1;
            }
            n = n * 10 + (c - '0');
        }
        return n;
    };
    if(line[5] != '/' || line[8] != '/' || line[11] != ' ' || line[14] != ':')
    {
        return std::nullopt;
    }
    std::tm t{};
    t.tm_year = number(1, 4) - 1900;
    t.tm_mon = number(6, 2) - 1;
    t.tm_mday = number(9, 2);
    t.tm_hour = number(12, 2);
    t.tm_min = number(15, 2);
    if(t.tm_year < 0 || t.tm_mon < 0 || t.tm_mday < 0 || t.tm_hour < 0 || t.tm_min < 0)
    {
        return std::nullopt;
    }
    t.tm_isdst = -1;
    const std::time_t time = std::mktime(&t);
    if(time == static_cast<std::time_t>(-1))
    {
        return std::nullopt;
    }
    std::string_view text = line.substr(18);
    for(int i = 0; i < 2 && text.starts_with(' '); ++i)
    {
        text.remove_prefix(1);
    }
    return LoggedLine{std::chrono::system_clock::from_time_t(time), std::string(text)};
}

std::vector<LoggedLine> ChatLogs::readTail(const fs::path& file, size_t count)
{
    std::vector<LoggedLine> lines;
    if(count == 0)
    {
        return lines;
    }
    std::ifstream in(file, std::ios::binary);
    if(!in)
    {
        return lines;
    }
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    // Reads back from the end, more each time, until enough lines start in
    // what was read (or it's the whole file).
    std::streamoff chunk = 16 * 1024;
    for(;;)
    {
        const std::streamoff from = std::max<std::streamoff>(0, size - chunk);
        in.clear();
        in.seekg(from);
        std::string text(static_cast<size_t>(size - from), '\0');
        in.read(text.data(), static_cast<std::streamsize>(text.size()));
        text.resize(static_cast<size_t>(in.gcount()));

        std::string_view rest = text;
        if(from > 0)
        {
            // The first line is likely cut: from the next one.
            const size_t newline = rest.find('\n');
            rest = newline == std::string_view::npos ? std::string_view() : rest.substr(newline + 1);
        }
        lines.clear();
        bool partial = from > 0; // lines before the first stamped one belong to one not read
        while(!rest.empty())
        {
            const size_t newline = rest.find('\n');
            std::string_view line = rest.substr(0, newline);
            rest = newline == std::string_view::npos ? std::string_view() : rest.substr(newline + 1);
            if(line.ends_with('\r'))
            {
                line.remove_suffix(1);
            }
            const bool more = line.starts_with(' '); // a message's next line
            if(more)
            {
                line.remove_prefix(1);
            }
            if(auto parsed = more ? std::nullopt : parseLine(line))
            {
                lines.push_back(std::move(*parsed));
                partial = false;
            }
            else if(!lines.empty())
            {
                lines.back().text += '\n';
                lines.back().text += line;
            }
            else if(!partial && !line.empty())
            {
                // Not ours (edited by hand?): kept as it is.
                lines.push_back({{}, std::string(line)});
            }
        }
        // A trailing newline leaves an empty continuation; drop those.
        for(LoggedLine& l : lines)
        {
            while(l.text.ends_with('\n'))
            {
                l.text.pop_back();
            }
        }
        if(lines.size() >= count || from == 0)
        {
            break;
        }
        chunk *= 4;
    }
    if(lines.size() > count)
    {
        lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(count));
    }
    return lines;
}

ChatLogs::ChatLogs(fs::path root) : root_(std::move(root)) {}

void ChatLogs::open(const std::string& accountFolder)
{
    close();
    folder_ = root_ / utf8Path(accountFolder);
    std::error_code error;
    fs::create_directories(folder_, error);
    if(error)
    {
        log::warn("chat won't be logged: {} can't be made ({})", folder_.string(), error.message());
    }
    history_[std::string(kNearby)] = readTail(folder_ / "chat.txt", kHistoryLines);
    ++version_;
}

void ChatLogs::close()
{
    folder_.clear();
    localStarted_ = false;
    localLogged_ = 0;
    ims_.clear();
    if(!history_.empty())
    {
        history_.clear();
        ++version_;
    }
    warned_ = false;
}

void ChatLogs::append(const fs::path& file, const std::string& text)
{
    std::ofstream out(file, std::ios::app | std::ios::binary);
    out << text;
    if(!out && !warned_)
    {
        warned_ = true;
        log::warn("chat couldn't be logged to {}", file.string());
    }
}

void ChatLogs::record(const LocalChat& chat)
{
    if(!isOpen())
    {
        return;
    }
    // What's in the log when it starts is this login's (it's cleared when
    // logging out).
    if(!localStarted_)
    {
        localStarted_ = true;
        localLogged_ = chat.firstNumber() - 1;
    }
    if(chat.added() <= localLogged_)
    {
        localLogged_ = std::min(localLogged_, chat.added());
        return;
    }
    std::string text;
    const uint64_t first = chat.firstNumber();
    for(size_t i = 0; i < chat.log().size(); ++i)
    {
        const uint64_t number = first + i;
        if(number <= localLogged_)
        {
            continue;
        }
        const ChatLine& c = chat.log()[i];
        if(c.chatType == ChatType::StartTyping || c.chatType == ChatType::StopTyping)
        {
            continue;
        }
        text += formatLine(c.when, localText(c));
        text += '\n';
    }
    localLogged_ = chat.added();
    if(!text.empty())
    {
        append(folder_ / "chat.txt", text);
    }
}

std::optional<fs::path> ChatLogs::fileFor(const ImConversation& c, const UsernameOf& username) const
{
    if(c.kind == ImConversation::Kind::Session)
    {
        if(c.name.empty())
        {
            return std::nullopt;
        }
        return folder_ / utf8Path(safeFileName(c.name + "_(group)") + ".txt");
    }
    // One to one: their username. A line of theirs has their legacy name;
    // else ask (the conversation's name may be a display name).
    std::string name;
    for(const ImMessage& m : c.lines)
    {
        if(!m.ours && !m.response && m.from == c.other && !m.fromName.empty())
        {
            name = usernameOf(m.fromName);
            break;
        }
    }
    if(name.empty() && username)
    {
        if(const auto u = username(c.other))
        {
            // Empty: it won't be known; the name we have, then.
            name = u->empty() ? usernameOf(c.name) : lower(*u);
            if(name.empty())
            {
                name = c.other.toString();
            }
        }
    }
    if(name.empty())
    {
        return std::nullopt;
    }
    return folder_ / utf8Path(safeFileName(name) + ".txt");
}

void ChatLogs::record(const InstantMessages& ims, const UsernameOf& username)
{
    if(!isOpen())
    {
        return;
    }
    for(const ImConversation& c : ims.conversations())
    {
        auto it = ims_.find(c.session);
        if(it == ims_.end())
        {
            // Not named yet: later (its lines are kept until then).
            const auto file = fileFor(c, username);
            if(!file)
            {
                continue;
            }
            it = ims_.emplace(c.session, Logged{*file, c.added - c.lines.size()}).first;
            history_[c.session.toString()] = readTail(*file, kHistoryLines);
            ++version_;
        }
        Logged& logged = it->second;
        if(c.added <= logged.lines)
        {
            continue;
        }
        std::string text;
        const uint64_t first = c.added - c.lines.size() + 1;
        for(size_t i = 0; i < c.lines.size(); ++i)
        {
            if(first + i > logged.lines)
            {
                text += formatLine(c.lines[i].when, imText(c.lines[i]));
                text += '\n';
            }
        }
        logged.lines = c.added;
        if(!text.empty())
        {
            append(logged.file, text);
        }
    }
}

const std::vector<LoggedLine>& ChatLogs::history(std::string_view key) const
{
    const auto it = history_.find(std::string(key));
    return it == history_.end() ? kNone : it->second;
}

} // namespace viewer
