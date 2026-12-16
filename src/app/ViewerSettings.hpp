#pragma once

// The viewer's settings: their keys, and their definitions (in the order
// the Settings tab shows them, page by page; hidden ones aren't shown,
// only set in the file or with --setting NAME VALUE). To add one: a key
// here, its definition in ViewerSettings.cpp, and where the app reads it
// (App::create for those read at the start, App::applySettings for those
// that apply at once). A theme: its block in assets/ui/themes.rcss, and a
// choice of kTheme's.

#include "Settings.hpp"

#include <vector>

namespace viewer::setting
{

// Graphics.
inline constexpr SettingKey<bool> kShadows{"graphics.shadows"};
inline constexpr SettingKey<bool> kAvatarPhysics{"graphics.avatar_physics"};
// Avatars over this complexity are jelly dolls (0: no limit).
inline constexpr SettingKey<int32_t> kAvatarMaxComplexity{"graphics.avatar_max_complexity"};
inline constexpr SettingKey<std::string> kAvatarComplexityMode{
    "graphics.avatar_complexity_mode"}; // "everyone", "friends", "only_friends"
// Avatars drawn whole (nearest first); the rest are impostors (0: all whole).
inline constexpr SettingKey<int32_t> kAvatarMaxFull{"graphics.avatar_max_full"};
inline constexpr SettingKey<bool> kOcclusion{"graphics.occlusion"};
inline constexpr SettingKey<bool> kPbrTerrain{"graphics.pbr_terrain"};
inline constexpr SettingKey<int32_t> kTextureMemory{"graphics.texture_memory"}; // MiB
inline constexpr SettingKey<std::string> kAntialiasing{
    "graphics.antialiasing"}; // "off", "fxaa", "smaa", "msaa"
inline constexpr SettingKey<std::string> kAntialiasingStrength{
    "graphics.antialiasing_strength"}; // "low", "medium", "high"
inline constexpr SettingKey<bool> kVsync{"graphics.vsync"};
// Sound.
inline constexpr SettingKey<int32_t> kMasterVolume{"audio.master_volume"}; // percent
inline constexpr SettingKey<int32_t> kSoundVolume{"audio.sound_volume"};
inline constexpr SettingKey<int32_t> kMusicVolume{"audio.music_volume"};
inline constexpr SettingKey<int32_t> kUiVolume{"audio.ui_volume"}; // percent
inline constexpr SettingKey<bool> kMusicAutoPlay{"audio.music_autoplay"};
// Interface sounds, by what they're for (SoundManager::UiSound).
inline constexpr SettingKey<bool> kUiSoundMenus{"audio.ui_menus"}; // menus, pages, clicks
inline constexpr SettingKey<bool> kUiSoundAlerts{
    "audio.ui_alerts"};                                            // dialogs, offers, the region's
inline constexpr SettingKey<bool> kUiSoundChats{"audio.ui_chats"}; // conversations
inline constexpr SettingKey<bool> kUiSoundMentions{"audio.ui_mentions"}; // our name said
inline constexpr SettingKey<bool> kUiSoundMoney{"audio.ui_money"};       // L$ come or gone
inline constexpr SettingKey<bool> kUiSoundTeleports{"audio.ui_teleports"};
inline constexpr SettingKey<bool> kUiSoundShutter{"audio.ui_shutter"}; // the camera's
// Media on prims.
inline constexpr SettingKey<std::string> kMediaPlay{
    "media.play"}; // "always", "whitelist", "click", "disable"
inline constexpr SettingKey<int32_t> kMediaVolume{"audio.media_volume"}; // percent
// Voice.
inline constexpr SettingKey<bool> kVoice{"voice.enabled"};
inline constexpr SettingKey<int32_t> kVoiceVolume{"voice.volume"};     // percent
inline constexpr SettingKey<std::string> kVoiceEar{"voice.hear_from"}; // "camera", "avatar"
inline constexpr SettingKey<bool> kVoiceIndicators{"voice.indicators"};
inline constexpr SettingKey<bool> kMicIndicator{"voice.mic_indicator"};
inline constexpr SettingKey<bool> kPushToTalk{"voice.push_to_talk"};
inline constexpr SettingKey<std::string> kMicrophone{"voice.microphone"}; // empty: the default
inline constexpr SettingKey<bool> kVoiceEcho{"voice.echo_cancellation"};
inline constexpr SettingKey<bool> kVoiceNoise{"voice.noise_suppression"};
inline constexpr SettingKey<bool> kVoiceLevel{"voice.auto_level"};
// World.
inline constexpr SettingKey<std::string> kStart{"login.start"}; // "last", "home"
inline constexpr SettingKey<Uuid> kSkyAsset{"world.sky_asset"}; // null: the region's
// Network.
inline constexpr SettingKey<int32_t> kBandwidth{"network.bandwidth"}; // kbps
inline constexpr SettingKey<std::string> kViewerConfig{"network.viewerconfig"};
inline constexpr SettingKey<int32_t> kCacheLimit{"network.cache_limit"}; // GiB; 0 none
inline constexpr SettingKey<bool> kAutoUpdate{"network.auto_update"};
// OSC on 127.0.0.1: received on one port, sent to the other.
inline constexpr SettingKey<bool> kOsc{"osc.enabled"};
inline constexpr SettingKey<int32_t> kOscListenPort{"osc.listen_port"};
inline constexpr SettingKey<int32_t> kOscSendPort{"osc.send_port"};
inline constexpr SettingKey<std::string> kOscChatbox{"osc.chatbox"}; // "nearby", "off"
// Eye tracking's eyelids shut: Bento's lid bones turned (degrees).
inline constexpr SettingKey<double> kOscLidUpper{"osc.eyelid_upper"};
inline constexpr SettingKey<double> kOscLidLower{"osc.eyelid_lower"};
// VR.
inline constexpr SettingKey<std::string> kVrTurning{"vr.turning"};  // "snap", "smooth"
inline constexpr SettingKey<int32_t> kVrSnapAngle{"vr.snap_angle"}; // degrees
inline constexpr SettingKey<int32_t> kVrTurnSpeed{"vr.turn_speed"}; // degrees a second
inline constexpr SettingKey<std::string> kVrVignette{"vr.vignette"}; // "off", "light", "strong"
// Controllers (Bindings.hpp): which hand points ("right", "left"), and
// what the inputs it leaves free do (buttonActionKey's).
inline constexpr SettingKey<std::string> kVrHandedness{"vr.handedness"};
// The avatar's arms: following the controllers ("tracked"), or as its
// animations have them ("animated"), the controllers shown instead.
inline constexpr SettingKey<std::string> kVrArms{"vr.arms"};
inline constexpr SettingKey<bool> kVrFingers{"vr.fingers"};
// Standing: the head free to lean and walk about, the body stepping after
// it once it's gone too far (as VRChat's and Resonite's); off, the room
// follows the head past a lean (the avatar stays put).
inline constexpr SettingKey<bool> kVrSteps{"vr.steps"};
inline constexpr SettingKey<std::string> kVrButtonA{"vr.button_a"};
inline constexpr SettingKey<std::string> kVrButtonX{"vr.button_x"};
inline constexpr SettingKey<std::string> kVrOffStickClick{"vr.off_stick_click"};
inline constexpr SettingKey<std::string> kVrOffGrip{"vr.off_grip"};
// Playing standing or seated ("standing", "seated"): seated, the wearer's
// height isn't measured as they go (vr.eye_height or none).
inline constexpr SettingKey<std::string> kVrPosition{"vr.position"};
inline constexpr SettingKey<double> kVrEyeHeight{"vr.eye_height"}; // m; 0 measured
inline constexpr SettingKey<double> kVrOverscan{"vr.overscan"};     // percent a side
inline constexpr SettingKey<int32_t> kVrMenuSize{"vr.menu_size"};   // percent of full size
// The controllers' rays steadied ("smooth", "off"), and how hard (percent).
inline constexpr SettingKey<std::string> kVrPointerSmoothing{"vr.pointer_smoothing"};
inline constexpr SettingKey<int32_t> kVrPointerSteadiness{"vr.pointer_steadiness"};
// The headset's view moved from the avatar's eyes (m; X forward, Y left,
// Z up, turning with the head). The camera only: the avatar's head stays.
inline constexpr SettingKey<double> kVrViewOffsetX{"vr.view_offset_x"};
inline constexpr SettingKey<double> kVrViewOffsetY{"vr.view_offset_y"};
inline constexpr SettingKey<double> kVrViewOffsetZ{"vr.view_offset_z"};
inline constexpr SettingKey<double> kVrLookDownShift{"vr.look_down_shift"};
// HUD attachments in a headset (HudLayout): where HUDs not placed
// otherwise (on their title bars) go ("always": the panel in front;
// "menu": with the main menu; "never": hidden), and the virtual screen
// they're laid out on (pixels; cut off at its edges, as on a monitor that
// size). The panel in front this far ahead and this tall (m).
inline constexpr SettingKey<std::string> kVrHudDefault{"vr.hud_default"};
// The snapshot camera (SnapshotCamera): lines ("720" .. "4320"),
// "landscape" or "portrait", frames a second ("1", "5" .. "30"), degrees
// across its short side, the timer (seconds, "0": none), where it is
// ("world", "avatar") and where photos are saved (empty:
// the platform's pictures folder's branding::kName).
inline constexpr SettingKey<std::string> kCameraResolution{"camera.resolution"};
inline constexpr SettingKey<std::string> kCameraOrientation{"camera.orientation"};
inline constexpr SettingKey<std::string> kCameraRate{"camera.rate"};
inline constexpr SettingKey<double> kCameraFov{"camera.fov"};
inline constexpr SettingKey<std::string> kCameraTimer{"camera.timer"};
inline constexpr SettingKey<std::string> kCameraPlacement{"camera.placement"};
inline constexpr SettingKey<std::string> kCameraFolder{"camera.folder"};
inline constexpr SettingKey<int32_t> kVrHudScreenWidth{"vr.hud_screen_width"};
inline constexpr SettingKey<int32_t> kVrHudScreenHeight{"vr.hud_screen_height"};
inline constexpr SettingKey<double> kVrHudDistance{"vr.hud_distance"};
inline constexpr SettingKey<double> kVrHudSize{"vr.hud_size"};
inline constexpr SettingKey<double> kVrHudMenuFold{"vr.hud_menu_fold"}; // degrees
// Interface.
inline constexpr SettingKey<double> kSelectDistance{"interface.select_distance"}; // m
inline constexpr SettingKey<double> kGrabDistance{"interface.grab_distance"};     // m
inline constexpr SettingKey<std::string> kTheme{"interface.theme"};               // "default"
// The minimap (MinimapPage): shown, and how far across it shows (m).
inline constexpr SettingKey<bool> kMinimap{"interface.minimap"};
inline constexpr SettingKey<int32_t> kMinimapRange{"interface.minimap_range"};
// RLV (RestrainedLove): scripts in what we wear may restrict and move us
// (Rlv.hpp); off by default. Commands not to obey, comma separated.
inline constexpr SettingKey<bool> kRlv{"rlv.enabled"};
inline constexpr SettingKey<std::string> kRlvBlacklist{"rlv.blacklist"};
// Developer.
inline constexpr SettingKey<bool> kDeveloper{"developer.windows"};

// Hidden (not on the Settings tab: the file, or --setting NAME VALUE).
inline constexpr SettingKey<std::string> kCacheDirectory{"paths.cache"}; // empty: the platform's
inline constexpr SettingKey<std::string> kUiDirectory{"paths.ui"};       // empty: assets/ui
inline constexpr SettingKey<std::string> kHomeScene{"paths.home_scene"}; // empty: the usual
inline constexpr SettingKey<bool> kFirstPerson{"camera.first_person"};   // at the start
inline constexpr SettingKey<double> kDayTime{"world.day_time"};          // 0..1; -1 the region's
inline constexpr SettingKey<bool> kTestScene{"developer.test_scene"};
// Square meters of attachments past which an avatar is a jelly doll too
// (0: no limit), while there's a complexity limit.
inline constexpr SettingKey<double> kAvatarMaxArea{"graphics.avatar_max_area"};
// In a headset, no avatar nearer than this (m) is an impostor.
inline constexpr SettingKey<double> kImpostorVrDistance{"graphics.impostor_vr_distance"};
// Chromium's sandbox for media pages (off only where it can't run).
inline constexpr SettingKey<bool> kMediaSandbox{"media.sandbox"};

} // namespace viewer::setting

namespace viewer
{

std::vector<SettingDefinition> viewerSettings();

} // namespace viewer
