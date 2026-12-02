#pragma once

// What the viewer and its launcher both need of the programs installed
// together: finding one beside this one, starting one in this one's place
// (the viewer the launcher, to update), the launcher running the viewer and
// waiting to see how it ends, and where their logs go.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace viewer
{

// The program `name` (".exe" added on Windows) in this one's folder.
std::filesystem::path siblingProgram(std::string_view name);

// Starts `program` with `arguments` (not counting its name) in place of this
// one, which should have let go of its window and devices first. On Linux
// and macOS this process becomes it (exec), so it never returns but on
// failure: an AppImage stays mounted only while its first process runs. On
// Windows it's started, and returns true: the caller then exits.
// False (said in the log) if it couldn't be started.
bool startInPlace(const std::filesystem::path& program, const std::vector<std::string>& arguments);

// Set (to "1") in the viewer's environment by the launcher that started it
// and waits for it (runAndWait). The viewer then leaves updating to it:
// it exits with kExitShowLauncher rather than starting another launcher.
inline constexpr const char* kWatchedVariable = "VIEWER_LAUNCHER_WATCHING";
inline constexpr int kExitShowLauncher = 75;

// How a program run by runAndWait ended.
struct ProgramExit
{
    enum class How
    {
        Exited,  // by itself, with `code`
        Stopped, // asked to by someone else (SIGTERM, SIGINT, SIGHUP; Windows' debugger)
        Crashed, // anything else: a fault, abort(), killed (SIGKILL: out of memory?)
    };
    How how = How::Exited;
    int code = 0; // Exited's
    // Crashed's and Stopped's, for people: "SIGSEGV", "exception 0xC0000005".
    std::string description;
};

// What a program's raw status says (SDL_WaitProcess's: a signal is
// negative on POSIX; on Windows, the 32-bit exit code, NTSTATUS for an
// unhandled exception).
ProgramExit classifyExit(int status);

// Starts `program` with `arguments` and kWatchedVariable set, with this
// one's standard error, and waits until it ends (this one stays the
// AppImage's first process meanwhile). Nothing (said in the log)
// if it couldn't be started.
std::optional<ProgramExit> runAndWait(const std::filesystem::path& program,
                                      const std::vector<std::string>& arguments);

// Where the viewer's and launcher's logs are kept: %LOCALAPPDATA%\<kDirectory>
// (Windows), ~/Library/Logs/<kDirectory> (macOS), $XDG_STATE_HOME/<kDirectory>
// (else ~/.local/state/<kDirectory>).
std::filesystem::path logDirectory();

// Packaged programs started from a menu or shortcut have no console, so the
// log (stderr) would go nowhere. Sends it to <logDirectory>/<name>.log
// instead, keeping the run before as <name>.old.log. When stderr already goes
// somewhere someone reads it, it stays there: on Windows a console or a file
// (`<program>.exe 2> file`), elsewhere a terminal or a pipe. True when it
// now goes to the file.
bool logToFileWithoutConsole(const std::string& name);

} // namespace viewer
