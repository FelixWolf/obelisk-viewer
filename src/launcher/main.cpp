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
#if defined(_WIN32)
    viewer::logToFileWithoutConsole(viewer::branding::kLauncherExecutable);
#endif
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
                         "choice made). --setting NAME VALUE applies here too. The viewer's:\n"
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
    std::optional<viewer::LaunchChoice> choice;
    {
        viewer::Settings settings(viewer::viewerSettings(), viewer::Settings::defaultFile());
        for(size_t i = 0; i + 2 < arguments.size(); i++)
        {
            if(arguments[i] == "--setting")
            {
                if(const std::string wrong = settings.override(arguments[i + 1], arguments[i + 2]);
                   !wrong.empty())
                {
                    viewer::log::warn("--setting {}: {}", arguments[i + 1], wrong);
                }
                i += 2;
            }
        }
        choice = viewer::runLauncher(settings, arguments);
    }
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
        arguments.push_back(*choice == viewer::LaunchChoice::Vr ? "--force-vr" : "--force-desktop");
    }
    return viewer::startInPlace(viewer::siblingProgram(viewer::branding::kExecutable), arguments)
               ? 0
               : 1;
}
