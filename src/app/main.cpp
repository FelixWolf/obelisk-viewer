#include "App.hpp"
#include "CrashHandler.hpp"
#include "CrashReport.hpp"
#include "Programs.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/core/Log.hpp"

#include <SDL3/SDL_main.h>

#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

int main(int argc, char** argv)
{
    // Packaged builds install and update through the launcher (src/launcher),
    // Velopack's main program: it runs Velopack's hooks, not the viewer.
    // A crash report from the run before keeps that run's log, before this
    // run's replaces it.
    viewer::crash::keepLog();
    viewer::crash::installHandler(viewer::logToFileWithoutConsole(viewer::branding::kExecutable));
    // The settings (settings.llsd) first: the command line's --setting
    // overrides them for this run.
    auto settings = std::make_unique<viewer::Settings>(viewer::viewerSettings(),
                                                       viewer::Settings::defaultFile());
    auto options = viewer::parseArguments({argv, static_cast<size_t>(argc)}, *settings);
    if(!options)
    {
        return 2;
    }
    options->arguments.assign(argv + 1, argv + argc);
    auto app = viewer::App::create(*options, std::move(settings));
    if(!app)
    {
        return 1;
    }
    const int status = app->run();
    const bool update = app->updateAsked();
    app.reset();
    // Anything after this (exit's static destructors, libraries unloading)
    // isn't ours.
    viewer::log::info("shutdown: done");
    if(!update)
    {
        return status;
    }
    // Update was clicked. The launcher that started us shows itself again
    // when we're gone...
    if(const char* watched = std::getenv(viewer::kWatchedVariable); watched && *watched)
    {
        return viewer::kExitShowLauncher;
    }
    // ...otherwise it's started, in our place. It's given our command line
    // but for the mode, which it asks for again.
    std::vector<std::string> arguments;
    for(const std::string& a : options->arguments)
    {
        if(a != "--force-vr" && a != "--force-desktop")
        {
            arguments.push_back(a);
        }
    }
    return viewer::startInPlace(viewer::siblingProgram(viewer::branding::kLauncherExecutable),
                                arguments)
               ? 0
               : 1;
}
