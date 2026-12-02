#pragma once

// The viewer's crash handler: when the viewer crashes (a fault, abort(),
// an exception nobody caught), it writes a crash report in a folder of its
// own under crash::directory() (CrashReport.hpp), says so in the log, and
// lets the crash go on, so the process ends the way it would have (the
// launcher watching it sees that too). The launcher then asks whether to
// send it; nothing is sent without asking.
//
// The report is text: the version, what happened and where, the crashing
// thread's name, then its stack as each frame's module (a file name, never
// its folder) and offset in it, for the server to look up in that
// release's symbols (docs/viewerconfig-api.md, Crash reports).
//
// It runs in a process that's broken, so it allocates nothing and takes no
// locks it can help: everything it needs is made ready by install().
//
// Not caught (the launcher still sees the viewer end, and reports that
// much): a stack overflow on a thread other than the one that installed it
// (Linux), a crash inside the handler, being killed, and Windows' fast
// fail (__fastfail, the C runtime's invalid parameter handler).

namespace viewer::crash
{

// Once, early in main. `logged`: the log goes to its file
// (logToFileWithoutConsole), so it can go with the report.
void installHandler(bool logged);

} // namespace viewer::crash
