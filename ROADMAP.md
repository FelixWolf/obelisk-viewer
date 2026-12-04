# Roadmap

What's still needed for the viewer to be complete. This isn't meant to
become a full-featured viewer like the official one: most editing and
building tools are out of scope. Desktop and VR should work alike (the
same interactions in both). Items marked ★ were asked for directly;
checked items are done.

1.0.0 was released on 2 December 2026. As of then the viewer has: login, movement and camera,
teleports and region crossings, avatars (appearance, animation, attachments,
rigged mesh), prims, sculpts and mesh, legacy and PBR materials, local
lights and projectors, sun shadows, reflection probes, the windlight sky
with clouds, sun and moon, terrain (texture and PBR), water, trees and
grass, particles, and HUDs (over the screen or on a panel), picking and
touching with a hover outline and touch text, floating text, name tags,
chat bubbles, texture animation, glow, flexible prims, IK for our
avatar's head and hand (desktop) and others' look-at and point-at, and
first person (desktop), sitting, chat and IM, voice nearby, sound and
media (web pages on prims on Linux and Windows), inventory and outfits,
OSC, RLV, crash reports, and OpenXR with HUDs on their own panels.

## Avatars and animation

- [ ] Sitting and standing (done: sitting by click or the radial menu,
  the sit response, seated avatars on their seats, standing up; left: the
  scripted seated camera, llSetCameraEyeOffset and llSetCameraAtOffset,
  for the desktop only: a camera moved by scripts is disorienting in a
  headset. Low priority)
- [x] Complexity limits and "jelly dolls" for crowded places (done: the
  official viewer's complexity, a limit and friends modes in Settings,
  per-person choices on the People tab, reports to and from regions),
  and impostors past the nearest graphics.avatar_max_full (never within
  8 m in a headset; they cast no shadows and can't be clicked)

## Interaction

- [ ] Click actions besides touch and sit: open, play media (touch, sit,
  pay and buy, the hover outline with touch text, clicking HUDs, and the
  radial menu's touch, sit, pay and buy are done). Pay and buy: a
  confirmation showing the amount, who is paid (the owner by name) and
  our balance before and after; the object's own amounts; Confirm armed
  only a moment after it shows; the price asked afresh; tested on Aditi
- [x] Snapshot camera, in VR and on the desktop: taken out in front of
  you, in the world or on your avatar, grabbed by its top or its back
  (selfies); a live viewfinder at 1 to 30 FPS; 720p to 4320p, horizontal
  or vertical, field of view, a timer; photos saved as PNG or uploaded
  (asked first: L$10, powers of two up to 2048); the window as its view,
  to stream (also with the headset off)
- [ ] Script dialogs: `llDialog`, `llTextBox`, permission requests,
  `llLoadURL`, `llMapDestination` (all done but `llMapDestination`)
- [x] ★ Radial menu, the same on desktop and in VR
- [x] Teleport UI: map, search, landmarks, home, a minimap (home, the
  Destination Guide, Home's map of our region and its neighbours,
  teleporting to landmarks from the inventory, Explore's world map and
  search of places, events and groups, people search on the People tab,
  the minimap in the window's corner and on the wrist in VR)

## Communication

- [x] Local chat window: the log and a line to type in (the main menu's
  Chat tab)
- [x] Instant messages, group chat, friends list, online and offline notices
- [x] ★ VR keyboard
- [x] Voice (WebRTC): nearby, and group, ad-hoc and one-to-one calls

- [x] RLV (RestrainedLove), off by default: the commands, chat, IMs,
  teleports, sitting, touching, names, what's worn and #RLV, the desktop
  camera's limits, the fog of `camdraw*`, `camtextures`, `camavdist`, the
  sky (`setenv`); the rules for what the viewer doesn't have yet
  (building, notecards, giving inventory) to hook up when it does

## Inventory and appearance

- [x] Inventory browser (AISv3)
- [x] Wearing, attaching and detaching, outfits (the Current Outfit Folder)
- [x] Inventory offers and other notifications

## Audio

- [x] Object sounds (triggered and attached), preloading, ambient wind
- [x] Parcel music streams, UI sounds (the official viewer's: menus and
  pages, alerts, conversations, mentions, L$, teleports, the shutter;
  each kind on or off)

## UI

- [x] ★ Better UI. Leaning towards our own retained UI system for anything
  users see, with ImGui for debug UI only (not decided yet). Drawing it
  into images, as HUDs are, would let the same UI be a screen overlay on
  desktop and panels in VR. (Done: RmlUi for everything users see, drawn
  into surfaces for the screen or VR panels; ImGui only with --developer.)
- [x] ★ Login screen: an island with trees, and Second Life grid stats
- [x] Settings in a config file instead of hard-coded parameters
  (settings.llsd beside accounts.llsd, defined in ViewerSettings.cpp, on the
  main menu's Settings tab), and key and controller bindings (the Keys
  page; the main hand and what the free controller inputs do)

## VR

- [x] OpenXR: stereo rendering, controllers, locomotion, comfort options
  (done: stereo with the head tracked from the avatar's eyes,
  controllers, smooth walking, snap or smooth turning with a snap angle,
  a comfort vignette darkening the edges of the view while moved or
  smoothly turned (off, light, strong), playing standing or seated (on
  the radial menu), the wearer's eye height measured from it)
- Not teleport locomotion: real teleports would run into the region's
  teleports-per-minute limit. If smooth walking makes people sick, an
  alternative: point at a spot and the avatar walks there by itself (we
  hold the movement controls, like the official viewer's autopilot),
  with the view faded out on the way
- [x] Built from the items above: radial menu, VR keyboard, IK, hover
  outline, HUD panels
- [x] HUDs: each on its own panel, placed and snapped by hand (to the
  main menu's edges, wrists, hands), hidden ones listed in the main menu
- [x] Full-screen HUDs (blindfolds, fades, screen effects): a HUD covering
  about 85% or more of the screen, whatever its attachment point, fixed
  to the head and stretched over the whole view instead of on a panel
  (under the menus; title bars above the main menu; placed by hand, a
  panel again)
- Not touching with the hand (poking prims and panels with a fingertip):
  too easy to click things by accident

## Platform

- [ ] Shaders beyond SPIR-V (Metal, D3D12), if macOS or Windows-native
  rendering matters
- [x] Crash reports: the launcher watches the viewer and, only if asked,
  sends a text report with the log, symbolized by viewerconfig (Linux and
  Windows)
- [ ] Minidumps, for crashes our handler can't report (stack overflows,
  heap corruption). Only if reports come in empty or garbled

## Suggested order

For 1.1:

1. VR comfort: the vignette and seated mode (done).
2. Full-screen HUDs (done).
3. Teleporting to landmarks (done).
4. Controller bindings (and key bindings) (done).
5. Pay and buy (done).

After 1.1:

- The snapshot camera, as the next release's main feature (done).
- Search, then a world map (done: Explore's Map and Search).
- Group, ad-hoc and private voice calls; UI sounds (both done).
- Low priority: the scripted seated camera (desktop only), minidumps,
  native Metal or D3D12 shaders.
