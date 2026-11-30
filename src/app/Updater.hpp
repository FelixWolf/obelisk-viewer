#pragma once

// Updates of packaged builds (./dist.sh), by Velopack from viewerconfig's
// feed (docs/viewerconfig-api.md, Updates).
//
// The launcher (src/launcher) looks once as it starts, and downloads and
// installs one when asked: installing ends it, puts the update in place, and
// starts the launcher again. The viewer only looks (at the start, and every
// so often after) and says there's one: updating is the launcher's.
//
// Velopack's own HTTP source sends an id of the installation, so it's given
// one that uses our HttpClient, which sends nothing but the User-Agent.
// Velopack checks what's downloaded against the feed's size and SHA-256.

#include "viewer/net/HttpClient.hpp"

#include <memory>
#include <string>
#include <vector>

namespace viewer
{

// The feed's folder under viewerconfig's address, for a package id; empty if
// updates mustn't come from that address: what comes is run, so only from
// https, or this computer (to test).
std::string updateFolder(std::string_view baseUrl, std::string_view packageId);

// Another program from this one's folder (the viewer, the launcher, the media
// host) is running (Windows; elsewhere always false). An update can't be put
// in place then: on Windows, Velopack ends every one of them. (On Linux it
// replaces the AppImage's file, which those running keep.)
bool otherProgramsRunning();

class Updater
{
public:
    struct Options
    {
        std::string baseUrl; // viewerconfig's ".../api/v1/"
        std::string userAgent;
        std::vector<std::string> restartArguments; // the launcher's, when installed
        // Look again every 6 hours (15 minutes after a failure), not just once.
        bool keepLooking = false;
    };
    struct Status
    {
        enum class Stage
        {
            Looking,  // not known yet
            UpToDate,
            Failed,   // couldn't look, or download: lookAgain()
            Available, // `version` is newer: download()
            Downloading,
            Ready, // downloaded: install()
        };
        Stage stage = Stage::Looking;
        std::string version; // the newer one
        int progress = 0;    // percent
    };

    // Null if this build doesn't update itself: not packaged, not installed
    // (run from a build folder), or no address it may come from.
    static std::unique_ptr<Updater> create(net::HttpClient& http, Options options);
    virtual ~Updater() = default;

    virtual Status status() const = 0;
    virtual void lookAgain() = 0;
    // The one Available: Downloading, then Ready (or Failed).
    virtual void download() = 0;
    // The one Ready: put in place once we've exited, and the launcher
    // started again; the caller then exits. False (said in the log) if it
    // can't be, as while another of our programs runs (Windows).
    virtual bool install() = 0;
};

} // namespace viewer
