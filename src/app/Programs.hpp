#pragma once

// What the viewer and its launcher both need of the programs installed
// together: finding one beside this one, and starting one in this one's
// place (the launcher starting the viewer, the viewer the launcher to
// update).

#include <filesystem>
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
// Windows it's started, and returns true: the caller then exits. False (said
// in the log) if it couldn't be started.
bool startInPlace(const std::filesystem::path& program, const std::vector<std::string>& arguments);

#if defined(_WIN32)
// Release builds are GUI programs: no console, so the log (stderr) would go
// nowhere. Sends it to %LOCALAPPDATA%\<kDirectory>\<name>.log instead,
// keeping the run before as <name>.old.log (the one to read after a crash).
// When stderr already goes somewhere (Debug builds' console,
// `<program>.exe 2> file`) it stays there.
void logToFileWithoutConsole(const std::string& name);
#endif

} // namespace viewer
