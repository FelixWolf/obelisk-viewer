#include "CrashReport.hpp"
#include "Launcher.hpp"
#include "Programs.hpp"
#include "Settings.hpp"
#include "Updater.hpp"
#include "ViewerSettings.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/core/Log.hpp"

#include <SDL3/SDL_main.h>

#if defined(VIEWER_VELOPACK)
// Velopack.hpp needs it and, on Windows, doesn't include it.
#include <string.h>

#include <Velopack.hpp>
#endif

#include <chrono>
#include <print>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
#if defined(VIEWER_VELOPACK)
    // The installer and updater start the launcher (Velopack's main program)
    // with their own arguments to run these hooks, and it exits here then.
    // Also puts in place an update downloaded but not yet installed, unless
    // the viewer is running: installing would end it (Windows).
    Velopack::VelopackApp::Build()
        .SetAutoApplyOnStartup(!viewer::otherProgramsRunning())
        .Run();
#endif
    viewer::logToFileWithoutConsole(viewer::branding::kLauncherExecutable);
    // The command line goes on to the viewer, but for the mode, which is
    // chosen here. Its --setting applies here too (a test viewerconfig, a
    // theme).
    std::vector<std::string> arguments;
    for(int i = 1; i < argc; i++)
    {
        const std::string arg = argv[i];
        // Its own, not the viewer's (which would print its usage and end
        // once started).
        if(arg == "--help" || arg == "-h")
        {
            std::println(stderr,
                         "usage: {} [the viewer's arguments]\n"
                         "Looks for updates, then starts the viewer ({}) on the screen or in VR,\n"
                         "with the arguments given (but --force-vr and --force-desktop: the\n"
                         "choice made), and waits for it: if it crashes, offers to send a crash\n"
                         "report. --setting NAME VALUE applies here too. The viewer's:\n"
                         "  {} --help",
                         viewer::branding::kLauncherExecutable, viewer::branding::kExecutable,
                         viewer::branding::kExecutable);
            return 0;
        }
        if(arg != "--force-vr" && arg != "--force-desktop")
        {
            arguments.push_back(arg);
        }
    }
    // The window, then the viewer, until the viewer's done: it comes back
    // when the viewer's Update is clicked, and after a crash, to ask about
    // sending a report (and then only to be closed: the viewer's started
    // again from a fresh launcher).
    std::optional<int64_t> crashedRun; // when the run that crashed started
    for(;;)
    {
        std::optional<viewer::LaunchChoice> choice;
        {
            // Read again each time: the viewer may have changed them.
            viewer::Settings settings(viewer::viewerSettings(), viewer::Settings::defaultFile());
            for(size_t i = 0; i + 2 < arguments.size(); i++)
            {
                if(arguments[i] == "--setting")
                {
                    if(const std::string wrong =
                           settings.override(arguments[i + 1], arguments[i + 2]);
                       !wrong.empty())
                    {
                        viewer::log::warn("--setting {}: {}", arguments[i + 1], wrong);
                    }
                    i += 2;
                }
            }
            choice = viewer::runLauncher(settings, arguments, crashedRun);
        }
        if(crashedRun)
        {
            return 1;
        }
        std::vector<std::string> viewerArguments = arguments;
        if(!choice)
        {
            // No window: the viewer, as it would start by itself.
            viewer::log::error("the launcher couldn't be shown; starting the viewer");
        }
        else if(*choice == viewer::LaunchChoice::Quit || *choice == viewer::LaunchChoice::Installing)
        {
            return 0;
        }
        else
        {
            viewerArguments.push_back(*choice == viewer::LaunchChoice::Vr ? "--force-vr"
                                                                          : "--force-desktop");
        }
        const int64_t started = std::chrono::duration_cast<std::chrono::seconds>(
                                    std::chrono::system_clock::now().time_since_epoch())
                                    .count();
        const std::optional<viewer::ProgramExit> exit = viewer::runAndWait(
            viewer::siblingProgram(viewer::branding::kExecutable), viewerArguments);
        if(!exit)
        {
            return 1;
        }
        switch(exit->how)
        {
        case viewer::ProgramExit::How::Exited:
            if(exit->code == viewer::kExitShowLauncher)
            {
                continue;
            }
            return exit->code;
        case viewer::ProgramExit::How::Stopped:
            viewer::log::info("the viewer was stopped ({})", exit->description);
            return 1;
        case viewer::ProgramExit::How::Crashed:
            viewer::log::error("the viewer crashed ({})", exit->description);
            // Its own report says more; without one, one saying this much.
            if(!viewer::crash::reportSince(started))
            {
                viewer::crash::writeNote(*exit, started);
            }
            if(!choice)
            {
                return 1; // no window to ask in: next time
            }
            crashedRun = started;
            continue;
        }
    }
}
