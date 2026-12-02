# Packaging

The names below (`obelisk`, `ObeliskViewer`, the settings folders) are the
defaults in `cmake/Branding.cmake`, where the viewer is renamed.

The `dist` preset is the build that ships: `Release` (`VIEWER_TEST_OPTIONS` off,
so no `--login-file`, `--screenshot`, ...), with no developer tools or tests.

```sh
cmake --preset dist
cmake --build --preset dist
cmake --install build/dist --component viewer --prefix build/dist/stage --strip
```

(`./build.sh linux dist` does the first two.) For Windows from Linux,
`./build.sh windows dist`, then the same install from `build/windows-dist`.

`build/dist/stage` then holds only what ships, laid out the way the viewer
expects (it finds `assets/` beside itself):

```
obelisk(.exe)
obelisk-launcher(.exe)              (updates, then starts the viewer; Velopack's main program)
openxr_loader.dll                   (Windows: the OpenXR loader SDL opens for VR)
assets/character/  assets/ui/  assets/home.scene
LICENSE  LICENSE-artwork.txt  LICENSE-Inter.txt
media/                              (VIEWER_MEDIA: the media host)
  obelisk-media  libcef.so (stripped)  libvulkan.so.1  libvk_swiftshader.so  (Linux)
  obelisk-media.exe (CEF's bootstrap)  obelisk-media.dll  libcef.dll
    chrome_elf.dll  d3dcompiler_47.dll  vulkan-1.dll  vk_swiftshader.dll    (Windows)
  *.pak  icudtl.dat  v8_context_snapshot.bin  locales/en-US.pak
  LICENSE.txt  CREDITS.html         (CEF's, and Chromium's libraries')
```

The media host adds about 100 MB to a compressed Linux package and about
180 MB to a Windows one (the portable zip: 16 MB without it, 195 MB with).

Only the `viewer` install component: the dependencies' own install rules
(static libraries, headers) and the generator `viewer_msggen` stay out.
Nothing per-user is written beside the program: settings, saved logins and
ImGui's window layout (`imgui.ini`) go to the user's settings folder
(`~/.config/obelisk`, `%APPDATA%\obelisk`), the cache to the user's cache folder.

## Zip

`cpack` in `build/dist` makes `build/dist/package/ObeliskViewer-<version>-<OS>.zip`
from the same component.

## Velopack

```sh
./dist.sh <linux|windows> <release|debug>
```

builds and packs one installer into `build/package-<os>-<config>/releases`:
on Windows `ObeliskViewer-win-Setup.exe`, `ObeliskViewer-win-Portable.zip` and the
update packages (`.nupkg`, `releases.win.json`); on Linux an AppImage and
the same. It builds in its own folder, `build/package-<os>-<config>`, with
`VIEWER_VELOPACK` on, then installs the `viewer` component (above) into
`stage/` there and runs `vpk pack` on it (`vpk [win] pack` from Linux). The
version is `project()`'s in `CMakeLists.txt`; Velopack only updates to a
higher one, so raise it for every release.

- `release`: the `dist` preset, stripped. Pack id `ObeliskViewer`.
- `debug`: the `debug` preset (a console on Windows, the testing options,
  symbols). Pack id `ObeliskViewer-Debug`, so it installs beside the release
  one and neither updates into the other.

`VIEWER_VELOPACK` (off in everyday builds) downloads Velopack's prebuilt C
library (`cmake/Dependencies.cmake`, pinned with its hash), links it into the
viewer and the launcher, and defines `VIEWER_VELOPACK`. The launcher is
Velopack's main program (`vpk pack --mainExe`), so its `main()` calls
`Velopack::VelopackApp::Build().Run()` first thing: the installer and
updater start it with their own arguments to run its hooks, and it exits
there. On Windows the library is a DLL, installed beside
`obelisk.exe` as `velopack_libc.dll`, the name its import library links
against (the zip's `velopack_libc_win_x64_msvc.dll`; MSVC-built,
but a C interface, so the MinGW build links it; it needs only system DLLs).
On Linux it is linked statically.

`vpk` is a .NET tool, its version matching the library's:

```sh
dotnet tool install -g vpk --version 1.2.161
```

### In Docker

```sh
docker/dist.sh <linux|windows> <release|debug>
```

runs `dist.sh` in a Debian container (`docker/Dockerfile`), which brings
the compilers, the headers SDL and CEF need, .NET and `vpk`, so the host
needs only Docker (`DOCKER=podman` for another engine). Linux packages
build on trixie (an older glibc, so the AppImage runs on more systems),
Windows ones on forky (newer MinGW-w64 headers, which CEF's wrapper needs)
with Debian's UCRT MinGW toolchain (`VIEWER_MINGW_TRIPLE=x86_64-w64-mingw32ucrt`,
read by `cmake/toolchains/mingw-w64.cmake`). The output is in
`build/docker/package-<os>-<config>` (`VIEWER_BUILD_ROOT`), so it never
mixes with the host's builds. It runs as your user, and the downloaded
sources in `build/_cpm-cache` are shared with the host's builds.

Still to do: the packages aren't signed (`vpk pack --signTemplate`, e.g. with
`osslsigncode`), so Windows SmartScreen warns about `Setup.exe`.

## Launcher and updates

The installer's shortcuts (and the AppImage) start the launcher
(`src/launcher`, `VIEWER_LAUNCHER_EXECUTABLE` in `cmake/Branding.cmake`), not
the viewer. It runs Velopack's hooks, looks for an update
(`src/app/Updater.hpp`; the feed is in `docs/viewerconfig-api.md`, Updates)
and says what it found: a required update, an update, or all up to date.
**Update** downloads it, then installs it: the launcher exits, Velopack puts
the update in place and starts the launcher again. **Launch desktop mode**
and **Launch VR mode** start the viewer with `--force-desktop` or
`--force-vr`, passing on the launcher's other arguments, and the launcher
closes its window and waits for it (`runAndWait` in `src/app/Programs.hpp`;
it stays the AppImage's first process meanwhile). When the viewer ends by
itself the launcher does too.

When the viewer crashes, the launcher shows its window again and asks
whether to send a crash report (`src/app/CrashReport.hpp`; the viewer's
crash handler, `src/app/CrashHandler.hpp`, writes it; to viewerconfig:
`docs/viewerconfig-api.md`, Crash reports). Only that shows: no update card,
no launch buttons. Once it's answered the launcher can only be closed, so
the viewer's started again from a fresh launcher. A fresh launcher never asks
about crashes (it would look as if it had just crashed): reports not answered,
or from the viewer started without the launcher, stay in the crash folder,
the newest five. Nothing is sent unless **Send** is clicked. Debug builds' `--crash segv|abort|throw` tries it
out.

The viewer only looks for updates, at startup and every 6 hours. When it
finds one, the login screen shows **Update**, which closes the viewer: the
launcher waiting for it shows itself again (the viewer exits with
`kExitShowLauncher`), or, when the viewer was started by itself, it starts the
launcher in its place (exec on Linux and macOS). On Windows nothing is installed while another of the
install's programs runs, since Velopack would end it. A download that's
waiting is installed the next time the launcher starts.

To release a version: raise it in `CMakeLists.txt`, run `./dist.sh` for each OS
(keeping the `releases` folders, for delta packages), then
`publishrelease.sh` in the viewerconfig project, whose README says the rest.
The `dist` preset builds with debug information, which `--strip` takes out of
what ships; `dist.sh` keeps the viewer's in `symbols/<version>/<os>/` beside
`releases`, and `publishrelease.sh` uploads it for crash reports' stacks.

## Logs

The viewer and the launcher log to standard error. Started from a menu or
shortcut (no terminal, or on Windows no console), they log to
`<name>.log` in the log folder instead, keeping the run before as
`<name>.old.log` (`logToFileWithoutConsole` in `src/app/Programs.hpp`):
`%LOCALAPPDATA%\obelisk` (Windows), `~/.local/state/obelisk` (Linux, or under
`$XDG_STATE_HOME`), `~/Library/Logs/obelisk` (macOS). Crash reports wait in
its `crash` folder.

To test: run viewerconfig locally, import a higher version there, and start an
installed copy with
`--setting network.viewerconfig http://127.0.0.1:8000/api/v1/`.

## Icon

`assets/obelisk_icon.png` and `.ico` (`VIEWER_ICON` in `cmake/Branding.cmake`).
The `.ico` is in `obelisk.exe` (`src/app/viewer.rc.in`) and is `Setup.exe`'s
(`vpk pack --icon`); the `.png` is the AppImage's and, embedded in the
program, the window's on Linux. After changing the `.png`, make the `.ico`
again (ImageMagick):

```sh
magick assets/obelisk_icon.png -filter Lanczos \
    -define icon:auto-resize=256,128,64,48,40,32,24,20,16 assets/obelisk_icon.ico
```
