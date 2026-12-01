# Roadmap

What's still needed for the viewer to be complete. This isn't meant to
become a full-featured viewer like the official one: most editing and
building tools are out of scope. Desktop and VR should work alike (the
same interactions in both). Items marked ★ were asked for directly;
checked items are done.

As of November 2026 the viewer has: login, movement and camera,
teleports and region crossings, avatars (appearance, animation, attachments,
rigged mesh), prims, sculpts and mesh, legacy and PBR materials, local
lights and projectors, sun shadows, reflection probes, the windlight sky
with clouds, sun and moon, terrain (texture and PBR), water, trees and
grass, particles, and HUDs (over the screen or on a panel), picking and
touching with a hover outline and touch text, floating text, name tags,
chat bubbles, texture animation, glow, flexible prims, IK for our
avatar's head and hand (desktop) and others' look-at and point-at, and
first person (desktop), sitting, chat and IM, voice nearby, sound and
media, inventory and outfits, and OpenXR.

## Avatars and animation

- [ ] Sitting and standing (done: sitting by click or the radial menu,
  the sit response, seated avatars on their seats, standing up; left: the
  scripted seated camera, llSetCameraEyeOffset and llSetCameraAtOffset)
- [x] Complexity limits and "jelly dolls" for crowded places (done: the
  official viewer's complexity, a limit and friends modes in Settings,
  per-person choices on the People tab, reports to and from regions),
  and impostors past the nearest graphics.avatar_max_full (never within
  8 m in a headset; they cast no shadows and can't be clicked)

## Interaction

- [ ] Click actions besides touch and sit: pay, buy, open, play media (touch,
  sit, the hover outline with touch text, clicking HUDs, and the radial
  menu's touch and sit, the click's first, are done)
- [ ] Script dialogs: `llDialog`, `llTextBox`, permission requests,
  `llLoadURL`, `llMapDestination` (all done but `llMapDestination`)
- [x] ★ Radial menu, the same on desktop and in VR
- [ ] Teleport UI: map, search, landmarks, home; maybe a minimap (done:
  home, the Destination Guide, Home's map of our region and its
  neighbours; left: a world map, search, teleporting to landmarks, a
  minimap)

## Communication

- [x] Local chat window: the log and a line to type in (the main menu's
  Chat tab)
- [x] Instant messages, group chat, friends list, online and offline notices
- [x] ★ VR keyboard
- [ ] Voice (WebRTC): nearby done; group, ad-hoc and private calls later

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
- [ ] Parcel music streams, UI sounds (done: parcel music and media;
  left: UI sounds)

## UI

- [x] ★ Better UI. Leaning towards our own retained UI system for anything
  users see, with ImGui for debug UI only (not decided yet). Drawing it
  into images, as HUDs are, would let the same UI be a screen overlay on
  desktop and panels in VR. (Done: RmlUi for everything users see, drawn
  into surfaces for the screen or VR panels; ImGui only with --developer.)
- [x] ★ Login screen: an island with trees, and Second Life grid stats
- [ ] Settings in a config file instead of hard-coded parameters (done:
  settings.llsd beside accounts.llsd, defined in ViewerSettings.cpp, on the
  main menu's Settings tab), and key bindings (left: key bindings)

## VR

- [ ] OpenXR: stereo rendering, controllers, locomotion (smooth and
  teleport), comfort options (done: stereo with the head tracked from the
  avatar's eyes, controllers, smooth walking, snap or smooth turning;
  left: teleport locomotion and other comfort options)
- [x] Built from the items above: radial menu, VR keyboard, IK, hover
  outline, HUD panels

## Platform

- [ ] Shaders beyond SPIR-V (Metal, D3D12), if macOS or Windows-native
  rendering matters
- [ ] Crash logging (the log is unbuffered and the last run's kept as
  .old.log; no crash reports or minidumps)

## Suggested order

1. The config file and the UI foundation: every user-facing item depends
   on them.
2. Touch and click, hover outlines, script dialogs and chat: what makes
   the viewer usable day to day.
3. First person and IK, then OpenXR, so desktop and VR grow together.
4. The rendering items (glow, flexiprims, particles, texture animation)
   fit in anywhere: they're mostly self-contained.
