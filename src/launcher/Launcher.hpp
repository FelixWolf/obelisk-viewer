#pragma once

// The launcher: a small window (assets/ui/launcher.rml) that looks for an
// update as it opens and says what it found (one that's required, one
// that's available, or none), installs it when asked, and starts the viewer
// on the screen or in VR. Packaged builds' installer and shortcuts start it;
// the viewer starts it again for its own Update.
//
// An update is required when viewerconfig's config says the newest release
// is (docs/viewerconfig-api.md, latest_version), and it's newer than this
// one: the viewer isn't started until it's installed.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace viewer
{

class Settings;

enum class LaunchChoice
{
    Quit,       // the window was closed
    Desktop,    // the viewer, on the screen
    Vr,         // the viewer, in a headset
    Installing, // an update: Velopack starts the launcher again after
};

// Shows the window until something's chosen. `arguments` are the
// launcher's (to start it again with, after an update). Nothing if the
// window couldn't be shown.
//
// `crashedRun`: the viewer this launcher started crashed, and that run
// started then (seconds since 1970). Then all it shows is the question about
// that crash's report, and once it's answered it can only be closed (Quit),
// so the viewer's started again from a fresh launcher. A fresh launcher never
// asks about crashes: it would look as if it had just crashed. (Reports from
// before stay in the crash folder, the newest few.)
std::optional<LaunchChoice> runLauncher(const Settings& settings,
                                        const std::vector<std::string>& arguments,
                                        std::optional<int64_t> crashedRun = std::nullopt);

} // namespace viewer
