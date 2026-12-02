#pragma once

// Crash reports waiting to be sent, shared by the viewer (which writes
// them: CrashHandler.hpp) and the launcher (which asks whether to send
// them, and sends them to viewerconfig: docs/viewerconfig-api.md, Crash
// reports). Nothing is sent without asking.
//
// Each is a folder under directory(), named "<seconds since 1970>-<process
// id>" for the run that crashed, holding report.txt and, once the viewer
// has started again, that run's log (<kExecutable>.log): the viewer starts
// a new log each time, so it saves the old one there first (keepLog). Until
// then the run's log is the one in logDirectory().

#include "Programs.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace viewer::crash
{

// <logDirectory>/crash.
std::filesystem::path directory();

inline constexpr const char* kReportFile = "report.txt";
// The first line of report.txt.
inline constexpr std::string_view kReportHeader = "crash report 1";
// Kept at most, newest first; older ones are thrown away unsent.
inline constexpr size_t kKeep = 5;
// How much of a long log is sent: its start (what the computer is) and its
// end (what happened), with what's between left out.
inline constexpr size_t kLogHead = 256 * 1024;
inline constexpr size_t kLogTail = 1280 * 1024;

struct Report
{
    std::filesystem::path folder;
    int64_t started = 0; // the run's, in seconds since 1970 (from the folder's name)
    std::string text;    // report.txt
    // From the text.
    std::string version;
    std::string reason;
    bool logged = false; // the run's log was in its file
};

// report.txt's fields ("key: value" lines, before "frames:"), into `report`.
void parseReport(Report& report);

// Waiting to be sent, newest first (and older than kKeep removed).
std::vector<Report> pending();

// The viewer, before it starts its log: the newest report without its run's
// log gets it (when that run had one).
void keepLog();

// The launcher, when the viewer it was waiting for crashed without writing
// a report (or ended in a way the handler can't see): one saying how it
// ended. `started`: when it was started, in seconds since 1970.
void writeNote(const ProgramExit& exit, int64_t started);

// The newest report is of a run that started at or after `started`.
bool reportSince(int64_t started);

// Deletes it (sent, or not wanted).
void discard(const Report& report);

// The log that goes with it, shortened (kLogHead, kLogTail) and redacted.
// Empty when there's none.
std::string logFor(const Report& report);

// Personal things out of a log before it's sent: local chat's words, the
// account's name (from its "logged in as" line), and the home folder
// (`home`, "" for none) in paths.
std::string redactLog(std::string_view log, std::string_view home);

// The upload's JSON body: {"report": ..., "log": ...}, invalid UTF-8
// replaced.
std::string uploadBody(std::string_view report, std::string_view log);

// `data` gzip-compressed (the upload's sent so: Content-Encoding: gzip).
// Empty if it couldn't be.
std::vector<uint8_t> gzip(std::string_view data);

// `text` as a JSON string, quotes included.
std::string jsonString(std::string_view text);

} // namespace viewer::crash
