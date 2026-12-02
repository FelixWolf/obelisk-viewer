#include "CrashReport.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/core/Log.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>

#include <zlib.h>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace viewer::crash
{

namespace fs = std::filesystem;

namespace
{

std::string readFile(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string logName()
{
    return std::string(branding::kExecutable) + ".log";
}

// "<seconds>-<pid>": the seconds. -1 when it's not one of ours.
int64_t startedFromName(const std::string& name)
{
    const size_t dash = name.find('-');
    int64_t seconds = 0;
    const auto [end, error] = std::from_chars(name.data(), name.data() + dash, seconds);
    if(dash == std::string::npos || dash == 0 || error != std::errc() || end != name.data() + dash)
    {
        return -1;
    }
    return seconds;
}

void replaceAll(std::string& text, std::string_view what, std::string_view with)
{
    if(what.empty())
    {
        return;
    }
    for(size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + with.size()))
    {
        text.replace(at, what.size(), with);
    }
}

std::string homeFolder()
{
#if defined(_WIN32)
    const char* home = std::getenv("USERPROFILE");
#else
    const char* home = std::getenv("HOME");
#endif
    std::string folder = home ? home : "";
    // "/" or "C:\" alone would take every path's start.
    return folder.size() > 3 ? folder : "";
}

} // namespace

fs::path directory()
{
    return logDirectory() / "crash";
}

void parseReport(Report& report)
{
    std::string_view rest = report.text;
    while(!rest.empty())
    {
        const size_t end = rest.find('\n');
        std::string_view line = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        if(!line.empty() && line.back() == '\r')
        {
            line.remove_suffix(1);
        }
        if(line == "frames:")
        {
            break;
        }
        const size_t colon = line.find(": ");
        if(colon == std::string_view::npos)
        {
            continue;
        }
        const std::string_view key = line.substr(0, colon);
        const std::string_view value = line.substr(colon + 2);
        if(key == "version")
        {
            report.version = value;
        }
        else if(key == "reason")
        {
            report.reason = value;
        }
        else if(key == "log")
        {
            report.logged = value == "yes";
        }
    }
}

std::vector<Report> pending()
{
    std::vector<Report> reports;
    std::error_code error;
    for(const fs::directory_entry& entry : fs::directory_iterator(directory(), error))
    {
        const std::string name = entry.path().filename().string();
        const int64_t started = startedFromName(name);
        if(started < 0 || !entry.is_directory(error))
        {
            continue;
        }
        Report report;
        report.folder = entry.path();
        report.started = started;
        report.text = readFile(entry.path() / kReportFile);
        if(!report.text.starts_with(kReportHeader))
        {
            // Not finished (or not ours): only its folder's left after a
            // while.
            continue;
        }
        parseReport(report);
        reports.push_back(std::move(report));
    }
    std::ranges::sort(reports, [](const Report& a, const Report& b)
                      { return a.started > b.started || (a.started == b.started && a.folder > b.folder); });
    while(reports.size() > kKeep)
    {
        discard(reports.back());
        reports.pop_back();
    }
    return reports;
}

void keepLog()
{
    const std::vector<Report> reports = pending();
    if(reports.empty())
    {
        return;
    }
    const Report& newest = reports.front();
    const fs::path kept = newest.folder / logName();
    std::error_code error;
    if(!newest.logged || fs::exists(kept, error))
    {
        return;
    }
    fs::copy_file(logDirectory() / logName(), kept, error);
    if(error)
    {
        log::warn("crash report: its log couldn't be kept: {}", error.message());
    }
}

void writeNote(const ProgramExit& exit, int64_t started)
{
    const int64_t now =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
#if defined(_WIN32)
    const int pid = _getpid();
#else
    const int pid = static_cast<int>(getpid());
#endif
    const fs::path folder = directory() / std::format("{}-{}", started, pid);
    std::error_code error;
    fs::create_directories(folder, error);
    // The viewer's log is its run's if it was written since it started.
    bool logged = false;
    const fs::path log = logDirectory() / logName();
    if(const auto written = fs::last_write_time(log, error); !error)
    {
        const auto writtenSeconds = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::clock_cast<std::chrono::system_clock>(written).time_since_epoch());
        logged = writtenSeconds.count() >= started;
    }
    std::ofstream out(folder / kReportFile, std::ios::binary | std::ios::trunc);
    out << kReportHeader << '\n'
        << "version: " << VIEWER_VERSION << '\n'
#if defined(_WIN32)
        << "os: windows\n"
#elif defined(__APPLE__)
        << "os: macos\n"
#else
        << "os: linux\n"
#endif
        << "time: " << now << '\n'
        << "reason: " << exit.description << '\n'
        << "seen by: launcher\n"
        << "log: " << (logged ? "yes" : "no") << '\n';
    if(!out)
    {
        log::warn("crash report: {} couldn't be written", (folder / kReportFile).string());
    }
}

bool reportSince(int64_t started)
{
    const std::vector<Report> reports = pending();
    return !reports.empty() && reports.front().started >= started;
}

void discard(const Report& report)
{
    std::error_code error;
    fs::remove_all(report.folder, error);
}

std::string logFor(const Report& report)
{
    std::error_code error;
    fs::path file = report.folder / logName();
    if(!fs::exists(file, error))
    {
        if(!report.logged)
        {
            return {};
        }
        file = logDirectory() / logName();
    }
    std::string log = readFile(file);
    if(log.size() > kLogHead + kLogTail)
    {
        const size_t left = log.size() - kLogHead - kLogTail;
        log = log.substr(0, kLogHead) + std::format("\n[... {} bytes left out ...]\n", left) +
              log.substr(log.size() - kLogTail);
    }
    return redactLog(log, homeFolder());
}

std::string redactLog(std::string_view log, std::string_view home)
{
    std::string out;
    out.reserve(log.size());
    std::vector<std::string> names;
    std::vector<std::string> agents;
    std::string_view rest = log;
    while(!rest.empty())
    {
        const size_t end = rest.find('\n');
        const std::string_view line =
            rest.substr(0, end == std::string_view::npos ? rest.size() : end + 1);
        rest.remove_prefix(line.size());
        // Local chat, as older viewers logged it (a safety net now): "[info] chat: <who>: <words>".
        if(const size_t chat = line.find("] chat: "); chat != std::string_view::npos)
        {
            out.append(line.substr(0, chat + 8));
            out.append("(left out)");
            if(line.ends_with('\n'))
            {
                out.push_back('\n');
            }
            continue;
        }
        // Session's "logged in as <first> <last> (<agent id>); ...".
        constexpr std::string_view kLoggedIn = "logged in as ";
        if(const size_t at = line.find(kLoggedIn); at != std::string_view::npos)
        {
            const std::string_view after = line.substr(at + kLoggedIn.size());
            const size_t first = after.find(' ');
            const size_t last = first == std::string_view::npos ? first : after.find(' ', first + 1);
            if(last != std::string_view::npos)
            {
                names.emplace_back(after.substr(0, last));
                const size_t open = after.find('(', last);
                const size_t close = open == std::string_view::npos ? open : after.find(')', open);
                if(close != std::string_view::npos)
                {
                    agents.emplace_back(after.substr(open + 1, close - open - 1));
                }
            }
        }
        out.append(line);
    }
    // Throughout, the lines before the one they were found on too.
    for(const std::string& name : names)
    {
        replaceAll(out, name, "(your name)");
    }
    for(const std::string& agent : agents)
    {
        if(agent.size() >= 32)
        {
            replaceAll(out, agent, "(your id)");
        }
    }
    replaceAll(out, home, "~");
    return out;
}

std::string jsonString(std::string_view text)
{
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
    const size_t size = text.size();
    for(size_t i = 0; i < size;)
    {
        const unsigned char c = bytes[i];
        if(c < 0x80)
        {
            switch(c)
            {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if(c < 0x20 || c == 0x7f)
                {
                    out += std::format("\\u{:04x}", c);
                }
                else
                {
                    out.push_back(static_cast<char>(c));
                }
            }
            i++;
            continue;
        }
        // A whole, well-formed UTF-8 sequence as it is; anything else U+FFFD.
        const size_t length = c >= 0xF0 && c <= 0xF4 ? 4 : c >= 0xE0 ? 3 : c >= 0xC2 && c < 0xE0 ? 2 : 0;
        bool valid = length != 0 && i + length <= size;
        uint32_t point = length == 2 ? c & 0x1Fu : length == 3 ? c & 0x0Fu : c & 0x07u;
        for(size_t k = 1; valid && k < length; k++)
        {
            valid = (bytes[i + k] & 0xC0) == 0x80;
            point = (point << 6) | (bytes[i + k] & 0x3Fu);
        }
        if(valid)
        {
            // Overlong forms, surrogates and past U+10FFFF.
            valid = !(length == 3 && point < 0x800) && !(length == 4 && point < 0x10000) &&
                    !(point >= 0xD800 && point <= 0xDFFF) && point <= 0x10FFFF;
        }
        if(valid)
        {
            out.append(text.substr(i, length));
            i += length;
        }
        else
        {
            out += "\xEF\xBF\xBD";
            i++;
        }
    }
    out.push_back('"');
    return out;
}

std::vector<uint8_t> gzip(std::string_view data)
{
    z_stream stream{};
    // 15 bits of window, +16: a gzip header and trailer, not zlib's.
    if(deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, 15 + 16, 9, Z_DEFAULT_STRATEGY) != Z_OK)
    {
        return {};
    }
    std::vector<uint8_t> out(deflateBound(&stream, static_cast<uLong>(data.size())) + 32);
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = out.data();
    stream.avail_out = static_cast<uInt>(out.size());
    const int result = deflate(&stream, Z_FINISH);
    const size_t written = stream.total_out;
    deflateEnd(&stream);
    if(result != Z_STREAM_END)
    {
        return {};
    }
    out.resize(written);
    return out;
}

std::string uploadBody(std::string_view report, std::string_view log)
{
    return std::format("{{\"report\":{},\"log\":{}}}", jsonString(report), jsonString(log));
}

} // namespace viewer::crash
