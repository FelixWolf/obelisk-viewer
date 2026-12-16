#include "ViewerSettings.hpp"

#include "Bindings.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/session/Session.hpp"

#include <cmath>
#include <format>

namespace viewer
{

namespace
{

#if defined(VIEWER_HAVE_MEDIA)
constexpr bool kHaveMedia = true;
#else
constexpr bool kHaveMedia = false;
#endif

} // namespace

namespace
{

// A key action's setting: its keys, checked as typed, and a note of what
// else has one of them.
SettingDefinition keySetting(const KeyActionInfo& info)
{
    const KeyAction action = info.action;
    return defineSetting(SettingKey<std::string>{info.setting}, std::string(info.keys),
                         {.page = "Keys",
                          .label = std::string(info.label),
                          .description = std::string(info.description),
                          .check =
                              [](std::string_view text)
                          {
                              std::string error;
                              return KeyBindings::parse(text, &error) ? std::string() : error;
                          },
                          .keys = true,
                          .note =
                              [action](const Settings& settings)
                          {
                              std::string also;
                              for(KeyAction other : KeyBindings::from(settings).sharing(action))
                              {
                                  also += std::format("{}{}", also.empty() ? "" : ", ",
                                                      keyAction(other).label);
                              }
                              return also.empty() ? std::string() : "Also: " + also;
                          }});
}

// A free controller input's setting.
SettingDefinition buttonSetting(SettingKey<std::string> key, std::string label,
                                std::string description, std::string section = {})
{
    return defineSetting(key, std::string("none"),
                         {.page = "VR",
                          .section = std::move(section),
                          .label = std::move(label),
                          .description = std::move(description),
                          .choices = buttonActionChoices()});
}

} // namespace

std::vector<SettingDefinition> viewerSettings()
{
    using namespace setting;
    std::vector<SettingDefinition> all{
        // --- Graphics ---------------------------------------------------------------
        defineSetting(kShadows, true,
                      {.page = "Graphics",
                       .section = "Lighting",
                       .label = "Sun and moon shadows",
                       .description = "Shadows cast by the sun or moon."}),
        defineSetting(kPbrTerrain, false,
                      {.page = "Graphics",
                       .label = "PBR terrain shader test",
                       .description = "Draw every region's terrain with built-in procedural "
                                      "PBR layers in place of its own textures or materials, "
                                      "to test the PBR terrain shader. Regions with PBR "
                                      "terrain draw as PBR without it.",
                       .hidden = true}),
        defineSetting(
            kAntialiasing, std::string("off"),
            {.page = "Graphics",
             .section = "Quality",
             .label = "Antialiasing",
             .description = "Smooth edges. FXAA blurs them after drawing, for "
                            "little GPU time, softening fine detail a little. "
                            "SMAA finds their shapes after drawing and blends "
                            "along them: sharper than FXAA, for a little more. "
                            "MSAA draws them with more samples a pixel: "
                            "sharper still, but it costs GPU time and memory, "
                            "most at a headset's resolution.",
             .choices = {{"off", "Off"}, {"fxaa", "FXAA"}, {"smaa", "SMAA"}, {"msaa", "MSAA"}}}),
        defineSetting(kAntialiasingStrength, std::string("medium"),
                      {.page = "Graphics",
                       .label = "Antialiasing strength",
                       .description = "FXAA and SMAA: how faint an edge they smooth and "
                                      "how far along it they look. MSAA: 2, 4 or 8 "
                                      "samples a pixel (fewer if the GPU can't).",
                       .choices = {{"low", "Low"}, {"medium", "Medium"}, {"high", "High"}}}),
        defineSetting(kAvatarPhysics, true,
                      {.page = "Graphics",
                       .section = "Avatars",
                       .label = "Avatar physics",
                       .description = "Bounce and sway the bodies of avatars that wear "
                                      "physics."}),
        defineSetting(kAvatarMaxComplexity, int32_t{350000},
                      {.page = "Graphics",
                       .label = "Maximum complexity",
                       .description = "Avatars more complex than this (what they wear "
                                      "costs to draw) are shown as jelly dolls: a body "
                                      "in one flat color, wearing nothing. 0: no limit. "
                                      "Someone can be shown whole, or always as a jelly "
                                      "doll, from the People tab.",
                       .minimum = 0,
                       .maximum = 2000000,
                       .step = 25000}),
        defineSetting(kAvatarMaxFull, int32_t{16},
                      {.page = "Graphics",
                       .label = "Avatars drawn whole",
                       .description = "How many avatars in view, nearest first, are drawn "
                                      "whole; those farther are impostors: a picture of "
                                      "each, taken now and then, on a card. 0: all whole. "
                                      "In a headset, avatars within a few meters are always "
                                      "drawn whole (a card looks flat up close).",
                       .minimum = 0,
                       .maximum = 64,
                       .step = 1}),
        defineSetting(kAvatarComplexityMode, std::string("everyone"),
                      {.page = "Graphics",
                       .label = "Complexity limit for",
                       .description = "Whom the limit applies to: everyone; everyone "
                                      "but friends (always shown whole); or show only "
                                      "friends, and everyone else as jelly dolls.",
                       .choices = {{"everyone", "Everyone"},
                                   {"friends", "All but friends"},
                                   {"only_friends", "Show only friends"}}}),
        defineSetting(kOcclusion, true,
                      {.page = "Graphics",
                       .section = "Performance",
                       .label = "Occlusion culling",
                       .description = "Skip drawing what's hidden behind walls and hills."}),
        defineSetting(kTextureMemory, int32_t{2048},
                      {.page = "Graphics",
                       .label = "Texture memory",
                       .description = "GPU memory textures may use before the farthest are "
                                      "made smaller.",
                       .minimum = 256,
                       .maximum = 16384,
                       .step = 256,
                       .unit = "MiB"}),
        defineSetting(kVsync, true,
                      {.page = "Graphics",
                       .label = "Vertical sync",
                       .description = "Show frames in step with the display, no faster than "
                                      "it refreshes.",
                       .restart = true}),

        // --- Sound ------------------------------------------------------------------
        defineSetting(kMasterVolume, int32_t{100},
                      {.page = "Sound",
                       .section = "Volume",
                       .label = "Master",
                       .description = "Everything the viewer plays.",
                       .minimum = 0,
                       .maximum = 100,
                       .step = 5,
                       .unit = "%"}),
        defineSetting(kSoundVolume, int32_t{100},
                      {.page = "Sound",
                       .label = "Sounds",
                       .description = "Objects' sounds, footsteps and wind.",
                       .minimum = 0,
                       .maximum = 100,
                       .step = 5,
                       .unit = "%"}),
        defineSetting(kUiVolume, int32_t{50},
                      {.page = "Sound",
                       .label = "Interface",
                       .description =
                           "The interface's own sounds: menus, alerts, L$, teleports (each below).",
                       .minimum = 0,
                       .maximum = 100,
                       .step = 5,
                       .unit = "%"}),
        defineSetting(kMusicVolume, int32_t{50},
                      {.page = "Sound",
                       .label = "Music",
                       .description = "Parcels' music streams (also set on the Media tab).",
                       .minimum = 0,
                       .maximum = 100,
                       .step = 5,
                       .unit = "%"}),
        defineSetting(kMusicAutoPlay, true,
                      {.page = "Sound",
                       .section = "Music",
                       .label = "Play parcel music by itself",
                       .description = "Start a parcel's music on arriving (off: it waits for "
                                      "Play on the Media tab)."}),

        // Shown where there's a media host (VIEWER_HAVE_MEDIA).
        defineSetting(kMediaPlay, std::string("whitelist"),
                      {.page = "Sound",
                       .section = "Media",
                       .label = "Media on prims",
                       .description = "Which web pages and videos on objects play by "
                                      "themselves, where their owners ask it. Whitelist: those "
                                      "on sites we list; others wait for a click. Any site "
                                      "that plays sees your IP address.",
                       .choices = {{"always", "Always"},
                                   {"whitelist", "Whitelist"},
                                   {"click", "Click to Play"},
                                   {"disable", "Disable"}},
                       .hidden = !kHaveMedia}),
        defineSetting(kMediaVolume, int32_t{100},
                      {.page = "Sound",
                       .label = "Media volume",
                       .description = "Media on prims, quieter with distance.",
                       .minimum = 0,
                       .maximum = 100,
                       .step = 5,
                       .unit = "%",
                       .hidden = !kHaveMedia}),
        defineSetting(kUiSoundMenus, true,
                      {.page = "Sound",
                       .section = "Interface sounds",
                       .label = "Menus and pages",
                       .description = "The radial menu, pages opening and closing, clicks."}),
        defineSetting(kUiSoundAlerts, true,
                      {.page = "Sound",
                       .label = "Alerts",
                       .description = "A script's dialog, an offer (a teleport, friendship, "
                                      "inventory), the region telling you something or "
                                      "about to restart."}),
        defineSetting(kUiSoundChats, true,
                      {.page = "Sound",
                       .label = "Conversations",
                       .description = "Someone starting a conversation with you, or your "
                                      "starting one."}),
        defineSetting(kUiSoundMentions, true,
                      {.page = "Sound",
                       .label = "Your name said",
                       .description = "Someone nearby or in a group chat saying your name "
                                      "(first name, username or display name)."}),
        defineSetting(
            kUiSoundMoney, true,
            {.page = "Sound", .label = "L$ changes", .description = "L$ coming in or going out."}),
        defineSetting(
            kUiSoundTeleports, true,
            {.page = "Sound", .label = "Teleports", .description = "A teleport starting."}),
        defineSetting(kUiSoundShutter, true,
                      {.page = "Sound",
                       .label = "Camera shutter",
                       .description = "The snapshot camera taking a photo (only you hear it)."}),

        // --- Voice ------------------------------------------------------------------
        defineSetting(kVoice, true,
                      {.page = "Voice",
                       .section = "Hearing",
                       .label = "Voice chat",
                       .description = "Hear people speaking nearby. Your microphone stays closed "
                                      "until you turn it on."}),
        defineSetting(kVoiceVolume, int32_t{100},
                      {.page = "Voice",
                       .label = "Volume",
                       .description = "How loud people's voices are.",
                       .minimum = 0,
                       .maximum = 200,
                       .step = 10,
                       .unit = "%"}),
        defineSetting(kVoiceEar, std::string("camera"),
                      {.page = "Voice",
                       .label = "Hear from",
                       .description = "Where you listen from.",
                       .choices = {{"camera", "Camera"}, {"avatar", "Avatar"}}}),
        defineSetting(kMicrophone, std::string(),
                      {.page = "Voice",
                       .section = "Speaking",
                       .label = "Microphone",
                       .description = "What others hear you through.",
                       .maxLength = 256,
                       .listed = true}),
        defineSetting(kPushToTalk, false,
                      {.page = "Voice",
                       .label = "Push to talk",
                       .description = "The microphone is on while V is held (off: V turns it on "
                                      "and off)."}),
        defineSetting(kVoiceEcho, true,
                      {.page = "Voice",
                       .label = "Cancel echo",
                       .description = "Take what your speakers play out of the microphone's "
                                      "sound. Not needed with headphones."}),
        defineSetting(kVoiceNoise, true,
                      {.page = "Voice",
                       .label = "Suppress noise",
                       .description = "Take background noise out of the microphone's sound."}),
        defineSetting(kVoiceLevel, true,
                      {.page = "Voice",
                       .label = "Even the level",
                       .description = "Make your voice about as loud however you speak."}),
        defineSetting(kVoiceIndicators, true,
                      {.page = "Voice",
                       .section = "Indicators",
                       .label = "Show who's in voice",
                       .description = "A dot over the name tags of people in voice, with bars "
                                      "while they speak."}),
        defineSetting(kMicIndicator, true,
                      {.page = "Voice",
                       .label = "Show when the microphone is on",
                       .description = "At the bottom of the view, with how loud you are."}),

        // --- World ------------------------------------------------------------------
        defineSetting(kStart, std::string("last"),
                      {.page = "World",
                       .section = "Logging in",
                       .label = "Start at",
                       .description = "Where logging in takes you.",
                       .choices = {{"last", "Last location"}, {"home", "Home"}}}),
        defineSetting(kSkyAsset, Uuid(),
                      {.page = "World",
                       .section = "Environment",
                       .label = "Fixed sky",
                       .description = "A sky settings asset's id, to see everywhere instead of "
                                      "the region's sky (empty: the region's).",
                       .allowNull = true}),

        // --- Network ----------------------------------------------------------------
        defineSetting(kBandwidth, static_cast<int32_t>(std::lround(session::kDefaultBandwidthKbps)),
                      {.page = "Network",
                       .label = "Bandwidth",
                       .description = "How much regions may send us a second.",
                       .minimum = 100,
                       .maximum = 10000,
                       .step = 100,
                       .unit = "kbps"}),
        defineSetting(kCacheLimit, int32_t{20},
                      {.page = "Network",
                       .label = "Disk cache limit",
                       .description = "Disk space downloaded textures, meshes and so on may take, "
                                      "for all running viewers together, before those unused "
                                      "longest are removed (0: no limit).",
                       .minimum = 0,
                       .maximum = 1024,
                       .step = 5,
                       .unit = "GiB"}),
        defineSetting(kViewerConfig, std::string("https://viewerconfig.coyoteware.com/api/v1/"),
                      {.page = "Network",
                       .label = "Viewer news and status service",
                       .description =
                           "Its .../api/v1/ address, or \"off\" to use only what's saved on "
                           "disk. Updates come from it too, so only use one you trust.",
                       .maxLength = 512,
                       .check = [](std::string_view s) -> std::string
                       {
                           if(s == "off" || s.starts_with("https://") || s.starts_with("http://"))
                           {
                               return {};
                           }
                           return "Must be an http(s):// address, or off.";
                       },
                       .restart = true}),

        defineSetting(kAutoUpdate, true,
                      {.page = "Network",
                       .label = "Look for updates",
                       .description = "Say when there's a new version of the viewer, to install "
                                      "from the launcher. Installed copies only (the launcher "
                                      "always looks).",
                       .restart = true}),

        defineSetting(kOsc, false,
                      {.page = "Network",
                       .section = "OSC",
                       .label = "OSC",
                       .description = "Let programs on this computer (only 127.0.0.1) move "
                                      "your avatar, turn your microphone on and off, and "
                                      "chat, with Open Sound Control in VRChat's /input and "
                                      "/chatbox addresses."}),
        defineSetting(kOscListenPort, int32_t{9000},
                      {.page = "Network",
                       .label = "OSC listen port",
                       .description = "The port OSC messages are received on.",
                       .minimum = 1,
                       .maximum = 65535,
                       .step = 1}),
        defineSetting(kOscSendPort, int32_t{9001},
                      {.page = "Network",
                       .label = "OSC send port",
                       .description = "The port OSC messages are sent to.",
                       .minimum = 1,
                       .maximum = 65535,
                       .step = 1}),
        defineSetting(kOscChatbox, std::string("nearby"),
                      {.page = "Network",
                       .label = "OSC chatbox",
                       .description = "What a program's chatbox text does. VRChat shows it "
                                      "over your head; here it's said in nearby chat, where "
                                      "everyone around reads it, so at most one line every "
                                      "2 seconds, and a line said in the last minute isn't "
                                      "said again. \"/5 text\" says it on channel 5, for "
                                      "scripts.",
                       .choices = {{"nearby", "Nearby chat"}, {"off", "Ignore"}}}),
        defineSetting(kOscLidUpper, 30.0,
                      {.page = "Network",
                       .label = "Eye tracking: upper eyelids",
                       .description = "How far a mesh head's upper eyelids turn down to shut "
                                      "(its Bento eyelid bones), with eyes closed by eye "
                                      "tracking. Heads differ: set it so yours shut.",
                       .minimum = 0.0,
                       .maximum = 90.0,
                       .step = 1.0,
                       .unit = "deg",
                       .decimals = 0}),
        defineSetting(kOscLidLower, 10.0,
                      {.page = "Network",
                       .label = "Eye tracking: lower eyelids",
                       .description = "How far its lower eyelids turn up to meet them.",
                       .minimum = 0.0,
                       .maximum = 90.0,
                       .step = 1.0,
                       .unit = "deg",
                       .decimals = 0}),

        // --- VR ---------------------------------------------------------------------
        defineSetting(kVrTurning, std::string("snap"),
                      {.page = "VR",
                       .section = "Turning",
                       .label = "Turning",
                       .description = "How the right stick turns you: in steps, one a flick "
                                      "(more comfortable for most), or smoothly while it's "
                                      "held.",
                       .choices = {{"snap", "Snap"}, {"smooth", "Smooth"}}}),
        defineSetting(kVrSnapAngle, int32_t{30},
                      {.page = "VR",
                       .label = "Snap angle",
                       .description = "How far each flick of the stick turns, with snap turning.",
                       .minimum = 5,
                       .maximum = 180,
                       .step = 5,
                       .unit = "deg"}),
        defineSetting(kVrTurnSpeed, int32_t{90},
                      {.page = "VR",
                       .label = "Smooth turn speed",
                       .description = "How fast the stick turns pushed all the way, with smooth "
                                      "turning.",
                       .minimum = 15,
                       .maximum = 360,
                       .step = 15,
                       .unit = "deg/s"}),
        defineSetting(
            kVrArms, std::string("tracked"),
            {.page = "VR",
             .section = "Controllers",
             .label = "Arms",
             .description = "Whether your avatar's arms follow the controllers, or "
                            "move as its animations have them (for a four-legged "
                            "avatar, say). Then the controllers are shown where "
                            "they are, and point from there.",
             .choices = {{"tracked", "Follow the controllers"}, {"animated", "As animated"}}}),
        defineSetting(kVrFingers, true,
                      {.page = "VR",
                       .label = "Fingers",
                       .description = "Your avatar's fingers follow yours, with controllers "
                                      "that feel them. With others, the grip closes the hand "
                                      "and the trigger the index finger. Only you see it. Off, "
                                      "they're as your animations have them."}),
        defineSetting(kVrSteps, true,
                      {.page = "VR",
                       .label = "Body follows",
                       .description = "Playing standing, your head can lean and walk about "
                                      "the room without your avatar; once it's gone too far, "
                                      "your avatar takes a step or two to be under it again "
                                      "(only you see it step: where others see you stays). "
                                      "Off, walking about the room doesn't move you (past a "
                                      "lean)."}),
        defineSetting(kVrHandedness, std::string("right"),
                      {.page = "VR",
                       .label = "Main hand",
                       .description = "The hand that points, turns and opens the menus; the "
                                      "other walks and has the microphone.",
                       .choices = {{"right", "Right"}, {"left", "Left"}}}),
        buttonSetting(kVrButtonA, "A button", "What the right controller's A button does."),
        buttonSetting(kVrButtonX, "X button", "What the left controller's X button does."),
        buttonSetting(kVrOffStickClick, "Other hand's stick click",
                      "What clicking the stick of the hand that walks does."),
        buttonSetting(kVrOffGrip, "Other hand's grip",
                      "What squeezing the grip of the hand that walks does."),
        defineSetting(kVrVignette, std::string("light"),
                      {.page = "VR",
                       .section = "Comfort",
                       .label = "Vignette",
                       .description = "Darkens the edges of your view while the stick moves or "
                                      "turns you (or something you ride does), as movement at "
                                      "the edges of sight is what makes most people feel sick. "
                                      "Strong leaves less to see round the middle.",
                       .choices = {{"off", "Off"}, {"light", "Light"}, {"strong", "Strong"}}}),
        defineSetting(kVrPosition, std::string("standing"),
                      {.page = "VR",
                       .label = "Play position",
                       .description = "Whether you play standing or sitting down. Your "
                                      "movements are scaled by your avatar's height over "
                                      "yours: standing, yours is measured as you go; sitting, "
                                      "it can't be, so it's your eye height below (unscaled "
                                      "until you set it).",
                       .choices = {{"standing", "Standing"}, {"seated", "Seated"}}}),
        defineSetting(kVrEyeHeight, 0.0,
                      {.page = "VR",
                       .label = "Eye height",
                       .description = "How high your eyes are standing up straight. 0: "
                                      "measured as you play standing. To measure it, stand "
                                      "up straight and choose VR, Measure height on the "
                                      "radial menu.",
                       .minimum = 0.0,
                       .maximum = 2.5,
                       .step = 0.01,
                       .unit = "m",
                       .decimals = 2}),
        defineSetting(kVrOverscan, 10.0,
                      {.page = "VR",
                       .section = "Display",
                       .label = "Overscan",
                       .description = "How much wider than the headset's view each eye is "
                                      "drawn, a side, so turning quickly shows no edges.",
                       .minimum = 0.0,
                       .maximum = 50.0,
                       .step = 1.0,
                       .unit = "%",
                       .decimals = 0,
                       .restart = true}),
        defineSetting(kVrMenuSize, int32_t{50},
                      {.page = "VR",
                       .section = "Radial menu",
                       .label = "Size",
                       .description = "How big the radial menu is drawn: 100% is about 32 cm "
                                      "across.",
                       .minimum = 20,
                       .maximum = 150,
                       .step = 5,
                       .unit = "%"}),
        defineSetting(kVrPointerSmoothing, std::string("smooth"),
                      {.page = "VR",
                       .section = "Pointers",
                       .label = "Smoothing",
                       .description = "Steadies the controllers' rays: held nearly still, the "
                                      "shake of a hand is smoothed out; swung, they follow at "
                                      "once. Unsmoothed, they follow the controllers exactly.",
                       .choices = {{"smooth", "Smoothed"}, {"off", "Unsmoothed"}}}),
        defineSetting(kVrPointerSteadiness, int32_t{50},
                      {.page = "VR",
                       .label = "Steadiness",
                       .description = "How hard a smoothed ray is steadied while held still: "
                                      "higher is steadier, but slower to settle on a small "
                                      "move.",
                       .minimum = 0,
                       .maximum = 100,
                       .step = 5,
                       .unit = "%"}),
        defineSetting(kVrViewOffsetX, 0.0,
                      {.page = "VR",
                       .section = "Head offset",
                       .label = "Forward (X)",
                       .description = "Moves the headset's view forward of the avatar's eyes "
                                      "(back, below 0). Only where you see from: your avatar's "
                                      "head stays where it is.",
                       .minimum = -0.5,
                       .maximum = 0.5,
                       .step = 0.01,
                       .unit = "m",
                       .decimals = 2}),
        defineSetting(kVrViewOffsetY, 0.0,
                      {.page = "VR",
                       .label = "Left (Y)",
                       .description = "Moves the headset's view to the avatar's left (right, "
                                      "below 0).",
                       .minimum = -0.5,
                       .maximum = 0.5,
                       .step = 0.01,
                       .unit = "m",
                       .decimals = 2}),
        defineSetting(kVrViewOffsetZ, 0.0,
                      {.page = "VR",
                       .label = "Up (Z)",
                       .description = "Moves the headset's view up from the avatar's eyes "
                                      "(down, below 0).",
                       .minimum = -0.5,
                       .maximum = 0.5,
                       .step = 0.01,
                       .unit = "m",
                       .decimals = 2}),
        defineSetting(kVrLookDownShift, 0.12,
                      {.page = "VR",
                       .label = "Look-down shift",
                       .description = "How far the head (and the view) goes forward of the "
                                      "body as you look down, the spine bending after it: "
                                      "down past your chest, not into it. All of it looking "
                                      "straight down.",
                       .minimum = 0.0,
                       .maximum = 0.4,
                       .step = 0.01,
                       .unit = "m",
                       .decimals = 2}),
        defineSetting(
            kVrHudDefault, std::string("always"),
            {.page = "VR",
             .section = "HUDs",
             .label = "New HUDs",
             .description = "Where HUDs go until you place them by their title bars "
                            "(with the main menu open): in front of you, with the "
                            "main menu (only while it's open), or hidden.",
             .choices = {{"always", "In front"}, {"menu", "With the menu"}, {"never", "Hidden"}}}),
        defineSetting(kVrHudScreenWidth, int32_t{1920},
                      {.page = "VR",
                       .label = "Screen width",
                       .description = "HUDs are laid out as on a monitor this many pixels "
                                      "wide, and cut off at its edges.",
                       .minimum = 640,
                       .maximum = 7680,
                       .step = 16,
                       .unit = "px"}),
        defineSetting(kVrHudScreenHeight, int32_t{1080},
                      {.page = "VR",
                       .label = "Screen height",
                       .description = "And this many tall.",
                       .minimum = 480,
                       .maximum = 4320,
                       .step = 16,
                       .unit = "px"}),
        defineSetting(kVrHudDistance, 1.2,
                      {.page = "VR",
                       .label = "Distance",
                       .description = "How far in front of you the HUDs are.",
                       .minimum = 0.3,
                       .maximum = 5.0,
                       .step = 0.05,
                       .unit = "m",
                       .decimals = 2}),
        defineSetting(kVrHudSize, 0.6,
                      {.page = "VR",
                       .label = "Height",
                       .description = "How tall the HUDs' screen is (as wide as its width "
                                      "and height say).",
                       .minimum = 0.1,
                       .maximum = 4.0,
                       .step = 0.05,
                       .unit = "m",
                       .decimals = 2}),
        defineSetting(kVrHudMenuFold, 0.0,
                      {.page = "VR",
                       .label = "Menu sides fold in",
                       .description = "How far HUDs snapped to the main menu's left and right "
                                      "sides are turned in toward you, so a wide menu's sides "
                                      "are easier to reach.",
                       .minimum = 0.0,
                       .maximum = 90.0,
                       .step = 5.0,
                       .unit = "deg",
                       .decimals = 0}),

        // --- Interface --------------------------------------------------------------
        defineSetting(kTheme, std::string("default"),
                      {.page = "Interface",
                       .label = "Theme",
                       .description = "The colours of the menus and pages.",
                       .choices = {{"default", "Default"},
                                   {"vintage", "Vintage"},
                                   {"retro", "Retro"},
                                   {"silver", "Silver"},
                                   {"flat", "Flat"}},
                       .themed = true}),
        defineSetting(kMinimap, false,
                      {.page = "Interface",
                       .section = "Minimap",
                       .label = "Minimap",
                       .description = "A round map of what's around you, the way you face up, "
                                      "with those around as dots: in the window's top left, "
                                      "and in VR on the wrist of the hand that walks."}),
        defineSetting(kMinimapRange, int32_t{256},
                      {.page = "Interface",
                       .label = "Minimap range",
                       .description = "How far across it shows.",
                       .minimum = 64,
                       .maximum = 1024,
                       .step = 64,
                       .unit = "m"}),
        defineSetting(kSelectDistance, 8.0,
                      {.page = "Interface",
                       .label = "Selection distance",
                       .description = "How far from your avatar things can be pointed at, "
                                      "clicked or opened in the pie menu. Further off only "
                                      "people can be (what they wear counts as them).",
                       .minimum = 1.0,
                       .maximum = 256.0,
                       .step = 1.0,
                       .unit = "m",
                       .decimals = 0}),
        defineSetting(kGrabDistance, 5.0,
                      {.page = "Interface",
                       .label = "Pick-up distance",
                       .description = "How far from your avatar physical objects can be "
                                      "picked up with the trigger (or the left button), and "
                                      "held at most. Never further than the selection distance.",
                       .minimum = 0.5,
                       .maximum = 64.0,
                       .step = 0.5,
                       .unit = "m",
                       .decimals = 1}),

        // --- Camera (the snapshot camera: SnapshotCamera) ---------------------------
        defineSetting(kCameraResolution, std::string("1080"),
                      {.page = "Camera",
                       .section = "Pictures",
                       .label = "Resolution",
                       .description = "How many lines the camera's pictures have, 16:9 (its "
                                      "long side in portrait). Bigger costs more to draw, "
                                      "every frame the camera draws.",
                       .choices = {{"720", "720p"},
                                   {"1080", "1080p"},
                                   {"1440", "1440p"},
                                   {"2160", "2160p (4K)"},
                                   {"4320", "4320p (8K)"}}}),
        defineSetting(kCameraOrientation, std::string("landscape"),
                      {.page = "Camera",
                       .label = "Orientation",
                       .description = "Pictures wider than tall, or taller than wide.",
                       .choices = {{"landscape", "Horizontal"}, {"portrait", "Vertical"}}}),
        defineSetting(kCameraRate, std::string("15"),
                      {.page = "Camera",
                       .label = "Update rate",
                       .description = "How many times a second the camera's view is drawn "
                                      "(its viewfinder, and the window when it's the camera's). "
                                      "A photo is always drawn when it's taken.",
                       .choices = {{"1", "1 FPS"},
                                   {"5", "5 FPS"},
                                   {"10", "10 FPS"},
                                   {"15", "15 FPS"},
                                   {"20", "20 FPS"},
                                   {"25", "25 FPS"},
                                   {"30", "30 FPS"}}}),
        defineSetting(kCameraFov, 60.0,
                      {.page = "Camera",
                       .label = "Field of view",
                       .description = "How much the camera sees across its short side: less "
                                      "zooms in.",
                       .minimum = 10.0,
                       .maximum = 120.0,
                       .step = 5.0,
                       .unit = "°",
                       .decimals = 0}),
        defineSetting(kCameraTimer, std::string("0"),
                      {.page = "Camera",
                       .label = "Timer",
                       .description = "How long after the shutter's pressed the photo is "
                                      "taken (time to get in the picture).",
                       .choices = {{"0", "Off"},
                                   {"3", "3 seconds"},
                                   {"5", "5 seconds"},
                                   {"10", "10 seconds"},
                                   {"20", "20 seconds"}}}),
        defineSetting(kCameraPlacement, std::string("world"),
                      {.page = "Camera",
                       .section = "Where it is",
                       .label = "Placement",
                       .description = "In the world: it stays where it's put. On your avatar: "
                                      "it moves and turns with you. Either way it's taken out in "
                                      "front of you, and moved by grabbing its top (its title "
                                      "and viewfinder) or its back.",
                       .choices = {{"world", "In the world"}, {"avatar", "On your avatar"}}}),
        defineSetting(kCameraFolder, std::string(),
                      {.page = "Camera",
                       .section = "Saving",
                       .label = "Photo folder",
                       .description = std::format("Where saved photos go (empty: {} in your "
                                                  "Pictures folder).",
                                                  branding::kName),
                       .maxLength = 1000}),

        // --- RLV -------------------------------------------------------------------
        defineSetting(kRlv, false,
                      {.page = "RLV",
                       .label = "RLV",
                       .description =
                           "Let scripts in what you wear restrict and control you "
                           "(RestrainedLove): chat, instant messages, teleports, sitting, "
                           "touching, names, what you wear (and your #RLV folder), and on the "
                           "desktop the camera. Off, their commands show in chat as text. "
                           "Objects you already wear send theirs when you next log in."}),
        defineSetting(kRlvBlacklist, std::string(),
                      {.page = "RLV",
                       .label = "Commands not obeyed",
                       .description = "RLV commands to ignore, comma separated (sendim, "
                                      "recvim, ...). Scripts are told they were obeyed.",
                       .maxLength = 1000}),

        // --- Developer --------------------------------------------------------------
        defineSetting(kDeveloper, false,
                      {.page = "Developer",
                       .label = "Developer windows",
                       .description = "Statistics, the texture browser, teleport and "
                                      "environment windows."}),

        // --- Hidden: set in the file, or for a run with --setting ---------------------
        defineSetting(kCacheDirectory, std::string(),
                      {.page = "Paths",
                       .label = "Cache folder",
                       .description = "Where downloaded assets are kept (empty: the platform's "
                                      "cache folder).",
                       .restart = true,
                       .hidden = true}),
        defineSetting(kUiDirectory, std::string(),
                      {.page = "Paths",
                       .label = "Interface documents",
                       .description = "The folder the interface's pages are read from (empty: "
                                      "assets/ui beside the program; the source's, to edit them "
                                      "while running).",
                       .restart = true,
                       .hidden = true}),
        defineSetting(kHomeScene, std::string(),
                      {.page = "Paths",
                       .label = "Lobby scene",
                       .description = "The lobby's scene file (empty: the viewerconfig "
                                      "service's, or assets/home.scene beside the program).",
                       .restart = true,
                       .hidden = true}),
        defineSetting(kFirstPerson, false,
                      {.page = "World",
                       .label = "Start in first person",
                       .description = "Go first person once in the world.",
                       .restart = true,
                       .hidden = true}),
        defineSetting(kDayTime, -1.0,
                      {.page = "World",
                       .label = "Fixed time of day",
                       .description = "0 to 1 through the day cycle (0.5 is midday in most); -1: "
                                      "the region's time.",
                       .minimum = -1.0,
                       .maximum = 1.0,
                       .step = 0.05,
                       .decimals = 2,
                       .hidden = true}),
        defineSetting(kAvatarMaxArea, 1000.0,
                      {.page = "Graphics",
                       .label = "Attachment surface area limit",
                       .description = "Avatars whose attachments' surface adds up to more "
                                      "than this are jelly dolls too (0: no limit), while "
                                      "there's a complexity limit.",
                       .minimum = 0.0,
                       .maximum = 100000.0,
                       .step = 100.0,
                       .unit = "m²",
                       .decimals = 0,
                       .hidden = true}),
        defineSetting(kImpostorVrDistance, 8.0,
                      {.page = "Graphics",
                       .label = "Impostors' least distance in a headset",
                       .description = "In a headset, avatars nearer than this are never "
                                      "impostors.",
                       .minimum = 0.0,
                       .maximum = 64.0,
                       .step = 1.0,
                       .unit = "m",
                       .decimals = 0,
                       .hidden = true}),
        defineSetting(kTestScene, false,
                      {.page = "Developer",
                       .label = "Material test scene",
                       .description = "Show the material test scene.",
                       .hidden = true}),
        defineSetting(kMediaSandbox, true,
                      {.page = "Developer",
                       .label = "Media sandbox",
                       .description = "Run media pages in Chromium's sandbox. Off only where "
                                      "it can't run (the media host then fails to start).",
                       .restart = true,
                       .hidden = true}),
    };
    // --- Keys -------------------------------------------------------------------
    for(const KeyActionInfo& info : keyActions())
    {
        all.push_back(keySetting(info));
    }
    return all;
}

} // namespace viewer
