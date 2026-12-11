#include "App.hpp"
#include "ChatMention.hpp"
#include "ControllerModel.hpp"
#include "Programs.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/core/Log.hpp"
#include "viewer/image/Png.hpp"
#include "viewer/image/TextureProcessing.hpp"
#include "viewer/protocol/Messages.hpp"
#include "viewer/xr/SteamVr.hpp"

#include "EmbeddedAssets.hpp"
#include "FloatingText.hpp"
#include "MediaKeys.hpp"
#include "NameTags.hpp"
#include "PanelGeometry.hpp"

#include <SDL3/SDL.h>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <print>

#ifdef __linux__
#include <unistd.h>
#endif

namespace viewer
{
namespace fs = std::filesystem;

namespace
{

// Without a home scene, where the login lobby starts (the test scene's
// ground, around the origin), at eye height; the login panel stands in
// front of it, north.
constexpr glm::vec3 kLobbyStart(1.5f, -6.0f, 1.7f);
// Eyes over the home scene's floor (a standing adult's).
constexpr float kLobbyEyeHeight = 1.7f;

// A marker's forward (its local +Y), flat.
glm::vec3 markerForward(const glm::quat& rotation)
{
    glm::vec3 forward = rotation * glm::vec3(0.0f, 1.0f, 0.0f);
    forward.z = 0.0f;
    return glm::length(forward) > 1e-4f ? glm::normalize(forward) : glm::vec3(0.0f, 1.0f, 0.0f);
}

// The antialiasing strength setting as 1 to 3.
uint32_t strengthOf(const std::string& strength)
{
    return strength == "high" ? 3 : strength == "low" ? 1 : 2;
}

fs::path defaultCacheDirectory()
{
#if defined(_WIN32)
    if(const char* local = std::getenv("LOCALAPPDATA"))
    {
        return fs::path(local) / branding::kDirectory / "cache";
    }
#elif defined(__APPLE__)
    if(const char* home = std::getenv("HOME"))
    {
        return fs::path(home) / "Library" / "Caches" / branding::kDirectory;
    }
#else
    if(const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg)
    {
        return fs::path(xdg) / branding::kDirectory;
    }
    if(const char* home = std::getenv("HOME"))
    {
        return fs::path(home) / ".cache" / branding::kDirectory;
    }
#endif
    return fs::temp_directory_path() / branding::kDirectory;
}

// Where `region`'s corner is, in meters from `origin`'s.
glm::vec3 regionOffset(uint64_t region, uint64_t origin)
{
    return glm::vec3(
        static_cast<float>(static_cast<int64_t>(region >> 32) - static_cast<int64_t>(origin >> 32)),
        static_cast<float>(static_cast<int64_t>(region & 0xFFFFFFFFu) -
                           static_cast<int64_t>(origin & 0xFFFFFFFFu)),
        0.0f);
}

void printUsage()
{
    std::println(stderr,
                 "usage: {} [--grid LOGIN_URI] [--start last|home|Region/x/y/z] "
                 "[--force-vr | --force-desktop] "
                 "[--setting NAME VALUE]...",
                 branding::kExecutable);
#if defined(VIEWER_TEST_OPTIONS)
    std::println(
        stderr,
        "  testing: [--login-file PATH] [--import-textures DIR] [--main-menu [TAB[/PAGE]]] "
        "[--screenshot OUT.png [--screenshot-delay S]] [--camera \"X Y Z DISTANCE YAW PITCH\"] "
        "[--teleport LOCATION] [--walk DEGREES] [--pointer X,Y] [--point-at UUID] "
        "[--click-at SECONDS] [--say TEXT] [--say-at SECONDS] [--dump-avatar NAME|self|UUID] "
        "[--dump-at SECONDS] [--front-view] [--stereo-benchmark [SIZE]] [--snapshot-camera "
        "[photo|stream|selfie]] [--search places|events|groups|people:TEXT] [--map-destination "
        "Region/X/Y/Z] "
        "[--without shadows,lights,probes,glow,exposure,clusters,particles,water] "
        "[--crash segv|abort|throw]");
#endif
}

// What --setting can set: every setting's name, type and default.
void printSettings(const Settings& settings)
{
    std::println(stderr, "settings (--setting NAME VALUE; * hidden from the Settings tab):");
    for(const SettingDefinition& d : settings.definitions())
    {
        static constexpr const char* kTypes[] = {"bool",   "integer", "real",
                                                 "string", "uuid",    "choice"};
        std::string type = kTypes[static_cast<size_t>(d.type)];
        if(d.type == SettingType::Choice)
        {
            for(size_t i = 0; i < d.choices.size(); i++)
            {
                type += (i == 0 ? " " : "|") + d.choices[i].value;
            }
        }
        const std::string fallback = d.type == SettingType::Uuid && d.fallback.asUuid().isNull()
                                         ? std::string()
                                     : d.type == SettingType::Boolean
                                         ? std::string(d.fallback.asBoolean() ? "true" : "false")
                                         : d.fallback.asString();
        std::println(stderr, "  {}{} ({}; default \"{}\")", d.hidden ? "*" : "", d.name, type,
                     fallback);
    }
}

#if defined(VIEWER_TEST_OPTIONS)
enum class Parsed
{
    NotOne, // not a test option
    Taken,
    Bad,
};

// A testing option (args[i], and its value after it), into `t`.
Parsed parseTestOption(std::span<char*> args, size_t& i, TestOptions& t)
{
    const std::string_view arg = args[i];
    const bool hasValue = i + 1 < args.size();
    if(arg == "--crash" && hasValue)
    {
        // The crash handler and the launcher's crash report, tried out.
        const std::string_view kind = args[++i];
        if(kind == "segv")
        {
            *static_cast<volatile int*>(nullptr) = 1;
        }
        else if(kind == "abort")
        {
            std::abort();
        }
        else if(kind == "throw")
        {
            throw std::runtime_error("--crash throw");
        }
        return Parsed::Bad;
    }
    if(arg == "--import-textures" && hasValue)
    {
        t.importDirectory = args[++i];
    }
    else if(arg == "--camera" && hasValue)
    {
        std::array<float, 6> c{};
        if(std::sscanf(args[++i], "%f %f %f %f %f %f", &c[0], &c[1], &c[2], &c[3], &c[4], &c[5]) !=
           6)
        {
            return Parsed::Bad;
        }
        t.camera = c;
    }
    else if(arg == "--main-menu")
    {
        t.mainMenu = true;
        // And a tab to show ("destinations", ...).
        if(hasValue && !std::string_view(args[i + 1]).starts_with("--"))
        {
            t.mainMenuTab = args[++i];
        }
    }
    else if(arg == "--screenshot" && hasValue)
    {
        t.screenshotPath = args[++i];
    }
    else if(arg == "--screenshot-delay" && hasValue)
    {
        t.screenshotDelay = std::strtof(args[++i], nullptr);
    }
    else if(arg == "--login-file" && hasValue)
    {
        t.loginFile = args[++i];
    }
    else if(arg == "--pointer" && hasValue)
    {
        std::array<float, 2> p{};
        if(std::sscanf(args[++i], "%f,%f", &p[0], &p[1]) != 2)
        {
            return Parsed::Bad;
        }
        t.pointer = p;
    }
    else if(arg == "--point-at" && hasValue)
    {
        const auto id = Uuid::parse(args[++i]);
        if(!id)
        {
            return Parsed::Bad;
        }
        t.pointAt = *id;
    }
    else if(arg == "--stereo-benchmark")
    {
        t.stereoSize = 2160;
        if(hasValue && args[i + 1][0] != '-')
        {
            t.stereoSize = static_cast<uint32_t>(std::strtoul(args[++i], nullptr, 10));
        }
    }
    else if(arg == "--map-destination" && hasValue)
    {
        t.mapDestination = args[++i];
    }
    else if(arg == "--search" && hasValue)
    {
        t.search = args[++i];
    }
    else if(arg == "--snapshot-camera")
    {
        t.snapshotCamera = true;
        if(hasValue && std::string_view(args[i + 1]) == "photo")
        {
            t.snapshotPhoto = true;
            i++;
        }
        else if(hasValue && std::string_view(args[i + 1]) == "selfie")
        {
            t.snapshotSelfie = true;
            i++;
        }
        else if(hasValue && std::string_view(args[i + 1]) == "stream")
        {
            t.snapshotStream = true;
            i++;
        }
    }
    else if(arg == "--without" && hasValue)
    {
        std::string_view list = args[++i];
        while(!list.empty())
        {
            const size_t comma = list.find(',');
            t.without.emplace_back(list.substr(0, comma));
            list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
        }
    }
    else if(arg == "--say" && hasValue)
    {
        t.say = args[++i];
    }
    else if(arg == "--say-at" && hasValue)
    {
        t.sayAt = std::strtof(args[++i], nullptr);
    }
    else if(arg == "--click-at" && hasValue)
    {
        t.clickAt = std::strtof(args[++i], nullptr);
    }
    else if(arg == "--dump-avatar" && hasValue)
    {
        t.dumpAvatar = args[++i];
    }
    else if(arg == "--dump-at" && hasValue)
    {
        t.dumpAt = std::strtof(args[++i], nullptr);
    }
    else if(arg == "--front-view")
    {
        t.frontView = true;
    }
    else if(arg == "--teleport" && hasValue)
    {
        t.teleport = args[++i];
    }
    else if(arg == "--walk" && hasValue)
    {
        t.walk = std::strtof(args[++i], nullptr);
    }
    else
    {
        return Parsed::NotOne;
    }
    return Parsed::Taken;
}
#endif

// (below) The maturities the resident wants to see.
std::string maturityPreference(const session::LoginSuccess& login);

} // namespace

std::optional<AppOptions> parseArguments(std::span<char*> args, Settings& settings)
{
    AppOptions options;
    for(size_t i = 1; i < args.size(); i++)
    {
        const std::string_view arg = args[i];
        const bool hasValue = i + 1 < args.size();
        if(arg == "--setting" && i + 2 < args.size())
        {
            // For this run (not saved).
            const std::string_view name = args[i + 1];
            const std::string wrong = settings.override(name, args[i + 2]);
            if(!wrong.empty())
            {
                std::println(stderr, "--setting {}: {}", name, wrong);
                if(!settings.definition(name))
                {
                    printSettings(settings);
                }
                return std::nullopt;
            }
            i += 2;
        }
        else if(arg == "--start" && hasValue)
        {
            options.start = args[++i];
        }
        else if(arg == "--force-vr")
        {
            options.vr = AppOptions::Vr::Force;
        }
        else if(arg == "--force-desktop")
        {
            options.vr = AppOptions::Vr::Desktop;
        }
        else if(arg == "--grid" && hasValue)
        {
            options.loginUri = args[++i];
            options.gridGiven = true;
        }
        else
        {
#if defined(VIEWER_TEST_OPTIONS)
            const Parsed parsed = parseTestOption(args, i, options.test);
            if(parsed == Parsed::Taken)
            {
                continue;
            }
            if(parsed == Parsed::Bad)
            {
                std::println(stderr, "{}: not a value it takes", arg);
            }
#endif
            printUsage();
            if(arg == "--help" || arg == "--setting")
            {
                printSettings(settings);
            }
            return std::nullopt;
        }
    }
    return options;
}

App::SdlRuntime::~SdlRuntime()
{
    if(initialized)
    {
        log::info("shutdown: SDL_Quit");
        SDL_Quit();
        log::info("shutdown: SDL is gone");
    }
}

App::ShutdownMark::~ShutdownMark()
{
    log::info("shutdown: {}", gone);
}

std::unique_ptr<App> App::create(const AppOptions& options, std::unique_ptr<Settings> settings)
{
    std::unique_ptr<App> app(new App());
    app->settings_ = std::move(settings);
    using namespace setting;
    const Settings& config = *app->settings_;
#if defined(VIEWER_TEST_OPTIONS)
    const TestOptions& test = options.test;
#endif

    if(!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
    {
        log::error("SDL_Init failed: {}", SDL_GetError());
        return nullptr;
    }
    app->sdl_.initialized = true;

    app->window_.reset(SDL_CreateWindow(branding::kName, 1600, 900,
                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY));
    if(!app->window_)
    {
        log::error("SDL_CreateWindow failed: {}", SDL_GetError());
        return nullptr;
    }
#if !defined(SDL_PLATFORM_WINDOWS)
    // On Windows SDL uses the program's own icon (viewer.rc.in), which has
    // every size.
    if(SDL_Surface* icon = SDL_LoadPNG_IO(
           SDL_IOFromConstMem(assets_embedded::kIconPng, sizeof(assets_embedded::kIconPng)), true))
    {
        if(!SDL_SetWindowIcon(app->window_.get(), icon))
        {
            // Not every desktop lets a window have one.
            log::info("SDL_SetWindowIcon failed: {}", SDL_GetError());
        }
        SDL_DestroySurface(icon);
    }
    else
    {
        log::warn("The window's icon didn't load: {}", SDL_GetError());
    }
#endif

    render::RendererOptions renderOptions;
#ifdef VIEWER_GPU_DEBUG
    renderOptions.gpuDebug = true;
#endif
    renderOptions.vsync = config.get(kVsync);
    bool vr = options.vr == AppOptions::Vr::Force;
    if(options.vr == AppOptions::Vr::Auto)
    {
#if defined(VIEWER_TEST_OPTIONS)
        // The stereo benchmark draws its own eyes.
        vr = test.stereoSize == 0 && xr::steamVrHeadsetPresent();
#else
        vr = xr::steamVrHeadsetPresent();
#endif
    }
    if(vr)
    {
        app->vrOverscan_ =
            std::clamp(static_cast<float>(config.get(kVrOverscan) / 100.0), 0.0f, 0.5f);
        app->headset_ = xr::Headset::prepare(app->vrOverscan_);
        renderOptions.deviceProperties = [headset = app->headset_.get()](SDL_PropertiesID props)
        { headset->addDeviceProperties(props); };
    }
    app->renderer_ = render::Renderer::create(app->window_.get(), renderOptions);
    if(!app->renderer_)
    {
        return nullptr;
    }
    if(app->headset_ &&
       (!app->renderer_->extendedDevice() || !app->headset_->start(app->renderer_->device())))
    {
        log::warn("VR: no headset to show the world in; on the screen only");
        app->headset_.reset();
    }

    {
        // ImGui's window layout beside settings.llsd, not in the working
        // directory (an installed viewer's may not be writable).
        const fs::path settingsDir = Settings::defaultFile().parent_path();
        std::error_code error;
        fs::create_directories(settingsDir, error);
        app->ui_ = ui::ImGuiLayer::create(app->window_.get(), *app->renderer_,
                                          error ? fs::path() : settingsDir / "imgui.ini");
    }
    if(!app->ui_)
    {
        return nullptr;
    }
    {
        // The viewer's own interface; without it, there's no main menu.
        const char* base = SDL_GetBasePath();
        gui::Gui::Options guiOptions;
        const fs::path uiDirectory = config.get(kUiDirectory);
        guiOptions.documents =
            uiDirectory.empty() ? fs::path(base ? base : "") / "assets" / "ui" : uiDirectory;
        guiOptions.windowFormat = app->renderer_->swapchainFormat();
        app->gui_ = gui::Gui::create(app->renderer_->device(), guiOptions);
        if(app->gui_)
        {
            app->gui_->setTheme(config.get(kTheme));
            // A text field on a page takes the keyboard: the window's text
            // input on (and off again after).
            app->gui_->setKeyboard(
                [window = app->window_.get()](bool on)
                { on ? SDL_StartTextInput(window) : SDL_StopTextInput(window); });
            // Its keys, tabs and rows click (UISndClick).
            app->gui_->setClick(
                [app = app.get()]
                {
                    if(app->sounds_)
                    {
                        app->sounds_->ui(SoundManager::UiSound::Click);
                    }
                });
            // asset://UUID: a texture from the grid's asset servers, as the
            // world's are (loading while it's shown; nothing drawn until
            // it's in). ?size=N: how many texels across to load it at
            // (256 if not said), and the size it's laid out at when the
            // page gives it none.
            app->gui_->addImageScheme(
                "asset",
                [app = app.get()](std::string_view rest) -> std::optional<gui::SchemeImage>
                {
                    int size = 256;
                    if(const size_t query = rest.find('?'); query != std::string_view::npos)
                    {
                        const std::string_view params = rest.substr(query + 1);
                        rest = rest.substr(0, query);
                        if(params.starts_with("size="))
                        {
                            size = std::clamp(std::atoi(std::string(params.substr(5)).c_str()),
                                              static_cast<int>(TextureManager::kMinSize),
                                              static_cast<int>(TextureManager::kMaxSize));
                        }
                    }
                    const std::optional<Uuid> id = Uuid::parse(rest);
                    if(!id)
                    {
                        return std::nullopt;
                    }
                    return gui::SchemeImage{
                        glm::ivec2(size), [app, id = *id, size]
                        {
                            const render::GpuTexture* texture =
                                app->textures_ ? app->textures_->get(id, static_cast<float>(size))
                                               : nullptr;
                            // Sampled as sRGB, straight alpha, bottom-up
                            // (TextureManager).
                            return gui::ExternalImage{texture ? texture->get() : nullptr, true,
                                                      false, true};
                        }};
                });
        }
    }

    app->jobs_ = std::make_unique<JobSystem>();
    app->j2kDecoder_ = image::createJ2kDecoder();

    const fs::path cacheRoot = config.get(kCacheDirectory).empty()
                                   ? defaultCacheDirectory()
                                   : fs::path(config.get(kCacheDirectory));
    // Every disk cache read and write goes through this (one file per entry
    // for now; see DiskCache.hpp).
    app->diskCache_ = std::make_unique<FileCache>(cacheRoot);
    app->diskCache_->setLimit(uint64_t(config.get(kCacheLimit)) << 30);
    app->textureCache_ =
        std::make_unique<assets::TextureCache>(*app->diskCache_, *app->jobs_, *app->j2kDecoder_);
    log::info("{} worker threads; cache at {}", app->jobs_->threadCount(),
              app->diskCache_->describe());

    app->textureBrowser_ = std::make_unique<TextureBrowser>(*app->textureCache_, *app->renderer_);
#if defined(VIEWER_TEST_OPTIONS)
    if(!test.importDirectory.empty())
    {
        app->textureBrowser_->importDirectory(test.importDirectory);
    }
#endif

    app->sceneAssets_ = std::make_unique<SceneAssets>(*app->renderer_);
    app->loadTerrainBlendRamp();
    app->developer_ = config.get(kDeveloper);
    app->showTestScene_ = config.get(kTestScene);
    app->pbrTerrain_ = config.get(kPbrTerrain);
    // In a headset, the view is from the avatar's eyes.
    app->wantFirstPerson_ = config.get(kFirstPerson) || app->headset_ != nullptr;
    app->controls_.setMenu(app->radialMenu());
    app->controls_.setMenuOpening([app = app.get()] { app->radialMenuOpening(); });
    app->controls_.setMenuSound(
        [app = app.get()](VrControls::MenuSound sound, int slice)
        {
            switch(sound)
            {
            case VrControls::MenuSound::Appear:
                app->sounds_->ui(SoundManager::UiSound::MenuAppear);
                break;
            case VrControls::MenuSound::Slice:
                app->sounds_->ui(SoundManager::UiSound::MenuSlice0, slice);
                break;
            case VrControls::MenuSound::Click:
                app->sounds_->ui(SoundManager::UiSound::Click);
                break;
            }
        });
    app->controls_.setSubmit(
        [app = app.get()](const std::string& text)
        {
            // For the page with the keyboard: typed there, then Enter.
            if(std::exchange(app->keyboardForMedia_, false))
            {
                app->media_->text(text);
                for(const auto kind :
                    {media::KeyKind::Down, media::KeyKind::Char, media::KeyKind::Up})
                {
                    app->media_->key(media::Key{0, kind, 0x0D, 0, '\r'});
                }
                return;
            }
            // A setting's value, if it was opened for one (the Settings
            // tab); a text box's reply, if for one (and it's still the one
            // shown); else local chat.
            if(const auto setting = std::exchange(app->keyboardForSetting_, std::nullopt))
            {
                if(app->mainMenu_)
                {
                    app->mainMenu_->settings().type(*setting, text);
                }
                return;
            }
            // A payment's amount (it's then to be confirmed).
            if(const auto forPurchase = std::exchange(app->keyboardForPurchase_, std::nullopt))
            {
                const Purchases::Purchase* p = app->purchases_.current();
                if(p && p->serial == *forPurchase)
                {
                    app->purchases_.chooseTyped(
                        text, app->session_ ? app->session_->balance() : std::nullopt,
                        static_cast<double>(SDL_GetTicksNS()) * 1e-9);
                }
                return;
            }
            const ScriptNotice* notice = app->scriptDialogs_.front();
            const auto forDialog = std::exchange(app->keyboardForDialog_, std::nullopt);
            if(forDialog && notice && notice->serial == *forDialog)
            {
                if(const auto r = app->scriptDialogs_.reply(text); r && app->session_)
                {
                    app->session_->replyToScriptDialog(r->region, r->object, r->channel, r->index,
                                                       r->label);
                }
            }
            else
            {
                const auto into = std::exchange(app->keyboardForChat_, std::nullopt);
                app->sayIn(into.value_or(ChatView::kNearby), text);
            }
        });
    app->camera_.lookAt(glm::vec3(0.0f, -6.0f, 1.0f), 34.0f, 90.0f, 30.0f);
#if defined(VIEWER_TEST_OPTIONS)
    if(test.camera)
    {
        const auto& c = *test.camera;
        app->camera_.lookAt(glm::vec3(c[0], c[1], c[2]), c[3], c[4], c[5]);
    }
    app->fixedCamera_ = test.camera.has_value();
    app->pendingTeleport_ = test.teleport;
    app->walkHeading_ = test.walk;
    app->pointerOverride_ = test.pointer;
    app->pointAt_ = test.pointAt;
    app->clickAt_ = test.clickAt;
    app->dumpAvatar_ = test.dumpAvatar;
    app->dumpAt_ = test.dumpAt;
    app->frontView_ = test.frontView;
    app->say_ = test.say;
    app->sayAt_ = test.sayAt;
    app->stereoSize_ = test.stereoSize;
    app->cameraAtStart_ = test.snapshotCamera;
    app->photoAtStart_ = test.snapshotPhoto;
    app->streamAtStart_ = test.snapshotStream;
    app->selfieAtStart_ = test.snapshotSelfie;
    app->searchAtStart_ = test.search;
    app->mapDestinationAtStart_ = test.mapDestination;
    app->without_ = test.without;
    app->screenshotPath_ = test.screenshotPath;
    app->screenshotDelay_ = test.screenshotDelay;
#endif
    app->occlusion_ = config.get(kOcclusion);
    app->startTicks_ = SDL_GetTicksNS();
    app->lastFrameTicks_ = app->startTicks_;

    app->http_ = net::createHttpClient(
        {.userAgent = std::format("{}/{}", branding::kUserAgent, VIEWER_VERSION)});
    // A second texture cache on the same store: each instance has one
    // results queue, and the texture browser drains its own.
    app->worldTextureCache_ =
        std::make_unique<assets::TextureCache>(*app->diskCache_, *app->jobs_, *app->j2kDecoder_);
    app->environment_ = std::make_unique<EnvironmentManager>(*app->http_);
    // The rest of the settings that apply at once, as they change.
    app->applySettings(
        {std::string(kDayTime.name), std::string(kSkyAsset.name), std::string(kVrTurning.name),
         std::string(kVrSnapAngle.name), std::string(kVrVignette.name),
         std::string(kVrPosition.name), std::string(kVrHandedness.name),
         std::string(keyAction(KeyAction::Forward).setting), std::string(kVrEyeHeight.name),
         std::string(kVrTurnSpeed.name), std::string(kVrViewOffsetX.name),
         std::string(kVrLookDownShift.name), std::string(kVrMenuSize.name), std::string(kVrHudDefault.name)});
    app->applyAntialiasing();
    app->shadows_ = config.get(kShadows);
    app->bandwidth_ = static_cast<float>(config.get(kBandwidth));
    app->textures_ = std::make_unique<TextureManager>(*app->worldTextureCache_, *app->renderer_,
                                                      *app->http_, *app->jobs_);
    app->textures_->setBudget(uint64_t(config.get(kTextureMemory)) << 20);
    app->meshes_ =
        std::make_unique<MeshManager>(*app->http_, *app->jobs_, *app->renderer_, *app->diskCache_);
    app->materials_ = std::make_unique<MaterialManager>(*app->http_, *app->jobs_, *app->diskCache_);
    app->terrainOverrides_ = std::make_unique<TerrainOverrides>(*app->http_);
    app->inventory_ = std::make_unique<inventory::Model>();
    app->ais_ = std::make_unique<inventory::Ais>(*app->http_, *app->inventory_);
    app->inventoryBrowser_ = std::make_unique<InventoryBrowser>(*app->ais_, *app->inventory_);
    app->currentOutfit_ =
        std::make_unique<CurrentOutfit>(*app->http_, *app->ais_, *app->inventory_);
    // The main menu (with the workers and the web, for its pages' pictures).
    app->viewerConfig_ = std::make_unique<ViewerConfig>(
        *app->http_, *app->jobs_,
        ViewerConfig::Options{
            config.get(kViewerConfig) == "off" ? std::string() : config.get(kViewerConfig),
            cacheRoot / "viewerconfig", VIEWER_VERSION, std::string(platformName())});
    // Only said: Update starts the launcher, which installs it.
    if(config.get(kAutoUpdate) && config.get(kViewerConfig) != "off" &&
       fs::exists(siblingProgram(branding::kLauncherExecutable)))
    {
        app->updater_ = Updater::create(
            *app->http_,
            {.baseUrl = config.get(kViewerConfig),
             .userAgent =
                 std::format("{}/{} ({})", branding::kUserAgent, VIEWER_VERSION, platformName()),
             .restartArguments = {},
             .keepLooking = true});
    }
    if(app->gui_)
    {
        app->boards_ =
            LobbyBoards::create(*app->gui_, *app->http_, *app->jobs_, *app->viewerConfig_);
        if(!app->boards_)
        {
            log::warn("no news or grid status boards: their pages couldn't be set up");
        }
        app->destinations_ = std::make_unique<Destinations>(*app->http_, *app->jobs_, *app->gui_);
        app->regionMap_ = std::make_unique<RegionMap>(*app->http_, *app->jobs_, *app->gui_);
        app->worldMap_ = std::make_unique<WorldMap>(*app->http_, *app->jobs_, *app->gui_);
        app->minimapMap_ = std::make_unique<WorldMap>(*app->http_, *app->jobs_, *app->gui_);
        app->minimapPage_ = MinimapPage::create(*app->gui_);
        app->mainMenu_ = MainMenu::create(*app->gui_, *app->destinations_, app->population_,
                                          *app->inventoryBrowser_, *app->settings_);
        if(app->mainMenu_)
        {
            app->mainMenu_->setAvatarNames(
                [app = app.get()](const Uuid& id)
                {
                    const AvatarName* name = app->avatarNames_->get(id);
                    return name                             ? name->completeName()
                           : app->avatarNames_->missing(id) ? std::string("Unknown")
                                                            : std::string();
                });
            app->mainMenu_->setAgentLabels([app = app.get()](const Uuid& id, std::string_view verb)
                                           { return app->agentLinkLabel(id, verb); });
            app->mainMenu_->setWorldMap(app->worldMap_.get());
            app->mainMenu_->setSearch(&app->directory_);
        }
#if defined(VIEWER_TEST_OPTIONS)
        if(app->mainMenu_ && test.mainMenu)
        {
            app->mainMenu_->setOpen(true);
            // "settings/PAGE": the Settings tab on one of its pages.
            const std::string_view tab = test.mainMenuTab;
            const size_t slash = tab.find('/');
            if(!tab.empty())
            {
                app->mainMenu_->showTab(std::string(tab.substr(0, slash)));
            }
            if(slash != std::string_view::npos)
            {
                // "explore/PAGE": Explore on one of its pages.
                if(tab.substr(0, slash) == "explore")
                {
                    app->mainMenu_->showExplore(std::string(tab.substr(slash + 1)));
                }
                else if(tab.substr(0, slash) == "people")
                {
                    app->mainMenu_->people().showList(std::string(tab.substr(slash + 1)));
                }
                else
                {
                    app->mainMenu_->settings().showPage(std::string(tab.substr(slash + 1)));
                }
            }
        }
#endif
    }
    if(!app->mainMenu_)
    {
        log::warn("no main menu: the interface couldn't be set up");
    }
    if(app->mainMenu_)
    {
        // The main menu on a panel (first person, VR): the menu button's
        // press opens and closes it, the pointers use it.
        app->controls_.setMainMenu([app = app.get()] { app->mainMenu_->toggle(); });
        app->setPanelPage(app->mainMenu_->surface(), MainMenu::kSize);
    }
    if(app->gui_)
    {
        app->dialogPage_ = ScriptDialogPage::create(*app->gui_);
    }
    if(app->dialogPage_)
    {
        app->dialogPage_->setNames(
            [app = app.get()](const Uuid& id) -> std::string
            {
                const AvatarName* name =
                    id.isNull() || !app->avatarNames_ ? nullptr : app->avatarNames_->get(id);
                return name ? name->userName() : std::string();
            });
        app->dialogPage_->setAgentLabels([app = app.get()](const Uuid& id, std::string_view verb)
                                         { return app->agentLinkLabel(id, verb); });
        app->controls_.setNoticePage(app->pageOf(app->dialogPage_->surface(),
                                                 ScriptDialogPage::kSize,
                                                 ScriptDialogPage::kMetersPerPixel));
    }
    else
    {
        log::warn("no script dialogs: the interface couldn't be set up");
    }
    app->setUpCamera();
    if(app->gui_)
    {
        app->profilePage_ = ProfilePage::create(*app->gui_);
    }
    if(app->profilePage_)
    {
        app->profilePage_->setAgentLabels([app = app.get()](const Uuid& id, std::string_view verb)
                                          { return app->agentLinkLabel(id, verb); });
        app->controls_.setProfilePage(app->pageOf(app->profilePage_->surface(), ProfilePage::kSize,
                                                  ProfilePage::kMetersPerPixel));
    }
    app->outfit_ = std::make_unique<OutfitAttachments>(*app->http_);
    app->ims_ = std::make_unique<InstantMessages>(app->http_.get());
    app->offers_ = std::make_unique<Offers>(app->http_.get());
    app->legacyMaterials_ = std::make_unique<LegacyMaterialManager>(*app->http_);
    {
        const char* base = SDL_GetBasePath();
        app->builtInHomeScene_ = fs::path(base ? base : "") / "assets" / "home.scene";
        const fs::path homeScene = config.get(kHomeScene);
        app->homeSceneGiven_ = !homeScene.empty();
        // viewerconfig's (from the last time) if it named one.
        app->homeSceneVersion_ = app->viewerConfig_->homeSceneVersion();
        app->homeScenePath_ = app->homeSceneGiven_ ? homeScene
                              : !app->viewerConfig_->homeScene().empty()
                                  ? app->viewerConfig_->homeScene()
                                  : app->builtInHomeScene_;
        app->loadHomeScene();
    }
    app->avatarNames_ = std::make_unique<AvatarNames>(*app->http_);
    app->accountPicture_ = std::make_unique<AccountPicture>(*app->http_);
    app->profiles_ = std::make_unique<AvatarProfiles>(*app->http_);
    app->objects_ = std::make_unique<ObjectView>(*app->jobs_, *app->renderer_, app->motion_);
    app->objects_->setHudSurfaces([app = app.get()](const world::Object& root)
                                  { return app->hudSurfaceOf(root); });
    app->loadCloudTexture();
    app->soundAssets_ = std::make_unique<SoundAssets>(*app->http_, *app->jobs_, *app->diskCache_);
    app->sounds_ = std::make_unique<SoundManager>(audio::AudioEngine::create(), *app->soundAssets_);
    app->music_ = std::make_unique<MusicStream>(*app->http_, app->sounds_->engine());
    app->microphones_ = std::make_unique<MicrophoneList>(*app->jobs_);
    app->voice_ = std::make_unique<voice::VoiceClient>(*app->http_, app->sounds_->engine());
    // The settings the options don't carry (sound); the rest as given.
    app->applySettings(
        {std::string(setting::kMasterVolume.name), std::string(setting::kMusicVolume.name),
         std::string(setting::kMusicAutoPlay.name), std::string(setting::kVoice.name),
         std::string(setting::kVoiceVolume.name), std::string(setting::kVoiceEar.name),
         std::string(setting::kPushToTalk.name), std::string(setting::kMicrophone.name),
         std::string(setting::kVoiceEcho.name)});
    app->objectMedia_ = std::make_unique<ObjectMedia>(*app->http_);
    app->gestures_ = std::make_unique<Gestures>(*app->http_);
    app->complexity_ = std::make_unique<AvatarComplexity>(Settings::defaultFile().parent_path() /
                                                          "avatar_render.llsd");
    app->renderInfo_ = std::make_unique<AvatarRenderInfo>(*app->http_);
    app->applySettings({std::string(setting::kAvatarMaxComplexity.name),
                        std::string(setting::kAvatarMaxFull.name),
                        std::string(setting::kImpostorVrDistance.name),
                        std::string(setting::kSelectDistance.name),
                        std::string(setting::kGrabDistance.name),
                        std::string(setting::kOsc.name)});
    {
        // Media on prims: the media host beside us (where it's built). Its
        // engine locks the folder it's given for one process, so each
        // running viewer takes a numbered one (and keeps its cache there).
        const char* base = SDL_GetBasePath();
#if defined(_WIN32)
        const std::string suffix = ".exe";
#else
        const std::string suffix;
#endif
        const fs::path program = fs::path(base ? base : "") / "media" /
                                 (std::string(branding::kExecutable) + "-media" + suffix);
        const fs::path mediaRoot = cacheRoot / "media";
        const bool sandbox = config.get(kMediaSandbox);
        App* self = app.get();
        app->media_ = std::make_unique<MediaManager>(
            app->renderer_.get(), app->sounds_->engine(),
            [self, program, mediaRoot, sandbox]() -> std::unique_ptr<media::MediaHost>
            {
                std::error_code ec;
                if(!fs::exists(program, ec))
                {
                    log::info("media: no media host at {}: media on prims doesn't play",
                              program.string());
                    return nullptr;
                }
                fs::create_directories(mediaRoot, ec);
                // Kept once taken (a host started again uses the same).
                for(int slot = 0; slot < 8 && !self->mediaLock_; slot++)
                {
                    auto lock =
                        std::make_unique<ProcessLock>(mediaRoot / std::format("{}.lock", slot));
                    if(lock->state() == ProcessLock::State::Held)
                    {
                        self->mediaLock_ = std::move(lock);
                        self->mediaSlot_ = slot;
                    }
                }
                if(!self->mediaLock_)
                {
                    log::warn("media: every media folder is in use (8 viewers?)");
                    return nullptr;
                }
                const std::u8string root =
                    (mediaRoot / std::to_string(self->mediaSlot_)).u8string();
                return media::startMediaHost(
                    program, media::Init{media::kProtocolVersion,
                                         std::string(root.begin(), root.end()), sandbox, false});
            });
        app->objects_->setMedia(app->media_.get());
        app->applySettings(
            {std::string(setting::kMediaPlay.name), std::string(setting::kMediaVolume.name)});
    }
    app->trees_ = std::make_unique<TreeView>(*app->renderer_);
    {
        const char* base = SDL_GetBasePath();
        const fs::path character = fs::path(base ? base : "") / "assets" / "character";
        if(auto avatar = avatar::BaseAvatar::load(character))
        {
            if(!avatar->jointLimitsError.empty())
            {
                log::warn("IK joint limits not used ({})", avatar->jointLimitsError);
            }
            app->animations_ = std::make_unique<AnimationManager>(
                *app->http_, *app->jobs_, avatar->skeleton, *app->diskCache_);
            app->avatars_ =
                std::make_unique<AvatarView>(std::move(*avatar), *app->renderer_, app->motion_);
            app->avatars_->setPhysics(config.get(kAvatarPhysics));
        }
        else
        {
            log::error("default avatar not loaded ({}); avatars won't be drawn", avatar.error());
        }
    }
    app->savedLogins_ =
        std::make_unique<SavedLogins>(SavedLogins::defaultListFile(), SecretStore::system());
    app->loginFlow_ = std::make_unique<LoginFlow>(*app->savedLogins_, session::queryMachineInfo(),
                                                  branding::kChannel, VIEWER_VERSION);
    app->loginPanel_ = std::make_unique<LoginPanel>(*app->loginFlow_, options.loginUri);
    if(app->gui_)
    {
        app->loginScreen_ = LoginScreen::create(*app->gui_, *app->http_, *app->loginFlow_,
                                                options.loginUri);
    }
    if(!app->loginScreen_)
    {
        log::warn("no login screen: the ImGui login panel instead");
    }
    // --start, or the setting.
    const std::string start = options.start.empty() ? config.get(kStart) : options.start;
    app->loginPanel_->setStart(start);
    if(app->loginScreen_)
    {
        app->loginScreen_->setStart(start);
    }
#if defined(VIEWER_TEST_OPTIONS)
    if(!test.loginFile.empty())
    {
        if(auto credentials = session::readCredentialsFile(test.loginFile))
        {
            if(options.gridGiven)
            {
                credentials->loginUri = options.loginUri.empty()
                                            ? std::string(session::kAgniLoginUri)
                                            : options.loginUri;
            }
            app->handleLoginAction(app->loginScreen_ ? app->loginScreen_->logInWith(*credentials)
                                                     : app->loginPanel_->logInWith(*credentials));
        }
        else
        {
            log::error("{}", credentials.error());
        }
    }
#endif

    return app;
}

void App::applyAntialiasing()
{
    using namespace setting;
    const std::string method = settings_->get(kAntialiasing);
    const uint32_t strength = strengthOf(settings_->get(kAntialiasingStrength));
    // MSAA: 2, 4 or 8 samples.
    renderer_->setSamples(method == "msaa" ? 1u << strength : 1u);
    using Post = render::Renderer::PostAntialiasing;
    renderer_->setPostAntialiasing(method == "fxaa"   ? Post::Fxaa
                                   : method == "smaa" ? Post::Smaa
                                                      : Post::None,
                                   strength);
}

void App::updateComplexity()
{
    if(!complexity_ || !avatars_ || !world_)
    {
        return;
    }
    const auto* login = session_ ? session_->login() : nullptr;
    const Uuid self = login ? login->agentId : Uuid{};
    ComplexitySources sources;
    sources.meshLodSizes = [this](const Uuid& id) { return meshes_->lodSizes(id); };
    sources.meshRigged = [this](const Uuid& id) { return meshes_->isRigged(id); };
    sources.textureSize = [this](const Uuid& id) { return textures_->fullDimensions(id); };
    sources.textureBlends = [this](const Uuid& id)
    { return textures_->alphaMode(id) == image::AlphaMode::Blend; };
    const auto now = std::chrono::steady_clock::now();
    complexity_->update(
        *world_, sources, self, [this](const Uuid& id) { return friends_.find(id) != nullptr; },
        now);
    if(complexity_->revision() != jellyRevision_)
    {
        jellyRevision_ = complexity_->revision();
        // The color's sRGB; tints are linear.
        const auto linear = [](float c)
        { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
        const glm::vec3 color = AvatarComplexity::kJellyColor;
        avatars_->setJellyDolls(complexity_->jellyDolls(),
                                glm::vec3(linear(color.r), linear(color.g), linear(color.b)));
    }

    // What regions hear of it, and say back.
    if(!session_ || !login)
    {
        return;
    }
    std::vector<uint64_t> regions;
    for(const auto& [circuit, region] : session_->regions())
    {
        if(region->capabilitiesReceived)
        {
            regions.push_back(region->handle);
        }
    }
    const session::Region* main = session_->mainRegion();
    renderInfo_->update(
        regions, main ? main->handle : 0,
        [this](uint64_t handle)
        {
            const session::Region* r = session_->regionByHandle(handle);
            if(!r)
            {
                return std::string();
            }
            const auto it = r->capabilities.find("AvatarRenderInfo");
            return it == r->capabilities.end() ? std::string() : it->second;
        },
        [this](uint64_t handle)
        {
            // Those in the region added up whole (as the official viewer
            // tells of those mostly loaded).
            std::vector<AvatarRenderReport> reports;
            for(const auto& [id, info] : complexity_->all())
            {
                if(info.key.region == handle && !info.pending)
                {
                    reports.push_back({id, info.complexity, info.jelly});
                }
            }
            return reports;
        },
        now);
}

void App::updateImpostors(render::Scene& scene)
{
    scene.impostors.clear();
    if(!avatars_ || !world_ || !originHandle_)
    {
        return;
    }
    const auto* login = session_ ? session_->login() : nullptr;
    const Uuid self = login ? login->agentId : Uuid{};
    const bool headset = headset_ && headset_->running();
    const glm::vec3 eye = scene.camera.position;
    std::vector<ImpostorPlanner::Candidate> candidates;
    std::unordered_map<Uuid, world::ObjectKey> keys; // (to pick their cards as them)
    for(const world::ObjectKey& key : world_->avatarKeys())
    {
        const world::Object* o = world_->object(key.region, key.localId);
        if(!o || o->id == self || avatars_->jelly(o->id) || !avatars_->loaded(o->id) ||
           !avatars_->placed(*o, *world_, *originHandle_))
        {
            continue;
        }
        // A sphere around the body as it stands (from the pelvis), with
        // room for what it wears.
        const glm::vec3 center(avatars_->rootFrame(*o, *world_, *originHandle_)[3]);
        const float radius = std::max(avatars_->extent(*o), 1.8f) * 0.5f + 0.3f;
        const float distance = glm::length(center - eye);
        if(distance > 128.0f || scene.visibility(center, radius) != render::Visibility::Visible)
        {
            continue;
        }
        candidates.push_back(
            {o->id, center, radius, textures_->texelsFor(2.0f * radius, distance)});
        keys[o->id] = key;
    }
    ImpostorPlanner::Options options;
    options.maxFull = impostorMaxFull_;
    if(headset)
    {
        // A head is never still: more room before taking it again.
        options.minDistance = impostorVrDistance_;
        options.maxAngle = 0.1f;
    }
    const double now = static_cast<double>(SDL_GetTicksNS() - startTicks_) * 1e-9;
    impostors_.update(candidates, eye, options, now);
    std::unordered_map<Uuid, AvatarView::ImpostorUse> uses;
    for(const auto& [id, plan] : impostors_.all())
    {
        uses[id] = {plan.slot, plan.capture};
        scene.impostors.push_back(plan.card);
        if(const auto key = keys.find(id); key != keys.end() && objects_)
        {
            scene.impostors.back().pickId = objects_->pickIdOf(key->second);
        }
    }
    avatars_->setImpostors(std::move(uses));
}

void App::decideJellyDolls()
{
    if(!complexity_)
    {
        return;
    }
    const auto* login = session_ ? session_->login() : nullptr;
    complexity_->decide(login ? login->agentId : Uuid{},
                        [this](const Uuid& id) { return friends_.find(id) != nullptr; });
}

void App::applySettings(const std::vector<std::string>& names)
{
    using namespace setting;
    const Settings& s = *settings_;
    for(const std::string& name : names)
    {
        if(name == kShadows.name)
        {
            shadows_ = s.get(kShadows);
        }
        else if(name == kAvatarPhysics.name)
        {
            if(avatars_)
            {
                avatars_->setPhysics(s.get(kAvatarPhysics));
            }
        }
        else if(name == kAvatarMaxComplexity.name || name == kAvatarComplexityMode.name ||
                name == kAvatarMaxArea.name)
        {
            if(complexity_)
            {
                AvatarComplexity::Limits limits;
                limits.maxComplexity =
                    static_cast<uint32_t>(std::max(0, s.get(kAvatarMaxComplexity)));
                limits.maxArea = static_cast<float>(std::max(0.0, s.get(kAvatarMaxArea)));
                const std::string mode = s.get(kAvatarComplexityMode);
                limits.mode = mode == "friends"        ? AvatarComplexity::Mode::FriendsAlways
                              : mode == "only_friends" ? AvatarComplexity::Mode::OnlyFriends
                                                       : AvatarComplexity::Mode::Everyone;
                complexity_->setLimits(limits);
                decideJellyDolls();
            }
        }
        else if(name == kAvatarMaxFull.name)
        {
            impostorMaxFull_ = static_cast<uint32_t>(std::max(0, s.get(kAvatarMaxFull)));
        }
        else if(name == kSelectDistance.name)
        {
            pointer_.setSelectDistance(static_cast<float>(std::max(1.0, s.get(kSelectDistance))));
        }
        else if(name == kGrabDistance.name)
        {
            pointer_.setGrabDistance(static_cast<float>(std::max(0.5, s.get(kGrabDistance))));
        }
        else if(name == kImpostorVrDistance.name)
        {
            impostorVrDistance_ = static_cast<float>(std::max(0.0, s.get(kImpostorVrDistance)));
        }
        else if(name == kOcclusion.name)
        {
            occlusion_ = s.get(kOcclusion);
        }
        else if(name == kPbrTerrain.name)
        {
            pbrTerrain_ = s.get(kPbrTerrain);
        }
        else if(name == kAntialiasing.name || name == kAntialiasingStrength.name)
        {
            applyAntialiasing();
        }
        else if(name == kTextureMemory.name)
        {
            textures_->setBudget(uint64_t(s.get(kTextureMemory)) << 20);
        }
        else if(name == kCacheLimit.name)
        {
            diskCache_->setLimit(uint64_t(s.get(kCacheLimit)) << 30);
        }
        else if(name == kMasterVolume.name || name == kSoundVolume.name || name == kUiVolume.name)
        {
            sounds_->setVolumes(static_cast<float>(s.get(kMasterVolume)) / 100.0f,
                                static_cast<float>(s.get(kSoundVolume)) / 100.0f,
                                static_cast<float>(s.get(kUiVolume)) / 100.0f);
        }
        else if(name == kMusicVolume.name)
        {
            music_->setVolume(static_cast<float>(s.get(kMusicVolume)) / 100.0f);
        }
        else if(name == kMediaPlay.name)
        {
            media_->setPlay(mediaPlayFrom(s.get(kMediaPlay)));
        }
        else if(name == kMediaVolume.name)
        {
            media_->setVolume(static_cast<float>(s.get(kMediaVolume)) / 100.0f);
        }
        else if(name == kMusicAutoPlay.name)
        {
            musicAutoPlay_ = s.get(kMusicAutoPlay); // from the next parcel's music
        }
        else if(name == kVoice.name)
        {
            voice_->setEnabled(s.get(kVoice));
        }
        else if(name == kVoiceVolume.name)
        {
            voice_->setVolume(static_cast<float>(s.get(kVoiceVolume)) / 100.0f);
        }
        else if(name == kVoiceEar.name)
        {
            voiceFromAvatar_ = s.get(kVoiceEar) == "avatar";
        }
        else if(name == kPushToTalk.name)
        {
            pushToTalk_ = s.get(kPushToTalk);
            setMicrophone(false);
        }
        else if(name == kMicrophone.name)
        {
            voice_->input().setDevice(s.get(kMicrophone));
        }
        else if(name == kVoiceEcho.name || name == kVoiceNoise.name || name == kVoiceLevel.name)
        {
            voice_->input().setProcessing(
                {s.get(kVoiceEcho), s.get(kVoiceNoise), s.get(kVoiceLevel)});
        }
        else if(name == kStart.name)
        {
            loginPanel_->setStart(s.get(kStart));
            if(loginScreen_)
            {
                loginScreen_->setStart(s.get(kStart));
            }
        }
        else if(name == kRlvBlacklist.name)
        {
            if(rlv_)
            {
                rlv_->setBlacklist(s.get(kRlvBlacklist));
            }
        }
        else if((name == kDayTime.name || name == kSkyAsset.name) && rlv_ &&
                (!rlv_->canChangeEnvironment() || (name == kDayTime.name && rlvDayTime_) ||
                 (name == kSkyAsset.name && !rlvPresetShown_.empty())))
        {
            // Held by a script (@setenv): in effect once it lets go.
            rlvTell("The environment can't be changed at the moment; your setting will apply "
                    "when it can.");
        }
        else if(name == kDayTime.name)
        {
            const double day = s.get(kDayTime);
            environment_->setDayPosition(day < 0.0 ? std::nullopt
                                                   : std::optional(static_cast<float>(day)));
        }
        else if(name == kSkyAsset.name)
        {
            const Uuid sky = s.get(kSkyAsset);
            environment_->setSkyAsset(sky.isNull() ? std::nullopt : std::optional(sky));
        }
        else if(name == kBandwidth.name)
        {
            bandwidth_ = static_cast<float>(s.get(kBandwidth));
            if(session_)
            {
                session_->setBandwidth(bandwidth_);
            }
        }
        else if(name == kVrTurning.name)
        {
            vr_.turning.smooth = s.get(kVrTurning) == "smooth";
            vr_.vignette.smoothTurning = vr_.turning.smooth;
        }
        else if(name.starts_with("keys."))
        {
            keyBindings_ = KeyBindings::from(s);
            agent_.setKeys(keyBindings_);
            camera_.setKeys(keyBindings_);
        }
        else if(name == kVrHandedness.name || name == kVrButtonA.name || name == kVrButtonX.name ||
                name == kVrOffStickClick.name || name == kVrOffGrip.name)
        {
            controllerBindings_.leftHanded = s.get(kVrHandedness) == "left";
            controllerBindings_.buttons = {
                buttonActionFrom(s.get(kVrButtonA)), buttonActionFrom(s.get(kVrButtonX)),
                buttonActionFrom(s.get(kVrOffStickClick)), buttonActionFrom(s.get(kVrOffGrip))};
        }
        else if(name == kVrPosition.name)
        {
            vrSeated_ = s.get(kVrPosition) == "seated";
        }
        else if(name == kVrEyeHeight.name)
        {
            const double eyes = s.get(kVrEyeHeight);
            vrEyeHeight_ = eyes > 0.0 ? std::optional(static_cast<float>(eyes)) : std::nullopt;
        }
        else if(name == kVrVignette.name)
        {
            const std::string strength = s.get(kVrVignette);
            vr_.vignette.strength = strength == "off"      ? VrVignette::Strength::Off
                                    : strength == "strong" ? VrVignette::Strength::Strong
                                                           : VrVignette::Strength::Light;
        }
        else if(name == kVrSnapAngle.name)
        {
            vr_.turning.snapAngle = static_cast<float>(s.get(kVrSnapAngle));
        }
        else if(name == kVrTurnSpeed.name)
        {
            vr_.turning.speed = static_cast<float>(s.get(kVrTurnSpeed));
        }
        else if(name == kVrPointerSmoothing.name)
        {
            for(VrPointerSmoothing& smoothing : vrAimSmoothing_)
            {
                smoothing.enabled = s.get(kVrPointerSmoothing) != "off";
            }
        }
        else if(name == kVrPointerSteadiness.name)
        {
            for(VrPointerSmoothing& smoothing : vrAimSmoothing_)
            {
                smoothing.strength =
                    static_cast<float>(std::clamp(s.get(kVrPointerSteadiness), 0, 100)) / 100.0f;
            }
        }
        else if(name == kVrMenuSize.name)
        {
            controls_.menu().setScale(static_cast<float>(std::max(1, s.get(kVrMenuSize))) /
                                      100.0f);
        }
        else if(name == kVrHudDefault.name || name == kVrHudScreenWidth.name ||
                name == kVrHudScreenHeight.name || name == kVrHudDistance.name ||
                name == kVrHudSize.name || name == kVrHudMenuFold.name)
        {
            const std::string fresh = s.get(kVrHudDefault);
            hudDefault_ = fresh == "menu"    ? HudAttachment::MainMenu
                          : fresh == "never" ? HudAttachment::Never
                                             : HudAttachment::Always;
            hudScreen_ = glm::ivec2(std::max(s.get(kVrHudScreenWidth), 1),
                                    std::max(s.get(kVrHudScreenHeight), 1));
            hudDistance_ = static_cast<float>(s.get(kVrHudDistance));
            hudHeight_ = static_cast<float>(s.get(kVrHudSize));
            hudMenuFold_ = glm::radians(static_cast<float>(s.get(kVrHudMenuFold)));
        }
        else if(name == kVrViewOffsetX.name || name == kVrViewOffsetY.name ||
                name == kVrViewOffsetZ.name)
        {
            vrViewOffset_ = glm::vec3(static_cast<float>(s.get(kVrViewOffsetX)),
                                      static_cast<float>(s.get(kVrViewOffsetY)),
                                      static_cast<float>(s.get(kVrViewOffsetZ)));
        }
        else if(name == kVrLookDownShift.name)
        {
            vrLookDownShift_ = static_cast<float>(s.get(kVrLookDownShift));
        }
        else if(name == kDeveloper.name)
        {
            developer_ = s.get(kDeveloper);
        }
        else if(name == kOsc.name || name == kOscListenPort.name || name == kOscSendPort.name)
        {
            openOsc();
        }
        else if(name == kTheme.name)
        {
            if(gui_)
            {
                gui_->setTheme(s.get(kTheme));
            }
        }
        // The rest (restart: true) are read only at the start (create).
    }
}

void App::openOsc()
{
    using namespace setting;
    const Settings& s = *settings_;
    const bool on = s.get(kOsc);
    const auto listen = static_cast<uint16_t>(s.get(kOscListenPort));
    const auto send = static_cast<uint16_t>(s.get(kOscSendPort));
    if(osc_ && on && osc_->listenPort() == listen && osc_->sendPort() == send)
    {
        return; // as it is
    }
    if(osc_)
    {
        osc_.reset();
        releaseOsc();
        log::info("osc: closed");
    }
    if(!on)
    {
        return;
    }
    auto socket = net::osc::Socket::open(listen, send);
    if(!socket)
    {
        log::warn("osc: couldn't listen on 127.0.0.1:{}: {}", listen, socket.error());
        return;
    }
    osc_ = std::move(*socket);
    oscHeard_ = false;
    oscRefused_ = false;
    log::info("osc: listening on 127.0.0.1:{}, sending to 127.0.0.1:{}", listen, send);
}

void App::updateOsc()
{
    if(!osc_)
    {
        return;
    }
    net::osc::Socket::Received received = osc_->receive();
    if(received.refused > 0 && !oscRefused_)
    {
        oscRefused_ = true;
        log::warn("osc: ignoring a datagram that isn't OSC ({}); others are ignored quietly",
                  received.lastError);
    }
    for(const net::osc::Packet& packet : received.packets)
    {
        for(const net::osc::Message& message : packet.messages)
        {
            if(!oscHeard_)
            {
                oscHeard_ = true;
                log::info("osc: first message: {}", net::osc::describe(message));
            }
            oscInput_.handle(message);
        }
    }
    const uint64_t ticks = SDL_GetTicksNS();
    const float seconds = oscTicks_ == 0 ? 0.0f : static_cast<float>(ticks - oscTicks_) * 1e-9f;
    oscTicks_ = ticks;
    applyOscInput(static_cast<double>(ticks) * 1e-9, seconds);
}

void App::applyOscInput(double now, float seconds)
{
    using namespace setting;
    OscInput& in = oscInput_;
    if(!session_)
    {
        // A new session starts walking and not typing, its avatar's
        // eyelids set again.
        oscRunning_ = false;
        oscTyping_ = false;
        oscLidsShown_.reset();
    }
    const bool headset = headset_ && headset_->running();
    const bool embodied = session_ && world_ && originHandle_;

    // Moving and jumping, as the keys; turning too, out of first person.
    agent_.setRemote({in.move(), in.turn(), in.jump()});
    // In first person (a headset's always) the body faces where the camera
    // does, so turning turns the camera: in a headset as the right stick
    // does (snap or smooth, as set), on the screen smoothly.
    const int snaps = in.takeSnapTurns();
    if(embodied && headset)
    {
        oscTurning_.smooth = vr_.turning.smooth;
        oscTurning_.snapAngle = vr_.turning.snapAngle;
        oscTurning_.speed = vr_.turning.speed;
        camera_.turn(oscTurning_.update(in.turn(), seconds) -
                     static_cast<float>(snaps) * vr_.turning.snapAngle);
    }
    else if(embodied && camera_.firstPerson() && in.turn() != 0.0f)
    {
        constexpr float kTurnDegreesPerSecond = 120.0f; // as the keys
        camera_.turn(-in.turn() * kTurnDegreesPerSecond * std::min(seconds, 0.1f));
    }

    if(session_ && in.run() != oscRunning_)
    {
        oscRunning_ = in.run();
        session_->setRunning(oscRunning_);
    }

    // Voice: with push to talk held while 1; otherwise each press turns
    // the microphone on or off (as V).
    const int presses = in.takeVoicePresses();
    if(pushToTalk_)
    {
        if(in.voice() != oscTalking_)
        {
            oscTalking_ = in.voice();
            setMicrophone(oscTalking_);
        }
    }
    else if(presses % 2 == 1)
    {
        setMicrophone(!voice_->talking());
    }

    // The quick menu: here the main menu (as Escape, or the menu button).
    if(in.takeMenuToggles() % 2 == 1 && mainMenu_)
    {
        mainMenu_->toggle();
    }

    for(const OscInput::Chat& chat : in.takeChat())
    {
        oscChatbox(chat, now);
    }
    if(const auto typing = in.takeTyping())
    {
        oscTyping(*typing);
    }
    // Eye tracking: each part as VRChat's, given up 10 seconds after it
    // stops coming (our own look-at and open eyes again).
    constexpr double kEyeTimeout = 10.0;
    if(in.gazeCount() != oscGazeCount_)
    {
        oscGazeCount_ = in.gazeCount();
        oscGazeAt_ = now;
    }
    oscGazeActive_ = in.gaze() && now - oscGazeAt_ < kEyeTimeout;
    if(in.eyesClosedCount() != oscLidsCount_)
    {
        oscLidsCount_ = in.eyesClosedCount();
        oscLidsAt_ = now;
    }
    const std::optional<float> lids =
        in.eyesClosed() && now - oscLidsAt_ < kEyeTimeout ? in.eyesClosed() : std::nullopt;
    setOscLids(lids);

    // Ours: said as it is, on its channel.
    for(const OscInput::ChannelChat& chat : in.takeChannelChat())
    {
        if(session_)
        {
            oscTyping(false);
            sayChat(chat.text, chat.channel);
        }
    }
    for(const OscInput::GesturePress& g : in.takeGestures())
    {
        if(!session_)
        {
            continue;
        }
        if(g.down && rlv_ && !rlv_->canSendGesture())
        {
            rlvTell("Gestures are restricted at the moment.");
            continue;
        }
        const bool known = g.down ? gestures_->press(g.name) : gestures_->release(g.name);
        if(!known && g.down)
        {
            log::warn("osc: no active gesture called \"{}\"", g.name);
            oscSend("/avatar/gesture/" + g.name, {int32_t{0}});
        }
        if(g.down && known)
        {
            oscGesturesHeld_.insert(g.name);
        }
        else
        {
            oscGesturesHeld_.erase(g.name);
        }
    }
    for(const std::string& address : in.takeRequests())
    {
        oscAnswer(address);
    }
    oscReport(now);

    // A line held back (said too soon after the last), once it may be.
    constexpr double kChatInterval = 2.0;
    if(oscChatWaiting_ && session_ && now - oscChatAt_ >= kChatInterval)
    {
        oscTyping(false); // as the official viewer, saying stops typing
        say(*oscChatWaiting_);
        oscChatSaid_ = std::move(*oscChatWaiting_);
        oscChatWaiting_.reset();
        oscChatAt_ = now;
    }
}

void App::oscChatbox(const OscInput::Chat& chat, double now)
{
    if(settings_->get(setting::kOscChatbox) == "off" || !session_)
    {
        return;
    }
    if(!chat.send)
    {
        // To finish and send: in the chat field (on the VR keyboard in a
        // headset), to nearby chat.
        if(headset_ && headset_->running())
        {
            keyboardForDialog_.reset();
            keyboardForPurchase_.reset();
            keyboardForChat_.reset(); // local chat
            keyboardForSetting_.reset();
            keyboardForMedia_ = false;
            controls_.openKeyboard();
            controls_.keyboard().setText(chat.text);
        }
        else if(mainMenu_)
        {
            mainMenu_->setOpen(true);
            mainMenu_->showTab("chat");
            mainMenu_->chat().open(ChatView::kNearby);
            mainMenu_->chat().setDraft(chat.text);
        }
        return;
    }
    // Programs made for VRChat's chatbox send their line again and again
    // (it fades there): nearby chat gets a line once a minute at most, and
    // a line every 2 seconds (the latest waiting, the others dropped).
    constexpr double kRepeatAfter = 60.0;
    if(chat.text.empty() || (chat.text == oscChatSaid_ && now - oscChatAt_ < kRepeatAfter))
    {
        oscChatWaiting_.reset();
        return;
    }
    oscChatWaiting_ = chat.text;
}

void App::oscTyping(bool on)
{
    if(on == oscTyping_ || !session_)
    {
        return;
    }
    oscTyping_ = on;
    // As LLAgent::startTyping and stopTyping: the typing animation, and
    // nearby viewers told (their "..." over our name).
    static const Uuid kTypeAnimation = *Uuid::parse("c541c47f-e0c0-058b-ad1a-d6ae3a4584d9");
    session_->animate(kTypeAnimation, on);
    session_->say({}, 0, on ? ChatType::StartTyping : ChatType::StopTyping);
}

void App::setOscLids(std::optional<float> closed)
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(closed == oscLidsShown_ || !avatars_ || !login)
    {
        return;
    }
    oscLidsShown_ = closed;
    // A system head's: its and the eyelashes' Blink_Left and Blink_Right
    // morphs. (A mesh head's are its Bento lid bones: addOscBones.)
    constexpr int kBlinkLeft = 58;
    constexpr int kBlinkRight = 59;
    // (The morphs go from open to shut, no further.)
    const float morph = closed ? std::clamp(*closed, 0.0f, 1.0f) : 0.0f;
    avatars_->setMorphs(login->agentId,
                        closed ? std::map<int, float>{{kBlinkLeft, morph}, {kBlinkRight, morph}}
                               : std::map<int, float>{});
}

void App::releaseOsc()
{
    setOscLids(std::nullopt);
    oscGazeActive_ = false;
    for(const std::string& name : oscGesturesHeld_)
    {
        gestures_->release(name);
    }
    oscGesturesHeld_.clear();
    oscReported_ = {};
    oscInput_.clear();
    agent_.setRemote({});
    oscChatWaiting_.reset();
    oscTyping(false);
    if(oscRunning_ && session_)
    {
        session_->setRunning(false);
    }
    oscRunning_ = false;
    if(oscTalking_)
    {
        setMicrophone(false);
    }
    oscTalking_ = false;
    oscTicks_ = 0;
}

std::optional<glm::vec3> App::oscGazeDirection(const world::Object& me) const
{
    const auto& gaze = oscInput_.gaze();
    if(!oscGazeActive_ || !gaze || !avatars_ || !world_ || !originHandle_)
    {
        return std::nullopt;
    }
    const glm::vec3 average = gaze->left + gaze->right;
    const auto head = avatars_->jointInAvatar(me.id, "mHead");
    if(glm::length(average) < 1e-4f || !head)
    {
        return std::nullopt;
    }
    const glm::mat3 axes(glm::normalize(glm::vec3((*head)[0])),
                         glm::normalize(glm::vec3((*head)[1])),
                         glm::normalize(glm::vec3((*head)[2])));
    const glm::mat3 body(avatars_->rootFrame(me, *world_, *originHandle_));
    return glm::normalize(body * (axes * glm::normalize(average)));
}

void App::addOscBones(avatar::IkGoals& goals) const
{
    if(!avatars_)
    {
        return;
    }
    if(const auto& gaze = oscInput_.gaze(); oscGazeActive_ && gaze)
    {
        goals.gaze = avatar::IkGoals::Gaze{gaze->left, gaze->right, gaze->distance, 1.0f};
    }
    if(oscLidsShown_)
    {
        // Mesh heads' eyelids (system heads' shut by the morphs).
        goals.lids = avatar::IkGoals::Lids{
            *oscLidsShown_, static_cast<float>(glm::radians(settings_->get(setting::kOscLidUpper))),
            static_cast<float>(glm::radians(settings_->get(setting::kOscLidLower))), 1.0f};
    }
    const avatar::Skeleton& skeleton = avatars_->base().skeleton;
    std::vector<avatar::IkGoals::Chain> reaching;
    for(const auto& [name, bone] : oscInput_.bones())
    {
        const int joint = skeleton.find(name);
        if(joint < 0)
        {
            continue;
        }
        if(bone.position || bone.rotation)
        {
            avatar::IkGoals::Chain c{
                joint, 1, {bone.position.value_or(glm::vec3(0.0f)), bone.rotation, 1.0f}};
            c.move = bone.position.has_value();
            c.avatarSpace = true;
            goals.chains.push_back(c);
        }
        if(bone.ik)
        {
            avatar::IkGoals::Chain c{
                joint, bone.ik->length, {bone.ik->position, bone.ik->rotation, 1.0f}};
            c.avatarSpace = true;
            reaching.push_back(c);
        }
    }
    // Reaching after the joints set (which may be in the chains).
    goals.chains.insert(goals.chains.end(), reaching.begin(), reaching.end());
}

void App::oscSend(std::string address, std::vector<net::osc::Argument> arguments)
{
    if(osc_)
    {
        osc_->send(net::osc::Message{std::move(address), std::move(arguments)});
    }
}

namespace
{

std::vector<net::osc::Argument> oscArray(std::initializer_list<float> values)
{
    std::vector<net::osc::Argument> out{net::osc::ArrayBegin{}};
    for(const float v : values)
    {
        out.emplace_back(v);
    }
    out.emplace_back(net::osc::ArrayEnd{});
    return out;
}

std::vector<net::osc::Argument> oscVector(const glm::vec3& v)
{
    return oscArray({v.x, v.y, v.z});
}

std::vector<net::osc::Argument> oscQuaternion(const glm::quat& q)
{
    return oscArray({q.x, q.y, q.z, q.w}); // x, y, z, w
}

} // namespace

bool App::oscAnswer(const std::string& address)
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(!login || !world_)
    {
        return false;
    }
    constexpr std::string_view kGesture = "/avatar/gesture/";
    if(address.starts_with(kGesture))
    {
        const std::string name = address.substr(kGesture.size());
        oscSend(address, {int32_t{gestures_->playing(name) ? 1 : 0}});
        return true;
    }
    constexpr std::string_view kBone = "/avatar/bone/";
    if(address.starts_with(kBone))
    {
        const std::string rest = address.substr(kBone.size());
        const size_t slash = rest.rfind('/');
        const auto frame = avatars_ ? avatars_->jointInAvatar(login->agentId, rest.substr(0, slash))
                                    : std::nullopt;
        if(!frame)
        {
            return false;
        }
        if(rest.substr(slash + 1) == "position")
        {
            oscSend(address, oscVector(glm::vec3((*frame)[3])));
        }
        else
        {
            const glm::mat3 axes((*frame)[0], (*frame)[1], (*frame)[2]);
            const glm::mat3 unscaled(glm::normalize(axes[0]), glm::normalize(axes[1]),
                                     glm::normalize(axes[2]));
            oscSend(address, oscQuaternion(glm::normalize(glm::quat_cast(unscaled))));
        }
        return true;
    }
    if(address == "/avatar/region")
    {
        const auto handle = session_->agentRegion();
        const session::Region* region = handle ? session_->regionByHandle(*handle) : nullptr;
        if(!region || region->name.empty())
        {
            return false;
        }
        oscSend(address, {region->name});
        return true;
    }
    const auto global = agentGlobalPosition();
    if(!global)
    {
        return false;
    }
    if(address == "/avatar/global")
    {
        oscSend(address, oscVector(glm::vec3(*global)));
    }
    else if(address == "/avatar/position")
    {
        // In the region it's in (agentGlobalPosition found it).
        const uint64_t region = agentKey_ ? agentKey_->region : 0;
        const glm::dvec3 corner(static_cast<double>(region >> 32),
                                static_cast<double>(region & 0xFFFFFFFFu), 0.0);
        oscSend(address, oscVector(glm::vec3(*global - corner)));
    }
    else if(address == "/avatar/rotation")
    {
        const world::Object* me =
            agentKey_ ? world_->object(agentKey_->region, agentKey_->localId) : nullptr;
        if(!me || !avatars_ || !originHandle_)
        {
            return false;
        }
        const glm::mat3 axes(avatars_->rootFrame(*me, *world_, *originHandle_));
        oscSend(address, oscQuaternion(glm::normalize(glm::quat_cast(axes))));
    }
    else
    {
        return false;
    }
    return true;
}

void App::oscReport(double now)
{
    if(!osc_ || !session_ || !world_)
    {
        return;
    }
    for(const auto& [name, playing] : gestures_->takeChanges())
    {
        oscSend("/avatar/gesture/" + name, {int32_t{playing ? 1 : 0}});
    }
    constexpr double kInterval = 0.1;
    if(now - oscReported_.at < kInterval)
    {
        return;
    }
    oscReported_.at = now;
    if(const auto global = agentGlobalPosition();
       global && (!oscReported_.global || glm::distance(*global, *oscReported_.global) > 0.01))
    {
        oscReported_.global = global;
        oscAnswer("/avatar/global");
        oscAnswer("/avatar/position");
    }
    const world::Object* me =
        agentKey_ ? world_->object(agentKey_->region, agentKey_->localId) : nullptr;
    if(me && avatars_ && originHandle_)
    {
        const glm::quat q = glm::normalize(
            glm::quat_cast(glm::mat3(avatars_->rootFrame(*me, *world_, *originHandle_))));
        if(!oscReported_.rotation || std::abs(glm::dot(q, *oscReported_.rotation)) < 0.99999f)
        {
            oscReported_.rotation = q;
            oscAnswer("/avatar/rotation");
        }
    }
    const auto handle = session_->agentRegion();
    const session::Region* region = handle ? session_->regionByHandle(*handle) : nullptr;
    if(region && !region->name.empty() && region->name != oscReported_.region)
    {
        oscReported_.region = region->name;
        oscAnswer("/avatar/region");
    }
}

GestureActions App::gestureActions()
{
    GestureActions a;
    a.animate = [this](const Uuid& animation, bool start)
    {
        if(session_)
        {
            session_->animate(animation, start);
        }
    };
    a.sound = [this](const Uuid& sound)
    {
        const session::Region* main = session_ ? session_->mainRegion() : nullptr;
        const auto global = main ? agentGlobalPosition() : std::nullopt;
        if(!global)
        {
            return;
        }
        const glm::dvec3 corner(static_cast<double>(main->handle >> 32),
                                static_cast<double>(main->handle & 0xFFFFFFFFu), 0.0);
        const glm::vec3 at(*global - corner);
        session_->triggerSound(sound, {at.x, at.y, at.z});
    };
    a.say = [this](const std::string& text) { sayChat(text); };
    return a;
}

void App::updateGestures()
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(!login || !world_)
    {
        return;
    }
    // The login's active gestures, once; their names from the inventory.
    if(!gesturesLoaded_)
    {
        gesturesLoaded_ = true;
        std::vector<Gestures::Active> active;
        const llsd::Value& list = login->reply["gestures"];
        for(size_t i = 0; i < list.size(); i++)
        {
            Gestures::Active a{list[i]["item_id"].asUuid(), list[i]["asset_id"].asUuid(), {}};
            if(const inventory::Item* item = inventory_->item(a.item))
            {
                a.name = item->name;
            }
            active.push_back(std::move(a));
        }
        log::info("{} active gestures", active.size());
        gestures_->setActive(std::move(active), gestureActions());
    }
    for(const Gestures::Active& a : gestures_->active())
    {
        if(!a.name.empty())
        {
            continue;
        }
        if(const inventory::Item* item = inventory_->item(a.item))
        {
            gestures_->setName(a.item, item->name);
        }
        else if(ais_->available() && gestureNamesAsked_.insert(a.item).second)
        {
            ais_->fetchItem(a.item,
                            [this, id = a.item](bool, const inventory::Model::Merged&)
                            {
                                if(const inventory::Item* fetched = inventory_->item(id))
                                {
                                    gestures_->setName(id, fetched->name);
                                }
                            });
        }
    }
    // Our animations, as the simulator has them.
    std::unordered_set<Uuid> playing;
    if(const auto* list = world_->animations(login->agentId))
    {
        for(const world::PlayingAnimation& p : *list)
        {
            playing.insert(p.id);
        }
    }
    gestures_->update(static_cast<double>(SDL_GetTicksNS()) * 1e-9, playing, gestureActions());
}

void App::loadTerrainBlendRamp()
{
    // The official viewer's terrain blend ramp (CC-BY-SA artwork, see
    // assets/LICENSE-artwork.txt). Its decoder stores rows bottom-up, so the
    // first row it samples (v = 0) is the image's last row; ours are stored
    // top-down, hence the flip.
    auto ramp = image::textureFromJ2k(*j2kDecoder_, assets_embedded::kAlphaGradient2dJ2c);
    if(!ramp)
    {
        log::warn("couldn't decode the terrain blend ramp; using the generated one");
        return;
    }
    image::flipRows(*ramp);
    renderer_->setTerrainBlendRamp(*ramp);
}

void App::loadCloudTexture()
{
    // The official viewer's cloud particle (CC-BY-SA artwork, as above).
    const auto cloud = image::textureFromJ2k(*j2kDecoder_, assets_embedded::kCloudParticleJ2c);
    if(!cloud)
    {
        log::warn("couldn't decode the cloud particle; using the default one");
        return;
    }
    const image::TextureData* const data = &*cloud;
    auto uploaded = renderer_->uploadTextures({&data, 1}, true);
    if(!uploaded.empty())
    {
        objects_->setCloudTexture(std::move(uploaded.front()));
    }
}

void App::handleLoginAction(LoginAction action)
{
    switch(action.kind)
    {
    case LoginAction::Kind::None:
        break;
    case LoginAction::Kind::LogIn:
        // Destroy the old session first so its requests are cancelled before
        // the new one starts.
        endSession();
        session_ = std::make_unique<session::Session>(*http_, std::move(action.parameters));
        session_->setBandwidth(bandwidth_);
        // The world thread answers handshakes once it has the region's
        // object cache.
        session_->deferHandshakeReplies();
        worldThread_ = std::make_unique<world::WorldThread>(diskCache_.get());
        world_ = worldThread_->snapshot();
        break;
    case LoginAction::Kind::LogOut:
        if(session_)
        {
            session_->requestLogout(); // update() destroys it once it's done
        }
        break;
    }
}

int App::run()
{
    while(running_)
    {
        SDL_Event event;
        while(SDL_PollEvent(&event))
        {
            // A key for the Settings tab's Keys (Change or Add pressed):
            // before anything else has it, Escape included.
            if(event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && mainMenu_ &&
               mainMenu_->isOpen() && mainMenu_->settings().capturing())
            {
                const SDL_Scancode key = event.key.scancode;
                mainMenu_->settings().capture(KeyBindings::name(key), key == SDL_SCANCODE_ESCAPE,
                                              key == SDL_SCANCODE_BACKSPACE ||
                                                  key == SDL_SCANCODE_DELETE);
                capturedKey_ = key;
                continue;
            }
            if(event.type == SDL_EVENT_KEY_UP && capturedKey_ == event.key.scancode)
            {
                capturedKey_.reset();
                continue;
            }
            // ImGui (the debug windows) first, then the main menu.
            const bool imguiConsumed = ui_->processEvent(event);
            const bool uiConsumed =
                imguiConsumed || loginScreenEvent(event) || panelTypingEvent(event) ||
                mediaKeyEvent(event) || scriptDialogEvent(event) || cameraEvent(event) ||
                profilePageEvent(event) || mainMenuEvent(event) || mediaWheelEvent(event);
            const bool releasing = event.type == SDL_EVENT_MOUSE_BUTTON_UP;
            // A free cursor (first person) points; it doesn't turn the view.
            const bool pointing =
                event.type == SDL_EVENT_MOUSE_MOTION && camera_.firstPerson() && !mouseCaptured();
            // In a headset the desktop's mouse leaves the view alone (moving,
            // its wheel, its buttons): the cursor's free for the desktop.
            const bool mouse = event.type == SDL_EVENT_MOUSE_MOTION ||
                               event.type == SDL_EVENT_MOUSE_WHEEL ||
                               event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                               event.type == SDL_EVENT_MOUSE_BUTTON_UP;
            const bool headsetView = headset_ && headset_->running();
            if((!uiConsumed || releasing) && !pointing && !(mouse && headsetView))
            {
                camera_.handleEvent(event);
            }
            // The window losing the mouse: a button's release may not come.
            if(event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
            {
                camera_.stopDragging();
            }
            syncDragCapture();
            if(!uiConsumed && !ImGui::GetIO().WantCaptureKeyboard)
            {
                agent_.handleEvent(event);
            }
            voiceKeyEvent(event, uiConsumed);
            // First person (M: the official viewer's mouselook key).
            if(event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
               keyBindings_.is(KeyAction::FirstPerson, event.key.scancode) && !uiConsumed &&
               !ImGui::GetIO().WantCaptureKeyboard)
            {
                setFirstPerson(!camera_.firstPerson());
            }
            // The left button does what clicking what the pointer's on
            // does (primaryPress). In first person (and in a headset) the
            // buttons go through the VR controls each frame
            // (updateControls).
            if(!camera_.firstPerson())
            {
                if(event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                   event.button.button == SDL_BUTTON_LEFT && !uiConsumed)
                {
                    // With Alt the press is the camera's (focus, then drag).
                    if(camera_.altDragging())
                    {
                        altFocus(event.button.x, event.button.y);
                    }
                    else
                    {
                        primaryPress();
                    }
                }
                if(event.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                   event.button.button == SDL_BUTTON_LEFT)
                {
                    primaryRelease();
                }
            }

            // The snapshot camera: out or away, and its shutter.
            if(event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && !uiConsumed)
            {
                if(keyBindings_.is(KeyAction::Camera, event.key.scancode))
                {
                    toggleCamera();
                }
                else if(keyBindings_.is(KeyAction::Shutter, event.key.scancode))
                {
                    snapshot_.shutter(
                        static_cast<double>(SDL_GetTicksNS()) * 1e-9,
                        SnapshotCamera::timerFrom(settings_->get(setting::kCameraTimer)));
                }
            }
            // Recenter: the headset's origin where the head is now.
            if(headset_ && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
               keyBindings_.is(KeyAction::Recenter, event.key.scancode) && !uiConsumed)
            {
                headset_->recenter();
            }
            if(event.type == SDL_EVENT_QUIT)
            {
                running_ = false;
            }
            if(event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
               event.window.windowID == SDL_GetWindowID(window_.get()))
            {
                running_ = false;
            }
        }

        // A page with the keyboard: text input on (the window's), off again
        // after (unless one of our pages types).
        if(media_->focused() != mediaTextInput_)
        {
            mediaTextInput_ = media_->focused();
            if(mediaTextInput_)
            {
                SDL_StartTextInput(window_.get());
            }
            else if(!typingOnPage())
            {
                SDL_StopTextInput(window_.get());
            }
        }
        // In a headset: a text field on it taking the keyboard opens ours.
        if(media_->editingTaken() != mediaEditingSeen_)
        {
            mediaEditingSeen_ = media_->editingTaken();
            if(headset_ && headset_->running() && media_->editing())
            {
                keyboardForDialog_.reset();
                keyboardForPurchase_.reset();
                keyboardForChat_.reset();
                keyboardForSetting_.reset();
                controls_.openKeyboard();
                keyboardForMedia_ = true;
            }
        }

        profile_.beginFrame();
        // Keep the session going even while minimized.
        updateSession();
        updateRlv();
        logChat();
        updateVoice();
        updateOsc();
        updateGestures();
        updateMainMenu();
        // Settings changed (the Settings tab, the Media tab's volume): in
        // effect now, and saved a moment later.
        applySettings(settings_->takeChanged());
        settings_->saveIfChanged(static_cast<double>(SDL_GetTicks()) / 1000.0);
        profile_.mark(FrameProfile::Session);

        // The headset's news (its session starting, stopping, ending).
        if(headset_)
        {
            headset_->poll();
            if(headset_->ended())
            {
                log::info("the headset's session is over; on the screen only");
                headset_.reset();
            }
        }
        const bool headsetRunning = headset_ && headset_->running();
        if(!headsetRunning && SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_MINIMIZED)
        {
            SDL_Delay(10);
            continue;
        }

        textureBrowser_->update();
        textures_->update();
        profile_.mark(FrameProfile::Textures);
        const uint64_t now = SDL_GetTicksNS();
        // The keys aren't the avatar's or the camera's while a page's text
        // field has them.
        const bool keyboardFree = !ImGui::GetIO().WantCaptureKeyboard && !typingOnPage();
        updateLobby();
        if(!session_)
        {
            // Logged out: the home scene's assets (if it's shown).
            setViewerAssetUrl(homeShown() ? home_->assetUrl : std::string());
        }
        // With an avatar of ours the keys move it; without one (the lobby,
        // the home scene) they move the camera.
        const bool embodied = session_ && world_ && originHandle_;
        if(keyboardFree && !embodied)
        {
            camera_.update(static_cast<float>(now - lastFrameTicks_) * 1e-9f);
        }
        camera_.animate(static_cast<float>(now - lastFrameTicks_) * 1e-9f);
        syncDragCapture();
        const float yawBefore = agent_.yaw();
        agent_.update(static_cast<float>(now - lastFrameTicks_) * 1e-9f, keyboardFree);
        if(embodied && !camera_.firstPerson() && !(headset_ && headset_->running()) &&
           !fixedCamera_)
        {
            // The camera stays behind the avatar as it turns; moving it
            // after the mouse moved the camera off it (panned, an Alt
            // focus) glides it back behind it.
            namespace control = session::control;
            constexpr uint32_t kMoving = control::kAtPos | control::kAtNeg | control::kLeftPos |
                                         control::kLeftNeg | control::kUpPos | control::kUpNeg |
                                         control::kYawPos | control::kYawNeg;
            if(camera_.offAvatar())
            {
                if((agent_.controlFlags() & kMoving) != 0 && !camera_.dragging())
                {
                    cameraBehindAgent();
                }
            }
            else
            {
                if(const float turned = std::remainder(agent_.yaw() - yawBefore, 360.0f);
                   turned != 0.0f)
                {
                    camera_.turn(turned);
                }
                // Following it: turning the camera with the right button
                // turns the avatar too, so it walks the way the camera
                // looks. (Off it, the keys bring the camera back behind the
                // avatar first, the avatar keeping its heading.)
                if(camera_.turning())
                {
                    agent_.setYaw(camera_.yaw());
                }
            }
        }
        constexpr size_t kFrameHistory = 240;
        if(frameTimes_.size() >= kFrameHistory)
        {
            frameTimes_.erase(frameTimes_.begin());
        }
        frameTimes_.push_back(static_cast<float>(now - lastFrameTicks_) * 1e-6f);
        lastFrameTicks_ = now;
        logMemory(now);
        // --stereo-benchmark: what both eyes cost, every few seconds.
        // The same for the headset.
        if((stereoSize_ > 0 || headsetRunning) && now - stereoLoggedTicks_ > 5'000'000'000ull &&
           !frameTimes_.empty())
        {
            stereoLoggedTicks_ = now;
            float total = 0.0f;
            for(const float ms : frameTimes_)
            {
                total += ms;
            }
            const float average = total / static_cast<float>(frameTimes_.size());
            const FrameProfile::Times stages = profile_.average();
            float cpu = 0.0f;
            for(size_t i = 0; i < stages.size(); i++)
            {
                const bool waiting = i == FrameProfile::Acquire || i == FrameProfile::HeadsetWait ||
                                     i == FrameProfile::HeadsetEnd;
                cpu += waiting ? 0.0f : stages[i];
            }
            const auto o = objects_->stats();
            log::info("stereo {}x{} per eye: {:.1f} FPS, {:.2f} ms a frame, {:.2f} ms CPU, "
                      "{:.2f} ms waiting for the GPU; {}; prims drawn {} ({} kept), {} culled, "
                      "{} faces, {} particles from {} sources",
                      headsetRunning ? headsetSize_.x : stereoSize_,
                      headsetRunning ? headsetSize_.y : stereoSize_, 1000.0f / average, average,
                      cpu, stages[FrameProfile::Acquire], FrameProfile::describe(stages), o.drawn,
                      o.reused, o.culled, o.faces, o.particles, o.particleSources);
            // Frames that missed the headset's (late by more than a
            // quarter of one), and the slowest's stages.
            const auto late =
                std::ranges::count_if(frameTimes_, [&](float ms) { return ms > average * 1.25f; });
            log::info("  {} of the last {} frames late; slowest: {}", late, frameTimes_.size(),
                      FrameProfile::describe(profile_.worst()));
        }
        // --dump-avatar: asks for its attachments' names a while before.
        if(!dumpAvatar_.empty() && !dumped_ && world_)
        {
            const float seconds = static_cast<float>(now - startTicks_) * 1e-9f;
            const auto target = dumpTarget();
            const world::Object* avatar =
                target ? world_->object(target->region, target->localId) : nullptr;
            if(avatar && session_ && seconds >= dumpAt_ - 10.0f)
            {
                for(const auto& [key, o] : world_->objects())
                {
                    if(o.parentId == avatar->localId && o.region == avatar->region)
                    {
                        objectProperties_.get(*session_, o.region, o.localId, o.id);
                    }
                }
            }
            if(seconds >= dumpAt_)
            {
                dumped_ = true;
                if(avatar)
                {
                    dumpAvatar(*avatar);
                }
                else
                {
                    log::warn("dump: no avatar '{}' in view", dumpAvatar_);
                }
            }
        }
        // --click-at: press at the given time, let go a moment later.
        if(clickAt_ && !clickedTicks_ && static_cast<float>(now - startTicks_) * 1e-9f >= *clickAt_)
        {
            pressPointer();
            clickedTicks_ = now;
        }
        else if(clickedTicks_ && now - clickedTicks_ > 200'000'000ull && session_)
        {
            releasePointer();
        }
        // --say: typing, then saying it.
        if(!say_.empty() && session_ && said_ < 2)
        {
            const float seconds = static_cast<float>(now - startTicks_) * 1e-9f;
            if(said_ == 0 && seconds >= sayAt_ - 3.0f)
            {
                session_->say({}, 0, ChatType::StartTyping);
                said_ = 1;
            }
            else if(said_ == 1 && seconds >= sayAt_)
            {
                session_->say({}, 0, ChatType::StopTyping);
                session_->say(say_);
                said_ = 2;
            }
        }
        if(!screenshotPath_.empty() && !screenshotRequested_ &&
           static_cast<float>(now - startTicks_) * 1e-9f >= screenshotDelay_)
        {
            renderer_->requestScreenshot();
            screenshotRequested_ = true;
        }

        // The headset's next frame: waiting for it sets the pace, and the
        // scene is built for the eyes' poses it predicts.
        profile_.mark(FrameProfile::Textures);
        headsetFrame_ = headsetRunning ? headset_->beginFrame() : std::nullopt;
        if(headsetFrame_)
        {
            headsetSize_ = {headsetFrame_->width, headsetFrame_->height};
            const xr::HeadsetFrame& f = *headsetFrame_;
            const glm::vec3 look = f.head.orientation * glm::vec3(1.0f, 0.0f, 0.0f);
            vr_.headYaw = glm::degrees(std::atan2(look.y, look.x));
            // The right stick turns (VrTurning), the left one walks.
            // Not a hand whose stick points at the radial menu or scrolls
            // the main menu.
            const std::optional<int> menuHand = controls_.menuPointer();
            auto onPage = [&](size_t hand)
            { return controls_.pageOpen() && controlsPointed_[hand].onControls; };
            // The main hand turns (and jumps and crouches), the other walks.
            const size_t main = controllerBindings_.mainHand();
            const size_t off = controllerBindings_.offHand();
            const auto mainIndex = static_cast<int>(main);
            const auto offIndex = static_cast<int>(off);
            const float turn = menuHand == mainIndex || onPage(main) ? 0.0f : f.hands[main].stick.x;
            const uint64_t turnTicks = SDL_GetTicksNS();
            camera_.turn(
                vr_.turning.update(turn, static_cast<float>(turnTicks - vr_.turnTicks) * 1e-9f));
            vr_.turnTicks = turnTicks;
            // The main stick clicked: recenter (as the key).
            if(f.hands[main].stickClick && !vr_.recentering)
            {
                headset_->recenter();
                hudFollow_.recenter();
            }
            vr_.recentering = f.hands[main].stickClick;
            glm::vec2 walk =
                menuHand == offIndex || onPage(off) ? glm::vec2(0.0f) : f.hands[off].stick;
            // One controller (the main one): its stick pushed up walks
            // forward too, as it still turns.
            constexpr float kWalkPush = 0.5f;
            if(f.hands[main].tracked && !f.hands[off].tracked && menuHand != mainIndex &&
               !onPage(main) && f.hands[main].stick.y > kWalkPush)
            {
                walk = glm::vec2(0.0f, f.hands[main].stick.y);
            }
            agent_.setStick(walk);
            // Both controllers: the main stick up jumps, down crouches
            // (flying, up and down); or the free inputs that do.
            updateVrButtons(f);
            float rise =
                f.hands[0].tracked && f.hands[1].tracked && menuHand != mainIndex && !onPage(main)
                    ? f.hands[main].stick.y
                    : 0.0f;
            rise = vrButtons_.isHeld(ButtonAction::Jump)     ? 1.0f
                   : vrButtons_.isHeld(ButtonAction::Crouch) ? -1.0f
                                                             : rise;
            agent_.setRise(rise);
            vr_.walking = glm::length(walk) > 0.5f;
            centerWhileMoving(f);
        }
        else
        {
            agent_.setStick(glm::vec2(0.0f));
            agent_.setRise(0.0f);
            vr_.placed = false;
        }
        profile_.mark(FrameProfile::HeadsetWait);
        // The scene before the swapchain: building it overlaps the GPU
        // finishing earlier frames.
        buildScene(scene_);
        ui_->beginFrame();
        drawUi();
        ui_->endFrame();
        profile_.mark(FrameProfile::Ui);

        if(headsetFrame_)
        {
            // The eyes into the headset's images, the left one in the
            // window (when it has an image free), the UI over it.
            const bool windowShown =
                !(SDL_GetWindowFlags(window_.get()) &
                  (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED));
            if(auto frame = renderer_->beginFrame(false, windowShown))
            {
                profile_.mark(FrameProfile::Acquire);
                xr::HeadsetFrame& h = *headsetFrame_;
                if(loginScreenShown())
                {
                    loginScreen_->render(frame->commands); // before the panel shows it
                }
                if(boards_ && homeShown())
                {
                    boards_->render(frame->commands);
                }
                else if(mainMenu_ && mainMenu_->isOpen())
                {
                    mainMenu_->render(frame->commands); // before the panel shows it
                }
                if(profilePage_ && profilePage_->isOpen())
                {
                    profilePage_->render(frame->commands);
                }
                if(dialogPage_ && noticeWaiting())
                {
                    dialogPage_->render(frame->commands);
                }
                if(cameraPage_ && snapshot_.isOpen())
                {
                    cameraPage_->render(frame->commands);
                }
                if(minimapShown_)
                {
                    minimapPage_->render(frame->commands);
                }
                if(h.render)
                {
                    renderer_->drawEyes(*frame, scene_, eyeCameras_, h.width, h.height);
                }
                else if(snapshot_.isOpen() && snapshot_.desktopView())
                {
                    // Streaming on with the headset off: its view still drawn.
                    renderer_->drawSnapshot(*frame, scene_);
                }
                else if(frame->target)
                {
                    // The headset not drawing (taken off, or the runtime
                    // showing its own): the window goes on as the desktop
                    // view (the scene's from the eyes), not the last eye
                    // image held, as if it had frozen.
                    renderer_->drawScene(*frame, scene_);
                }
                // The window as the snapshot camera's (to stream).
                if(snapshot_.isOpen() && snapshot_.desktopView())
                {
                    renderer_->drawSnapshotOver(*frame);
                }
                if(frame->target)
                {
                    ui_->record(*frame);
                }
                profile_.mark(FrameProfile::Render);
                // Only now the headset's images (once the last frame has
                // ended: all the above was done meanwhile).
                if(h.render && headset_->acquireImages(h))
                {
                    profile_.mark(FrameProfile::HeadsetEnd);
                    std::optional<render::Renderer::Vignette> vignette;
                    if(const auto shape = vr_.vignette.shape())
                    {
                        vignette = render::Renderer::Vignette{shape->inner, shape->outer};
                    }
                    renderer_->copyEyes(*frame, h.targets, h.format, vignette);
                }
            }
            renderer_->endFrame();
            profile_.mark(FrameProfile::Submit);
            headset_->endFrame(); // after the eyes' commands are submitted; returns at once
            profile_.mark(FrameProfile::HeadsetEnd);
            headsetFrame_.reset();
        }
        else if(auto frame = renderer_->beginFrame())
        {
            profile_.mark(FrameProfile::Acquire);
            if(loginScreenShown())
            {
                loginScreen_->render(frame->commands);
            }
            if(boards_ && homeShown())
            {
                boards_->render(frame->commands);
            }
            else if(mainMenu_ && mainMenu_->isOpen())
            {
                mainMenu_->render(frame->commands);
            }
            if(profilePage_ && profilePage_->isOpen())
            {
                profilePage_->render(frame->commands);
            }
            if(dialogPage_ && noticeWaiting())
            {
                dialogPage_->render(frame->commands);
            }
            if(cameraPage_ && snapshot_.isOpen())
            {
                cameraPage_->render(frame->commands);
            }
            if(minimapShown_)
            {
                minimapPage_->render(frame->commands);
            }
            if(stereoSize_ > 0)
            {
                renderer_->drawStereo(*frame, scene_, stereoSize_, 0.064f);
            }
            else
            {
                renderer_->drawScene(*frame, scene_);
            }
            // The window as the snapshot camera's (to stream), the pages
            // still over it (and a screenshot being made, the same).
            if(snapshot_.isOpen() && snapshot_.desktopView())
            {
                renderer_->drawSnapshotOver(*frame);
                if(SDL_GPUTexture* shot = renderer_->screenshotImage())
                {
                    renderer_->drawSnapshotOver(
                        {frame->commands, shot, frame->width, frame->height});
                }
            }
            // The page over the window, and over a screenshot being made.
            const gui::Surface* over = nullptr;
            glm::vec4 rect(0.0f);
            if(mainMenuOverWindow())
            {
                over = &mainMenu_->surface();
                rect = mainMenuRect();
            }
            auto drawOver = [&](const gui::Surface& page, const glm::vec4& at)
            {
                gui_->drawOver(frame->commands, frame->target, {frame->width, frame->height}, page,
                               at);
                if(SDL_GPUTexture* shot = renderer_->screenshotImage())
                {
                    gui_->drawOver(frame->commands, shot, {frame->width, frame->height}, page, at);
                }
            };
            if(over)
            {
                drawOver(*over, rect);
            }
            // Someone's profile, over that.
            if(profileOverWindow())
            {
                drawOver(profilePage_->surface(), profileRect());
            }
            // What a script asks, over that.
            if(dialogOverWindow())
            {
                drawOver(dialogPage_->surface(), dialogRect());
            }
            // The minimap, in the top left.
            if(minimapShown_ && !loginScreenShown())
            {
                drawOver(minimapPage_->surface(), minimapRect());
            }
            // The snapshot camera's page, in the bottom right.
            if(cameraOverWindow())
            {
                drawOver(cameraPage_->surface(), cameraRect());
            }
            ui_->record(*frame);
            profile_.mark(FrameProfile::Render);
            renderer_->endFrame();
        }
        else
        {
            renderer_->endFrame();
        }
        profile_.mark(FrameProfile::Submit);
        profile_.endFrame();

        if(auto shot = renderer_->takeScreenshot())
        {
            if(image::writePng(screenshotPath_, *shot))
            {
                log::info("screenshot saved to {}", screenshotPath_.string());
                if(!frameTimes_.empty())
                {
                    float total = 0.0f;
                    float worst = 0.0f;
                    for(const float ms : frameTimes_)
                    {
                        total += ms;
                        worst = std::max(worst, ms);
                    }
                    const float average = total / static_cast<float>(frameTimes_.size());
                    log::info("frames: {:.1f} FPS, {:.2f} ms average, {:.2f} ms worst (last {})",
                              1000.0f / average, average, worst, frameTimes_.size());
                    log::info("frame stages, average: {}",
                              FrameProfile::describe(profile_.average()));
                    log::info("frame stages, slowest frame: {}",
                              FrameProfile::describe(profile_.worst()));
                }
                if(world_)
                {
                    const auto o = objects_->stats();
                    const auto m = meshes_->stats();
                    const auto t = textures_->stats();
                    log::info(
                        "avatars: {}; objects: {} drawn ({} mesh), {} faces; mesh assets: {} "
                        "known, {} "
                        "levels ready ({} from disk), {} failed; textures: {} resident, {} failed",
                        avatars_ ? avatars_->drawn() : size_t{0}, o.drawn, o.meshObjects, o.faces,
                        m.meshes, m.lodsReady, m.diskHits, m.failed, t.resident, t.failed);
                    log::info("trees drawn: {}; grass drawn: {}", trees_->stats().trees,
                              trees_->stats().grass);
                    log::info("rigged meshes drawn: {}; skipped objects: {}; out of view: {}; "
                              "animated objects: {}",
                              o.palettes, o.skipped, o.culled,
                              avatars_ ? avatars_->animatedObjects() : size_t{0});
                    const auto& sd = renderer_->shadowDraws();
                    log::info("shadow casters drawn per cascade: {} {} {} {}", sd[0], sd[1], sd[2],
                              sd[3]);
                    log::info("local lights: {} in range, {} used", scene_.lights.size(),
                              renderer_->lightsUsed());
                    log::info(
                        "HUD attachments: {} faces",
                        std::ranges::count_if(scene_.objects, [](const auto& d) { return d.hud; }));
                    log::info("reflection probes: {} local, {} captured, {} in use",
                              scene_.probes.size(), renderer_->probesCaptured(),
                              renderer_->probesUsed());
                    const auto lm = legacyMaterials_->stats();
                    log::info("legacy materials: {} ready, {} loading, {} missing", lm.ready,
                              lm.loading, lm.missing);
                    {
                        const auto ms = materials_->stats();
                        size_t withMaterials = 0;
                        size_t withOverrides = 0;
                        for(const auto& [key, object] : world_->objects())
                        {
                            if(!object.materials.empty() && withMaterials < 3)
                            {
                                log::info("PBR object {} at ({:.1f}, {:.1f}, {:.1f}), {} faces",
                                          object.id.toString(), object.position.x,
                                          object.position.y, object.position.z,
                                          object.materials.size());
                            }
                            withMaterials += !object.materials.empty();
                            withOverrides += world_->materialOverrides(key) != nullptr;
                        }
                        const auto& counts = session_->messageCounts();
                        const auto gsm = counts.find("GenericStreamingMessage");
                        log::info("GenericStreamingMessage received: {}",
                                  gsm == counts.end() ? 0 : gsm->second);
                        log::info("PBR: {} objects with materials, {} with overrides; {} faces "
                                  "drawn; materials {} ready, {} loading, {} failed",
                                  withMaterials, withOverrides, o.pbrFaces, ms.ready, ms.loading,
                                  ms.failed);
                    }
                    const auto c = worldThread_->cacheStats();
                    log::info("object cache: {} hits, {} misses, {} objects stored", c.hits,
                              c.misses, c.stored);
                    if(animations_)
                    {
                        const auto a = animations_->stats();
                        log::info("animations: {} ready, {} loading, {} failed", a.ready, a.loading,
                                  a.failed);
                    }
                    for(const auto& [key, object] : world_->objects())
                    {
                        if(object.type == world::ObjectType::Avatar)
                        {
                            log::info("avatar {} at ({:.1f}, {:.1f}, {:.1f})", object.id.toString(),
                                      object.position.x, object.position.y, object.position.z);
                        }
                        else if(object.animatedMesh && object.parentId == 0)
                        {
                            log::info("animated object {} at ({:.1f}, {:.1f}, {:.1f}), {} playing",
                                      object.id.toString(), object.position.x, object.position.y,
                                      object.position.z,
                                      world_->animations(object.id)
                                          ? world_->animations(object.id)->size()
                                          : size_t{0});
                        }
                    }
                }
            }
            else
            {
                log::error("couldn't write {}", screenshotPath_.string());
            }
            running_ = false;
        }
    }
    log::info("shutdown: the main loop ended");
    logOutBeforeExit();
    return 0;
}

void App::updateSession()
{
    if(!session_)
    {
        return;
    }
    // The keys read last frame, so update() sends them now rather than a
    // frame later. (Set again below, with the yaw this frame gives it.)
    if(originHandle_ && session_->agentRegion())
    {
        session_->setControls(agent_.controlFlags(), agent_.bodyRotation());
    }
    session_->update();

    // What the main menu wants of the map (people in places).
    if(session_->state() == session::SessionState::Connected)
    {
        const auto wanted = population_.requests(GridPopulation::Clock::now());
        for(const std::string& region : wanted.regions)
        {
            session_->requestMapRegion(region);
        }
        for(const uint64_t region : wanted.agents)
        {
            session_->requestAgentLocations(region);
        }
        // And of the regions around us (Home's map).
        if(const auto range = regionMap_ ? regionMap_->takeRequest() : std::nullopt)
        {
            session_->requestMapBlocks(range->minX, range->minY, range->maxX, range->maxY);
        }
        // And of the regions in the world map's view, and one looked for.
        if(worldMap_)
        {
            for(const MapView::Range& r : worldMap_->takeRequests())
            {
                session_->requestMapBlocks(r.minX, r.minY, r.maxX, r.maxY);
            }
        }
        if(mainMenu_)
        {
            if(const auto name = mainMenu_->worldMap().takeSearch())
            {
                session_->requestMapRegion(*name);
            }
            // --map-destination, once in the world.
            if(!mapDestinationAtStart_.empty() && session_->login())
            {
                if(const auto where = session::parseLocation(mapDestinationAtStart_))
                {
                    showMapDestination("A test", where->region,
                                       glm::dvec3(where->x, where->y, where->z));
                }
                mapDestinationAtStart_.clear();
            }
            // --search KIND:TEXT, once in the world.
            if(!searchAtStart_.empty() && session_->login())
            {
                const size_t colon = searchAtStart_.find(':');
                const auto kind = Search::kindFrom(searchAtStart_.substr(0, colon));
                Search& target = kind == Search::Kind::People ? peopleSearch_ : directory_;
                target.find(kind.value_or(Search::Kind::Places),
                            colon == std::string::npos ? std::string()
                                                       : searchAtStart_.substr(colon + 1),
                            maturityPreference(*session_->login()),
                            static_cast<double>(SDL_GetTicksNS()) * 1e-9);
                searchAtStart_.clear();
            }
            // An object's contents (click action Open).
            updateContents();
            // Explore's search: what to look for, what's chosen, groups
            // to join.
            // People, Search: a name looked for.
            if(const auto name = mainMenu_->people().takeSearch())
            {
                peopleSearch_.find(Search::Kind::People, *name, "g", callNow());
            }
            if(const auto query = peopleSearch_.takeQuery())
            {
                peopleSearch_.sent(
                    session_->searchDirectory(query->text, query->flags, query->start));
            }
            if(const auto query = directory_.takeQuery())
            {
                directory_.sent(
                    query->kind == Search::Kind::Places
                        ? session_->searchPlaces(query->text, query->flags, query->start)
                        : session_->searchDirectory(query->text, query->flags, query->start));
            }
            if(const auto details = directory_.takeDetails())
            {
                switch(details->kind)
                {
                case Search::Kind::Places:
                    session_->requestParcelInfo(details->id);
                    break;
                case Search::Kind::Events:
                    session_->requestEventInfo(details->event);
                    break;
                case Search::Kind::Groups:
                    session_->requestGroupProfile(details->id);
                    break;
                case Search::Kind::People:
                    break; // (their card's)
                }
            }
            if(const auto join = mainMenu_->search().takeJoin())
            {
                log::info("joining a group{}",
                          join->fee > 0 ? std::format(" for L${}", join->fee) : std::string());
                session_->joinGroup(join->group);
            }
        }
        // And of the parcel we're on.
        const auto parcel = parcel_.requests();
        session_->requestGroupNames(parcel.groups);
        if(parcel.estate)
        {
            session_->requestEstateCovenant();
        }
    }

    // Instant messages' requests (what came while away, chats joined).
    ims_->update(*session_);
    for(const auto& m : ims_->takeOfflineFromObjects())
    {
        objectMessage(m);
    }
    // Offers that came while away, and answers by capability.
    for(const auto& m : ims_->takeOfflineOthers())
    {
        if(!offers_->handle(m, 0))
        {
            log::info("saved message of a kind not handled yet (dialog {}) from '{}'",
                      static_cast<int>(m.MessageBlock.Dialog),
                      protocol::toString(m.MessageBlock.FromAgentName));
        }
    }
    offers_->update(*session_);

    // Events for us (the parcel we're on).
    session_->drainRegionEvents(regionEvents_);
    for(const session::RegionEvent& e : regionEvents_)
    {
        if(e.name == "ParcelProperties")
        {
            parcel_.parcelProperties(e.regionHandle, session_->agentRegion().value_or(0), e.body);
            if(const auto& p = parcel_.parcel())
            {
                parcelSounds_.agentParcel(parcel_.region(), p->bitmap,
                                          p->has(parcel_flags::kSoundLocal));
            }
        }
        else if(e.name == "AgentGroupDataUpdate")
        {
            // Our groups (for RLV's @setgroup).
            groups_.clear();
            const llsd::Value& list = e.body["GroupData"];
            for(size_t i = 0; i < list.size(); i++)
            {
                groups_.emplace_back(list[i]["GroupID"].asUuid(), list[i]["GroupName"].asString());
            }
        }
        else if(e.name == "ChatterBoxInvitation" && session_->login())
        {
            // A call (to answer); or a group or ad-hoc chat's first message:
            // joined (accepted). Calls aren't shown while voice is off.
            if(!e.body["voice"].isUndefined())
            {
                if(voice_->enabled())
                {
                    calls_.invited(e.body, callNow());
                }
            }
            else
            {
                ims_->invitation(e.body, session_->login()->agentId,
                                 std::chrono::system_clock::now());
            }
        }
        else if(e.name == "ChatterBoxSessionStartReply")
        {
            // A chat we started (a group's, for its call).
            calls_.sessionStarted(e.body["session_id"].asUuid(), callNow());
        }
    }

    // Messages go to the world thread; this frame reads its latest snapshot
    // (the previous one is released over there).
    session_->drainRegionMessages(regionMessages_);
    for(auto& m : regionMessages_)
    {
        if(m.kind == session::RegionMessage::Kind::RegionRemoved)
        {
            worldThread_->postRegionRemoved(m.regionHandle);
            nearby_.removeRegion(m.regionHandle);
            parcelSounds_.removeRegion(m.regionHandle);
        }
        else if(m.event.is<protocol::msg::ParcelOverlay>())
        {
            if(const auto o = m.event.decode<protocol::msg::ParcelOverlay>())
            {
                parcelSounds_.overlay(m.regionHandle, o->ParcelData.SequenceID, o->ParcelData.Data);
            }
        }
        else if(m.event.is<protocol::msg::CoarseLocationUpdate>())
        {
            const auto update = m.event.decode<protocol::msg::CoarseLocationUpdate>();
            if(const auto* login = session_->login(); update && login)
            {
                nearby_.update(m.regionHandle, *update, login->agentId);
            }
        }
        else if(m.event.is<protocol::msg::OnlineNotification>() ||
                m.event.is<protocol::msg::OfflineNotification>())
        {
            const bool online = m.event.is<protocol::msg::OnlineNotification>();
            std::vector<Uuid> ids;
            if(online)
            {
                if(const auto n = m.event.decode<protocol::msg::OnlineNotification>())
                {
                    for(const auto& b : n->AgentBlock)
                    {
                        ids.push_back(b.AgentID);
                    }
                }
            }
            else if(const auto n = m.event.decode<protocol::msg::OfflineNotification>())
            {
                for(const auto& b : n->AgentBlock)
                {
                    ids.push_back(b.AgentID);
                }
            }
            friends_.setOnline(ids, online);
        }
        else if(m.event.is<protocol::msg::ChangeUserRights>())
        {
            const auto change = m.event.decode<protocol::msg::ChangeUserRights>();
            if(const auto* login = session_->login(); change && login)
            {
                friends_.rightsChanged(*change, login->agentId);
            }
        }
        else if(m.event.is<protocol::msg::TerminateFriendship>())
        {
            if(const auto ended = m.event.decode<protocol::msg::TerminateFriendship>())
            {
                log::info("a friendship ended");
                friends_.remove(ended->ExBlock.OtherID);
            }
        }
        else if(m.event.is<protocol::msg::ObjectProperties>())
        {
            objectProperties_.handle(*session_, m.regionHandle, m.event);
            // (as they are now: a purchase under way waits for them)
            if(const auto props = m.event.decode<protocol::msg::ObjectProperties>())
            {
                const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
                for(const auto& b : props->ObjectData)
                {
                    purchases_.properties(b.ObjectID, protocol::toString(b.Name), b.OwnerID,
                                          b.GroupID, b.SaleType, b.SalePrice, now);
                }
            }
        }
        else if(m.event.is<protocol::msg::PayPriceReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::PayPriceReply>())
            {
                std::vector<int32_t> buttons;
                for(const auto& b : reply->ButtonData)
                {
                    buttons.push_back(b.PayButton);
                }
                purchases_.payPrices(reply->ObjectData.ObjectID, reply->ObjectData.DefaultPayPrice,
                                     buttons, static_cast<double>(SDL_GetTicksNS()) * 1e-9);
            }
        }
        else if(m.event.is<protocol::msg::EconomyData>())
        {
            // What uploading costs (a photo's).
            if(const auto economy = m.event.decode<protocol::msg::EconomyData>();
               economy && economy->Info.PriceUpload >= 0)
            {
                uploadPrice_ = economy->Info.PriceUpload;
            }
        }
        else if(m.event.is<protocol::msg::MoneyBalanceReply>())
        {
            // (the session keeps the balance) A transaction's outcome.
            if(const auto reply = m.event.decode<protocol::msg::MoneyBalanceReply>();
               reply && !reply->MoneyData.TransactionID.isNull())
            {
                purchases_.transaction(reply->MoneyData.TransactionSuccess,
                                       reply->TransactionInfo.Amount,
                                       protocol::toString(reply->MoneyData.Description));
            }
        }
        else if(m.event.is<protocol::msg::AlertMessage>() ||
                m.event.is<protocol::msg::AgentAlertMessage>())
        {
            // The region telling us something (or refusing a purchase).
            std::string text;
            if(const auto alert = m.event.decode<protocol::msg::AlertMessage>())
            {
                text = protocol::toString(alert->AlertData.Message);
                if(text.empty() && !alert->AlertInfo.empty())
                {
                    text = protocol::toString(alert->AlertInfo[0].Message);
                }
            }
            else if(const auto agentAlert = m.event.decode<protocol::msg::AgentAlertMessage>())
            {
                text = protocol::toString(agentAlert->AlertData.Message);
            }
            // The region about to restart (its alert's notice names it).
            bool restart = false;
            if(const auto alert = m.event.decode<protocol::msg::AlertMessage>())
            {
                for(const auto& info : alert->AlertInfo)
                {
                    restart =
                        restart || protocol::toString(info.Message).starts_with("RegionRestart");
                }
            }
            if(sounds_ && (restart || !text.empty()))
            {
                sounds_->ui(restart ? SoundManager::UiSound::Restart
                                    : SoundManager::UiSound::Alert);
            }
            if(!text.empty())
            {
                log::info("the region says: {}", text);
                purchases_.alert(text);
                localChat_.handle(ChatSource::System, ChatType::Normal, 1, Uuid(), Uuid(),
                                  "Second Life", text, nullptr, LocalChat::Clock::now());
            }
        }
        else if(m.event.is<protocol::msg::ChatFromSimulator>())
        {
            hearChat(m.event);
        }
        else if(m.event.is<protocol::msg::AgentDataUpdate>())
        {
            if(const auto data = m.event.decode<protocol::msg::AgentDataUpdate>())
            {
                activeGroupName_ = protocol::toString(data->AgentData.GroupName);
                activeGroupId_ = data->AgentData.ActiveGroupID;
            }
        }
        else if(m.event.is<protocol::msg::ImprovedInstantMessage>())
        {
            auto im = m.event.decode<protocol::msg::ImprovedInstantMessage>();
            if(im && rlv_ && rlv_->locationHidden())
            {
                // @showloc: where we are left out of what's said to us.
                im->MessageBlock.Message = protocol::fromString(
                    rlvCensorLocation(protocol::toString(im->MessageBlock.Message)));
            }
            if(const auto* login = session_->login(); im && login)
            {
                if(rlvInstantMessage(*im))
                {
                    // RLV's (answered, refused or taken for us)
                }
                else if(offers_->handle(*im, m.regionHandle))
                {
                    // an offer (for the notice page)
                }
                else
                {
                    // A group (or ad-hoc) chat's line saying our name.
                    if(im->MessageBlock.Dialog == ImDialog::SessionSend)
                    {
                        noticeMention(im->AgentData.AgentID,
                                      protocol::toString(im->MessageBlock.Message));
                    }
                    if(const auto object =
                           ims_->handle(*im, login->agentId, std::chrono::system_clock::now()))
                    {
                        objectMessage(*object);
                    }
                }
            }
        }
        else if(m.event.is<protocol::msg::SoundTrigger>())
        {
            const auto t = m.event.decode<protocol::msg::SoundTrigger>();
            if(t && originHandle_)
            {
                const auto& d = t->SoundData;
                // Where, in its region (the message's handle, else the one
                // that sent it).
                const uint64_t handle = d.Handle != 0 ? d.Handle : m.regionHandle;
                // Not across a border a parcel keeps sounds in by (gestures'
                // too: they come as these).
                if(parcelSounds_.canHear(handle, glm::vec2(d.Position.x, d.Position.y)))
                {
                    sounds_->trigger(d.SoundID,
                                     regionOffset(handle, *originHandle_) +
                                         glm::vec3(d.Position.x, d.Position.y, d.Position.z),
                                     d.Gain);
                }
            }
        }
        else if(m.event.is<protocol::msg::ParcelMediaUpdate>())
        {
            // The parcel's media changed for us (a script's
            // llParcelMediaCommandList).
            const auto u = m.event.decode<protocol::msg::ParcelMediaUpdate>();
            if(u && m.regionHandle == session_->agentRegion().value_or(0))
            {
                ParcelMedia media;
                media.url = protocol::toString(u->DataBlock.MediaURL);
                media.texture = u->DataBlock.MediaID;
                media.autoScale = u->DataBlock.MediaAutoScale != 0;
                media.type = protocol::toString(u->DataBlockExtended.MediaType);
                media.description = protocol::toString(u->DataBlockExtended.MediaDesc);
                media.width = u->DataBlockExtended.MediaWidth;
                media.height = u->DataBlockExtended.MediaHeight;
                media.loop = u->DataBlockExtended.MediaLoop != 0;
                parcel_.mediaUpdate(std::move(media));
            }
        }
        else if(m.event.is<protocol::msg::ParcelMediaCommandMessage>())
        {
            const auto c = m.event.decode<protocol::msg::ParcelMediaCommandMessage>();
            if(c && m.regionHandle == session_->agentRegion().value_or(0))
            {
                parcel_.mediaCommand(c->CommandBlock.Flags, c->CommandBlock.Command,
                                     c->CommandBlock.Time);
            }
        }
        else if(m.event.is<protocol::msg::PreloadSound>())
        {
            if(const auto p = m.event.decode<protocol::msg::PreloadSound>())
            {
                for(const auto& b : p->DataBlock)
                {
                    sounds_->preload(b.SoundID);
                }
            }
        }
        else if(m.event.is<protocol::msg::ScriptDialog>())
        {
            if(const auto dialog = m.event.decode<protocol::msg::ScriptDialog>())
            {
                scriptDialogs_.dialog(m.regionHandle, *dialog);
            }
        }
        else if(m.event.is<protocol::msg::ScriptQuestion>())
        {
            const auto question = m.event.decode<protocol::msg::ScriptQuestion>();
            if(question && rlvPermissions(m.regionHandle, *question))
            {
                // granted without asking (RLV)
            }
            else if(const auto* login = session_->login(); question && login)
            {
                const std::string self = login->name.last.empty() || login->name.last == "Resident"
                                             ? login->name.first
                                             : login->name.first + " " + login->name.last;
                scriptDialogs_.question(m.regionHandle, *question, self,
                                        static_cast<double>(SDL_GetTicksNS()) * 1e-9);
            }
            else if(!question)
            {
                log::warn("a permission request that couldn't be read");
            }
        }
        else if(m.event.is<protocol::msg::LoadURL>())
        {
            if(const auto load = m.event.decode<protocol::msg::LoadURL>())
            {
                scriptDialogs_.loadUrl(m.regionHandle, *load);
            }
        }
        else if(m.event.is<protocol::msg::MapBlockReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::MapBlockReply>())
            {
                std::vector<GridPopulation::MapBlock> blocks;
                std::vector<RegionMap::Block> mapBlocks;
                std::vector<WorldMap::Block> worldBlocks;
                for(const auto& block : reply->Data)
                {
                    blocks.push_back({protocol::toString(block.Name), block.X, block.Y});
                    mapBlocks.push_back(
                        {protocol::toString(block.Name), block.X, block.Y, block.MapImageID});
                    worldBlocks.push_back({protocol::toString(block.Name), block.X, block.Y});
                }
                if(worldMap_)
                {
                    worldMap_->mapBlocks(worldBlocks);
                }
                population_.mapBlocks(blocks);
                if(regionMap_)
                {
                    regionMap_->mapBlocks(mapBlocks);
                }
            }
        }
        // Explore's search: the directory's answers, and the details of
        // what's chosen.
        else if(m.event.is<protocol::msg::DirPlacesReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::DirPlacesReply>();
               reply && !reply->QueryData.empty())
            {
                std::vector<Search::PlaceRow> rows;
                for(const auto& r : reply->QueryReplies)
                {
                    rows.push_back({r.ParcelID, protocol::toString(r.Name), r.ForSale, r.Dwell});
                }
                directory_.places(reply->QueryData.front().QueryID, rows);
            }
        }
        else if(m.event.is<protocol::msg::DirEventsReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::DirEventsReply>())
            {
                std::vector<Search::EventRow> rows;
                for(const auto& r : reply->QueryReplies)
                {
                    rows.push_back({r.EventID, r.OwnerID, protocol::toString(r.Name),
                                    protocol::toString(r.Date), r.UnixTime});
                }
                directory_.events(reply->QueryData.QueryID, rows);
            }
        }
        else if(m.event.is<protocol::msg::ScriptTeleportRequest>())
        {
            // llMapDestination: the map opened on the place (not a
            // teleport: that's ours to choose), as the official viewer's.
            if(const auto request = m.event.decode<protocol::msg::ScriptTeleportRequest>())
            {
                showMapDestination(protocol::toString(request->Data.ObjectName),
                                   protocol::toString(request->Data.SimName),
                                   glm::dvec3(request->Data.SimPosition.x,
                                              request->Data.SimPosition.y,
                                              request->Data.SimPosition.z));
            }
        }
        else if(m.event.is<protocol::msg::ReplyTaskInventory>())
        {
            if(const auto reply = m.event.decode<protocol::msg::ReplyTaskInventory>())
            {
                objectContents_.reply(reply->InventoryData.TaskID,
                                      protocol::toString(reply->InventoryData.Filename), callNow());
            }
        }
        else if(m.event.is<protocol::msg::SendXferPacket>())
        {
            if(const auto packet = m.event.decode<protocol::msg::SendXferPacket>())
            {
                objectContents_.packet(packet->XferID.ID, packet->XferID.Packet,
                                       packet->DataPacket.Data, callNow());
            }
        }
        else if(m.event.is<protocol::msg::DirPeopleReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::DirPeopleReply>())
            {
                std::vector<Search::PersonRow> rows;
                for(const auto& r : reply->QueryReplies)
                {
                    rows.push_back({r.AgentID, protocol::toString(r.FirstName),
                                    protocol::toString(r.LastName), r.Online});
                }
                peopleSearch_.people(reply->QueryData.QueryID, rows);
            }
        }
        else if(m.event.is<protocol::msg::DirGroupsReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::DirGroupsReply>())
            {
                std::vector<Search::GroupRow> rows;
                for(const auto& r : reply->QueryReplies)
                {
                    rows.push_back({r.GroupID, protocol::toString(r.GroupName), r.Members});
                }
                directory_.groups(reply->QueryData.QueryID, rows);
            }
        }
        else if(m.event.is<protocol::msg::ParcelInfoReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::ParcelInfoReply>())
            {
                const auto& d = reply->Data;
                directory_.placeInfo({d.ParcelID, protocol::toString(d.Name),
                                      protocol::toString(d.Desc), protocol::toString(d.SimName),
                                      glm::dvec3(d.GlobalX, d.GlobalY, d.GlobalZ), d.SnapshotID,
                                      d.ActualArea, d.Flags});
            }
        }
        else if(m.event.is<protocol::msg::EventInfoReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::EventInfoReply>())
            {
                const auto& d = reply->EventData;
                directory_.eventInfo({d.EventID, protocol::toString(d.Name),
                                      protocol::toString(d.Creator), protocol::toString(d.Category),
                                      protocol::toString(d.Desc), protocol::toString(d.Date),
                                      d.Duration, d.Cover, protocol::toString(d.SimName),
                                      glm::dvec3(d.GlobalPos.x, d.GlobalPos.y, d.GlobalPos.z)});
            }
        }
        else if(m.event.is<protocol::msg::GroupProfileReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::GroupProfileReply>())
            {
                const auto& d = reply->GroupData;
                directory_.groupInfo({d.GroupID, protocol::toString(d.Name),
                                      protocol::toString(d.Charter), d.InsigniaID,
                                      d.GroupMembershipCount, d.MembershipFee, d.OpenEnrollment});
            }
        }
        else if(m.event.is<protocol::msg::JoinGroupReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::JoinGroupReply>())
            {
                if(mainMenu_)
                {
                    mainMenu_->search().joined(reply->GroupData.GroupID, reply->GroupData.Success);
                }
                if(reply->GroupData.Success)
                {
                    session_->requestBalance(); // (a fee may have been paid)
                }
            }
        }
        else if(m.event.is<protocol::msg::PickInfoReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::PickInfoReply>())
            {
                const auto& d = reply->Data;
                profiles_->pickInfo({d.PickID, d.CreatorID, protocol::toString(d.Name),
                                     protocol::toString(d.Desc), d.SnapshotID,
                                     protocol::toString(d.OriginalName),
                                     protocol::toString(d.SimName),
                                     glm::dvec3(d.PosGlobal.x, d.PosGlobal.y, d.PosGlobal.z)});
            }
        }
        else if(m.event.is<protocol::msg::UUIDGroupNameReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::UUIDGroupNameReply>())
            {
                for(const auto& block : reply->UUIDNameBlock)
                {
                    parcel_.groupName(block.ID, protocol::toString(block.GroupName));
                    groupNames_[block.ID] = protocol::toString(block.GroupName);
                }
            }
        }
        else if(m.event.is<protocol::msg::EstateCovenantReply>())
        {
            if(const auto reply = m.event.decode<protocol::msg::EstateCovenantReply>())
            {
                parcel_.estate(protocol::toString(reply->Data.EstateName),
                               reply->Data.EstateOwnerID, reply->Data.CovenantID);
            }
        }
        else if(m.event.is<protocol::msg::MapItemReply>())
        {
            const auto reply = m.event.decode<protocol::msg::MapItemReply>();
            if(reply && reply->RequestData.ItemType == session::Session::kMapAgentLocations)
            {
                std::vector<GridPopulation::Spot> spots;
                for(const auto& block : reply->Data)
                {
                    spots.push_back({block.X, block.Y, block.Extra});
                }
                population_.agentLocations(spots, GridPopulation::Clock::now());
            }
        }
        else if(m.event.is<protocol::msg::ViewerEffect>())
        {
            if(const auto* login = session_->login())
            {
                ik_.effects.receive(m.event, login->agentId);
                for(const auto& [avatar, animations] : ik_.effects.takeResets())
                {
                    resetSkeleton(avatar, animations);
                }
            }
        }
        else
        {
            worldThread_->post(m.regionHandle, std::move(m.event));
        }
    }
    // What the world thread needs the regions told (object caches).
    worldThread_->drainRequests(worldRequests_);
    for(const world::WorldRequest& r : worldRequests_)
    {
        if(r.kind == world::WorldRequest::Kind::HandshakeReply)
        {
            session_->replyToHandshake(r.region, r.haveCache);
        }
        else
        {
            objectRequests_.clear();
            for(const auto& o : r.objects)
            {
                objectRequests_.emplace_back(o.localId, static_cast<uint8_t>(o.miss));
            }
            session_->requestObjects(r.region, objectRequests_);
        }
    }
    if(auto latest = worldThread_->snapshot(); latest != world_)
    {
        worldThread_->retire(std::exchange(world_, std::move(latest)));
    }

    requestMissingAppearances();

    // Where moving objects are this frame.
    motion_.update(world_.get(), session_.get(), std::chrono::steady_clock::now());

    // Arrivals move the world origin to the agent's region, and the camera
    // with it.
    if(session_->arrivals() != seenArrivals_)
    {
        seenArrivals_ = session_->arrivals();
        handleArrival(session_->lastArrival());
    }

    // The wheel asking for first or third person.
    if(const auto request = camera_.takeModeRequest())
    {
        setFirstPerson(*request);
    }
    // camera.first_person (or a headset): once we're in the world.
    if(wantFirstPerson_ && agentKey_)
    {
        setFirstPerson(true);
        wantFirstPerson_ = !camera_.firstPerson();
    }
    // First person: the camera at our eyes, the body facing where it looks.
    if(camera_.firstPerson() && world_ && originHandle_ && avatars_ && agentKey_)
    {
        if(const world::Object* me = world_->object(agentKey_->region, agentKey_->localId))
        {
            // In a headset, steady: the headset moves the view itself.
            const bool steady = headset_ && headset_->running();
            if(auto eye = avatars_->eyePosition(*me, *world_, *originHandle_, steady))
            {
                if(steady)
                {
                    // The eyes ahead of the pelvis along the headset's
                    // heading (not the body's: its turning mustn't move
                    // the view), as they were when it was centered.
                    const float yaw = glm::radians(camera_.yaw());
                    *eye +=
                        glm::vec3(std::cos(yaw), std::sin(yaw), 0.0f) * avatars_->eyesForward(*me);
                }
                camera_.setEye(*eye);
            }
        }
        if(headset_ && headset_->running())
        {
            // The body turns once the head is far round from it (keeping it
            // within 45 degrees), and faces where the head does to walk.
            const float head = camera_.yaw() + vr_.headYaw;
            if(!vr_.bodyYaw || vr_.walking)
            {
                vr_.bodyYaw = head;
            }
            const float off = std::remainder(head - *vr_.bodyYaw, 360.0f);
            if(std::abs(off) > 45.0f)
            {
                *vr_.bodyYaw += off - std::copysign(45.0f, off);
            }
            *vr_.bodyYaw = std::remainder(*vr_.bodyYaw, 360.0f);
            agent_.setYaw(*vr_.bodyYaw);
        }
        else
        {
            agent_.setYaw(camera_.yaw());
        }
        // Kept captured: something (the window losing focus, say) may have
        // let go of it.
        // A free cursor (Tab held, the radial menu open, or a headset on)
        // let go of.
        const bool capture = mouseCaptured();
        if(SDL_GetWindowRelativeMouseMode(window_.get()) != capture &&
           SDL_GetKeyboardFocus() == window_.get())
        {
            SDL_SetWindowRelativeMouseMode(window_.get(), capture);
        }
    }

    // The camera follows our avatar: it moves as the avatar does.
    if(world_ && originHandle_)
    {
        if(const auto global = agentGlobalPosition())
        {
            if(lastAgentGlobal_ && !fixedCamera_)
            {
                const glm::dvec3 moved = *global - *lastAgentGlobal_;
                if(glm::length(moved) < 50.0) // larger jumps are teleports: handleArrival
                {
                    camera_.shift(glm::vec3(moved));
                }
            }
            else if(arrivalGlobal_ && !fixedCamera_)
            {
                // First seen since arriving: where it really is, not where
                // the arrival said.
                const glm::dvec3 off = *global - *arrivalGlobal_;
                if(glm::length(off) < 50.0)
                {
                    camera_.shift(glm::vec3(off));
                }
            }
            arrivalGlobal_.reset();
            lastAgentGlobal_ = global;
        }
    }

    // --teleport, a few seconds after logging in.
    if(!pendingTeleport_.empty() && seenArrivals_ > 0 &&
       session_->state() == session::SessionState::Connected &&
       SDL_GetTicksNS() - arrivedTicks_ > 5'000'000'000ull)
    {
        if(pendingTeleport_ == "home")
        {
            session_->teleportHome();
        }
        else if(const auto location = session::parseLocation(pendingTeleport_))
        {
            session_->teleportTo(*location);
        }
        pendingTeleport_.clear();
    }

    // Tell the region where our camera is, in the agent's region's
    // coordinates, and how we want to move.
    if(originHandle_ && session_->agentRegion())
    {
        const render::Camera c = camera_.camera();
        const glm::vec3 at = glm::normalize(c.target - c.position);
        const glm::vec3 left = glm::normalize(glm::cross(glm::vec3(0, 0, 1), at));
        const glm::vec3 up = glm::cross(at, left);
        const glm::vec3 position =
            c.position + regionOffset(*originHandle_, *session_->agentRegion());
        session::Session::CameraView view;
        view.position = {position.x, position.y, position.z};
        view.atAxis = {at.x, at.y, at.z};
        view.leftAxis = {left.x, left.y, left.z};
        view.upAxis = {up.x, up.y, up.z};
        view.farDistance = 128.0f;
        session_->setCamera(view);
        session_->setControls(agent_.controlFlags(), agent_.bodyRotation());
    }
    // The sky: the main region's environment (once its capabilities are in).
    {
        const session::Region* main = session_->mainRegion();
        std::string_view url;
        if(main)
        {
            if(const auto it = main->capabilities.find("ExtEnvironment");
               it != main->capabilities.end())
            {
                url = it->second;
            }
        }
        // The agent's parcel, once its region says which (the main region's).
        std::optional<EnvironmentManager::ParcelKey> parcel;
        if(const auto& p = parcel_.parcel(); p && main && parcel_.region() == main->handle)
        {
            parcel = EnvironmentManager::ParcelKey{p->localId, p->environmentVersion};
        }
        environment_->update(main ? std::optional<uint64_t>(main->handle) : std::nullopt, url,
                             parcel);
    }
    std::string viewerAsset(session_->capability("ViewerAsset").value_or(""));
    if(viewerAsset.empty() && homeShown())
    {
        viewerAsset = home_->assetUrl; // the lobby's, until the region's is in
    }
    textures_->setViewerAssetUrl(viewerAsset);
    environment_->setViewerAssetUrl(viewerAsset);
    soundAssets_->setViewerAssetUrl(viewerAsset);
    gestures_->setViewerAssetUrl(std::string(session_->capability("ViewerAsset").value_or("")));
    sounds_->preloadUi();
    if(avatars_)
    {
        const auto* login = session_->login();
        avatars_->setSelf(login ? login->agentId : Uuid{});
        avatars_->setAppearanceServiceUrl(
            login ? login->reply["agent_appearance_service"].asString() : std::string());
    }
    meshes_->setViewerAssetUrl(viewerAsset);
    materials_->setViewerAssetUrl(viewerAsset);
    legacyMaterials_->setCapabilityUrl(
        std::string(session_->capability("RenderMaterials").value_or("")));
    avatarNames_->setCapabilityUrl(
        std::string(session_->capability("GetDisplayNames").value_or("")));
    currentOutfit_->setAppearanceCapability(
        std::string(session_->capability("UpdateAvatarAppearance").value_or("")));
    // PBR terrain overrides: each region's, once its capabilities are in.
    for(const auto& [circuit, region] : session_->regions())
    {
        if(const auto it = region->capabilities.find("ModifyRegion");
           it != region->capabilities.end())
        {
            terrainOverrides_->request(region->handle, it->second);
        }
    }
    terrainOverrides_->update();
    updateOutfit();
    if(animations_)
    {
        animations_->setViewerAssetUrl(viewerAsset);
    }

    if(session_->state() == session::SessionState::LoggedOut)
    {
        endSession();
    }
}

void App::handleArrival(const session::Arrival& arrival)
{
    arrivedTicks_ = SDL_GetTicksNS();
    if(arrival.kind == session::Arrival::Kind::Crossing && originHandle_)
    {
        // The same world from a new origin: the camera keeps its place.
        camera_.shift(regionOffset(*originHandle_, arrival.region));
        originHandle_ = arrival.region;
        return;
    }
    originHandle_ = arrival.region;
    lastAgentGlobal_.reset();
    arrivalGlobal_ =
        glm::dvec3(static_cast<double>(arrival.region >> 32) + arrival.position.x,
                   static_cast<double>(arrival.region & 0xFFFFFFFFu) + arrival.position.y,
                   static_cast<double>(arrival.position.z));
    const glm::vec2 look(arrival.lookAt.x, arrival.lookAt.y);
    if(glm::length(look) > 0.01f)
    {
        agent_.setYaw(glm::degrees(std::atan2(look.y, look.x)));
    }
    else if(arrival.kind != session::Arrival::Kind::Login)
    {
        // As we faced (a landmark's or home's teleport): the way the camera
        // does, as a teleport to a place asks to.
        agent_.setYaw(camera_.yaw());
    }
    if(walkHeading_ && pendingTeleport_.empty())
    {
        agent_.setYaw(*walkHeading_);
        agent_.setAutoWalk(true);
    }
    if(fixedCamera_ && arrival.kind == session::Arrival::Kind::Login)
    {
        return;
    }
    // Behind the avatar, looking where it faces (--front-view: close in
    // front, looking at it).
    const auto& p = arrival.position;
    if(frontView_)
    {
        camera_.lookAt(glm::vec3(p.x, p.y, p.z + 0.4f), 2.2f, agent_.yaw() + 180.0f, 8.0f);
        return;
    }
    camera_.lookAt(glm::vec3(p.x, p.y, p.z + 0.3f), 5.0f, agent_.yaw(), 12.0f);
}

void App::cameraBehindAgent()
{
    if(!session_ || !world_ || !originHandle_)
    {
        return;
    }
    const auto global = agentGlobalPosition();
    if(!global)
    {
        return;
    }
    const uint64_t origin = *originHandle_;
    const glm::vec3 p(*global - glm::dvec3(static_cast<double>(origin >> 32),
                                           static_cast<double>(origin & 0xFFFFFFFFu), 0.0));
    camera_.glideTo(glm::vec3(p.x, p.y, p.z + 0.3f), camera_.followDistance(), agent_.yaw(),
                    12.0f);
}

void App::syncDragCapture()
{
    // Turning, panning or an Alt drag: the cursor held where it is (hidden,
    // the mouse's motion still read) so the screen's edge doesn't stop it,
    // and put back where the drag began, as the official viewer does.
    const bool drag = camera_.dragging() && !camera_.firstPerson();
    if(drag == dragCaptured_)
    {
        return;
    }
    dragCaptured_ = drag;
    if(drag)
    {
        SDL_GetMouseState(&dragFrom_.x, &dragFrom_.y);
        // The UI mustn't capture and release the mouse meanwhile (as in
        // first person: on X11 that lets go of the pointer's grab).
        ui_->setMouseCapture(false);
        if(!SDL_SetWindowRelativeMouseMode(window_.get(), true))
        {
            log::warn("camera drag: relative mouse mode failed: {}", SDL_GetError());
        }
        return;
    }
    if(camera_.firstPerson())
    {
        return; // first person keeps it captured (setFirstPerson)
    }
    // Put back before letting go too: Wayland only moves a locked pointer.
    SDL_WarpMouseInWindow(window_.get(), dragFrom_.x, dragFrom_.y);
    SDL_SetWindowRelativeMouseMode(window_.get(), false);
    SDL_WarpMouseInWindow(window_.get(), dragFrom_.x, dragFrom_.y);
    ui_->setMouseCapture(true);
}

void App::altFocus(float x, float y)
{
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window_.get(), &width, &height);
    if(camera_.firstPerson() || width <= 0 || height <= 0)
    {
        return;
    }
    const render::Camera camera = camera_.camera();
    const glm::vec2 ndc(2.0f * x / static_cast<float>(width) - 1.0f,
                        1.0f - 2.0f * y / static_cast<float>(height));
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const glm::mat4 inverse = glm::inverse(camera.projection(aspect) * camera.view());
    const glm::vec4 far = inverse * glm::vec4(ndc, 1.0f, 1.0f);
    const glm::vec3 origin = camera.position;
    const glm::vec3 direction = glm::normalize(glm::vec3(far) / far.w - origin);

    // The prim under the pointer (the latest pick's), if any.
    std::optional<float> along;
    if(const auto& hover = pointer_.hover(); hover && !hover->hud)
    {
        along = glm::dot(hover->hit.position - origin, direction);
    }
    // The ground, if it's nearer: stepping along the ray until it's under
    // the land, then halving the step.
    if(world_ && originHandle_)
    {
        const uint64_t handle = *originHandle_;
        const auto below = [&](float t) -> std::optional<bool>
        {
            const glm::vec3 p = origin + direction * t;
            const double gx = static_cast<double>(handle >> 32) + static_cast<double>(p.x);
            const double gy = static_cast<double>(handle & 0xFFFFFFFFu) + static_cast<double>(p.y);
            constexpr double kWidth = world::kRegionWidth;
            const double rx = std::floor(gx / kWidth) * kWidth;
            const double ry = std::floor(gy / kWidth) * kWidth;
            const world::RegionTerrain* terrain =
                world_->terrain(static_cast<uint64_t>(rx) << 32 | static_cast<uint64_t>(ry));
            if(!terrain)
            {
                return std::nullopt;
            }
            return p.z <=
                   terrain->heightAt(static_cast<float>(gx - rx), static_cast<float>(gy - ry));
        };
        constexpr float kStep = 0.5f;
        const float limit = std::min(along.value_or(512.0f), 512.0f);
        for(float t = kStep; t <= limit; t += kStep)
        {
            if(below(t).value_or(false))
            {
                float lo = t - kStep;
                float hi = t;
                for(int i = 0; i < 12; i++)
                {
                    const float mid = 0.5f * (lo + hi);
                    (below(mid).value_or(false) ? hi : lo) = mid;
                }
                along = hi;
                break;
            }
        }
    }
    if(along && *along > 0.0f)
    {
        camera_.focusOn(origin + direction * *along);
    }
}

std::optional<glm::dvec3> App::agentGlobalPosition()
{
    const session::LoginSuccess* login = session_ ? session_->login() : nullptr;
    if(!login || !world_)
    {
        return std::nullopt;
    }
    const world::Object* self =
        agentKey_ ? world_->object(agentKey_->region, agentKey_->localId) : nullptr;
    if(self && (self->id != login->agentId || self->region != session_->agentRegion()))
    {
        self = nullptr;
    }
    if(!self && world_->objectsRevision() != agentSearchRevision_)
    {
        // Look for it again (new region, or not seen yet). During a crossing
        // both regions may have it for a moment: prefer the agent's region.
        agentSearchRevision_ = world_->objectsRevision();
        agentKey_.reset();
        for(const auto& [key, object] : world_->objects())
        {
            if(object.type == world::ObjectType::Avatar && object.id == login->agentId)
            {
                agentKey_ = key;
                self = &object;
                if(key.region == session_->agentRegion())
                {
                    break;
                }
            }
        }
    }
    if(!self)
    {
        return std::nullopt;
    }
    glm::vec3 local = motion_.pose(*self).position;
    // Sitting: relative to what it sits on, up through the seat's link
    // parents.
    const world::Object* o = self;
    for(int depth = 0; depth < 16 && o->parentId != 0; depth++)
    {
        const world::Object* parent = world_->object(o->region, o->parentId);
        if(!parent)
        {
            break;
        }
        const world::Pose pose = motion_.pose(*parent);
        local = pose.position + pose.rotation * local;
        o = parent;
    }
    return glm::dvec3(static_cast<double>(self->region >> 32) + local.x,
                      static_cast<double>(self->region & 0xFFFFFFFFu) + local.y, local.z);
}

namespace
{

// The process's resident set (Linux; nothing elsewhere).
std::optional<uint64_t> residentBytes()
{
#ifdef __linux__
    std::FILE* f = std::fopen("/proc/self/statm", "r");
    if(!f)
    {
        return std::nullopt;
    }
    unsigned long long size = 0;
    unsigned long long resident = 0;
    const int read = std::fscanf(f, "%llu %llu", &size, &resident);
    std::fclose(f);
    if(read != 2)
    {
        return std::nullopt;
    }
    return resident * static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
#else
    return std::nullopt;
#endif
}

} // namespace

void App::logMemory(uint64_t now)
{
    constexpr uint64_t kInterval = 30'000'000'000ull;
    if(now - lastMemoryLog_ < kInterval)
    {
        return;
    }
    lastMemoryLog_ = now;
    constexpr double kMiB = 1.0 / (1024.0 * 1024.0);
    const auto rss = residentBytes();
    const auto t = textures_->stats();
    const auto m = meshes_->stats();
    log::info("memory: resident {:.0f} MiB; textures {} resident ({:.0f} of {:.0f} MiB GPU, "
              "1/{} size, {} evicted; {:.0f} MiB CPU), {} loading, {} queued; mesh pool {:.0f} "
              "MiB; meshes {} ({} levels); prim shapes {}; objects {}",
              rss ? static_cast<double>(*rss) * kMiB : -1.0, t.resident,
              static_cast<double>(t.gpuBytes) * kMiB, static_cast<double>(t.budget) * kMiB,
              1 << t.bias, t.evicted, static_cast<double>(t.cpuBytes) * kMiB, t.loading, t.queued,
              static_cast<double>(renderer_->meshPoolBytes()) * kMiB, m.meshes, m.lodsReady,
              objects_ ? objects_->stats().meshes : size_t{0},
              world_ ? world_->objects().size() : size_t{0});
}

void App::requestMissingAppearances()
{
    // Regions send an avatar's appearance as it comes into view, but not
    // always (not ours after login, for one); the official viewer asks again
    // for avatars left with default parameters. A moment's grace first, for
    // the one on its way.
    constexpr auto kGrace = std::chrono::seconds(3);
    constexpr auto kRetry = std::chrono::seconds(30);
    const auto now = std::chrono::steady_clock::now();
    if(now < nextAppearanceCheck_)
    {
        return;
    }
    nextAppearanceCheck_ = now + std::chrono::seconds(1);
    for(const auto& [key, object] : world_->objects())
    {
        if(object.type != world::ObjectType::Avatar)
        {
            continue;
        }
        const world::World::Appearance* appearance = world_->appearance(object.id);
        if(appearance && !appearance->visualParams.empty())
        {
            appearanceDue_.erase(object.id);
            continue;
        }
        const auto [due, added] = appearanceDue_.try_emplace(object.id, now + kGrace);
        if(!added && now >= due->second)
        {
            log::info("asking for the appearance of avatar {}", object.id.toString());
            session_->requestAvatarAppearance(object.id);
            due->second = now + kRetry;
        }
    }
}

std::string App::inventoryPath(const Uuid& id) const
{
    const inventory::Item* item = inventory_ ? inventory_->item(id) : nullptr;
    if(!item)
    {
        return id.toString() + " (not fetched)";
    }
    std::string path = item->name;
    Uuid at = item->parent;
    for(int depth = 0; depth < 64; depth++)
    {
        const inventory::Folder* folder = inventory_->folder(at);
        if(!folder)
        {
            path = ".../" + path; // not all fetched
            break;
        }
        if(folder->parent.isNull())
        {
            break; // the root ("My Inventory")
        }
        path = folder->name + "/" + path;
        at = folder->parent;
    }
    return path;
}

void App::updateOutfit()
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(!login || !world_)
    {
        return;
    }
    const auto descendents = session_->capability("FetchInventoryDescendents2");
    const auto items = session_->capability("FetchInventory2");
    ais_->setCapability(std::string(session_->capability("InventoryAPIv3").value_or("")));
    ais_->update();
    // (The capabilities come together, once the seed capability answers.)
    if(!outfit_->started() && (ais_->available() || (descendents && items)))
    {
        const Uuid root = login->reply["inventory-root"][0]["folder_id"].asUuid();
        outfit_->start(*ais_, *inventory_, std::string(descendents.value_or("")),
                       std::string(items.value_or("")), login->agentId, root);
    }
    // What we wear now: our avatar's attachments' items (and their
    // objects), looked at twice a second.
    const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    const bool look = now - wornAt_ >= 0.5;
    std::optional<double> arrived;
    if(agentKey_)
    {
        if(const world::Object* me = world_->object(agentKey_->region, agentKey_->localId))
        {
            if(!selfSeenAt_)
            {
                selfSeenAt_ = now;
            }
            arrived = now - *selfSeenAt_;
            if(look)
            {
                wornAt_ = now;
                worn_.clear();
                wornObjects_.clear();
                for(const auto& [key, object] : world_->objects())
                {
                    if(key.region != agentKey_->region || object.parentId != me->localId ||
                       object.attachItemId.isNull())
                    {
                        continue;
                    }
                    if(!worn_.insert(object.attachItemId).second && outfit_->busy())
                    {
                        log::warn("outfit: {} is attached twice", object.attachItemId.toString());
                    }
                    wornObjects_[object.attachItemId].push_back(key.localId);
                }
                currentOutfit_->update(worn_, now);
                rlvLookAtWorn(now);
            }
        }
    }
    // Our look, made but not here.
    const world::World::Appearance* appearance = world_->appearance(login->agentId);
    if(currentOutfit_->takeAppearanceRequest(appearance ? appearance->cofVersion : -1, now))
    {
        session_->requestAvatarAppearance(login->agentId);
    }
    // An outfit put on: its attachments on (five a frame, as the login's),
    // the others off.
    auto changes = currentOutfit_->takeAttachmentChanges(worn_);
    // RLV: what's locked stays on, what may not be worn stays off.
    if(rlv_)
    {
        std::erase_if(changes.detach, [&](const Uuid& id) { return rlvLocked_[id]; });
        std::erase_if(changes.attach, [&](const Uuid& id) { return !rlv_->canWearItem(id); });
    }
    for(const Uuid& id : changes.attach)
    {
        log::info("[inv] Attaching: {} (an outfit's)", inventoryPath(id));
        if(const inventory::Item* item = inventory_->item(id))
        {
            outfitAttachQueue_.push_back(OutfitAttachments::toAttach(*item));
        }
    }
    std::vector<uint32_t> off;
    for(const Uuid& id : changes.detach)
    {
        log::info("[inv] Detaching: {} (not in the outfit)", inventoryPath(id));
        if(const auto objects = wornObjects_.find(id); objects != wornObjects_.end())
        {
            off.insert(off.end(), objects->second.begin(), objects->second.end());
        }
        outfit_->forget(id);
    }
    session_->detach(off);
    if(!outfitAttachQueue_.empty())
    {
        const size_t n = std::min(outfitAttachQueue_.size(), OutfitAttachments::kPerRequest);
        session_->attachFromInventory(std::span(outfitAttachQueue_.data(), n));
        outfitAttachQueue_.erase(outfitAttachQueue_.begin(),
                                 outfitAttachQueue_.begin() + static_cast<std::ptrdiff_t>(n));
    }
    if(!outfit_->busy())
    {
        return;
    }
    const auto wear = outfit_->update(now, arrived, worn_);
    for(const auto& w : wear)
    {
        log::info("[inv] Attaching: {} (the outfit worn last)", inventoryPath(w.itemId));
    }
    if(!wear.empty())
    {
        session_->attachFromInventory(wear);
    }
}

void App::endSession()
{
    rlvEndSession();
    accountPicture_->clear();
    profilePicture_ = {};
    profiles_->clear();
    if(profilePage_)
    {
        profilePage_->close();
    }
    population_.clear(); // the next login may be another grid
    if(worldMap_)
    {
        worldMap_->clear();
    }
    if(minimapMap_)
    {
        minimapMap_->clear();
    }
    directory_ = Search{};
    peopleSearch_ = Search{};
    if(regionMap_)
    {
        regionMap_->clear();
    }
    parcel_.clear();
    parcelSounds_.clear();
    inventoryBrowser_->clear();
    currentOutfit_->clear();
    wornObjects_.clear();
    outfitAttachQueue_.clear();
    setFirstPerson(false);
    appearanceDue_.clear();
    objectProperties_ = {};
    hoverKey_.reset();
    hoverInfo_ = nullptr;
    textures_->setViewerAssetUrl({});
    meshes_->setViewerAssetUrl({});
    materials_->setViewerAssetUrl({});
    legacyMaterials_->setCapabilityUrl({});
    avatarNames_ = std::make_unique<AvatarNames>(*http_); // the next login may be another grid
    localChat_.clear();
    scriptDialogs_.clear();
    purchases_ = Purchases{}; // (one sent: its outcome isn't coming here)
    economyAsked_ = false;
    keyboardForDialog_.reset();
    keyboardForPurchase_.reset();
    keyboardForChat_.reset();
    ims_->clear();
    chatLogs_.close();
    offers_->clear();
    sounds_->clear();
    soundAssets_->clear();
    music_->stop();
    musicWanted_.clear();
    musicParcel_.reset();
    objectMedia_->clear();
    complexity_->clear();
    renderInfo_->clear();
    impostors_.clear();
    endCalls();
    voice_->stop();
    voiceIndicators_.clear();
    friends_.clear();
    friendsLoaded_ = false;
    gestures_->clear({});
    gesturesLoaded_ = false;
    gestureNamesAsked_.clear();
    nearby_.clear();
    offerAnswers_.clear();
    if(animations_)
    {
        animations_->setViewerAssetUrl({});
    }
    environment_->update(std::nullopt, {});
    motion_.update(nullptr, nullptr, std::chrono::steady_clock::now());
    session_.reset();
    world_.reset();
    worldThread_.reset();
    terrainView_.clear();
    terrainOverrides_->clear();
    ais_->cancel();
    ais_->setCapability({});
    outfit_->clear();
    inventory_->clear();
    selfSeenAt_.reset();
    worn_.clear();
    wornAt_ = -1e9;
    ik_ = Ik{};
    trees_->clear();
    if(avatars_)
    {
        avatars_->clear();
    }
    originHandle_.reset();
    seenArrivals_ = 0;
    agentKey_.reset();
    agentSearchRevision_ = ~0ull;
    lastAgentGlobal_.reset();
}

void App::buildScene(render::Scene& scene)
{
    // Before we arrive (logged out, or logging in): the home scene stands
    // where the world will be, its region the origin.
    const bool home = homeShown();
    std::shared_ptr<const world::World> sessionWorld;
    if(home)
    {
        sessionWorld = std::exchange(world_, homeWorld_);
        originHandle_ = kHomeRegion;
    }
    buildSceneOf(scene, home);
    if(home)
    {
        world_ = std::move(sessionWorld);
        originHandle_.reset();
    }
}

void App::buildSceneOf(render::Scene& scene, bool home)
{
    beginHuds();
    // Kept from frame to frame, so its lists keep their capacity.
    scene.objects.clear();
    scene.lights.clear();
    scene.labels.clear();
    scene.panels.clear();
    scene.pointerLines.clear();
    scene.particles.clear();
    // What a recent frame hid behind what (occlusion culling).
    scene.occlusion = occlusion_ ? renderer_->occlusion() : nullptr;
    scene.terrain.clear();
    scene.probes.clear();
    scene.worldOrigin = {};
    scene.camera = camera_.camera();
    if(headsetFrame_ && headsetFrame_->render)
    {
        placeEyes(scene.camera, *headsetFrame_);
    }
    rlvSight(scene);
    const auto wallClock = std::chrono::system_clock::now().time_since_epoch();
    // Which sky track: by our avatar's height (the camera's until it's here).
    float altitude = scene.camera.position.z;
    if(session_ && world_)
    {
        if(const auto global = agentGlobalPosition())
        {
            altitude = static_cast<float>(global->z);
        }
    }
    environment_->apply(
        scene.lighting,
        static_cast<double>(
            std::chrono::duration_cast<std::chrono::milliseconds>(wallClock).count()) /
            1000.0,
        altitude);
    scene.lighting.atmosphere.clouds = textures_->get(environment_->cloudTexture());
    scene.lighting.atmosphere.sunTexture = textures_->get(environment_->sunTexture(), 512.0f);
    scene.lighting.atmosphere.moonTexture = textures_->get(environment_->moonTexture(), 512.0f);
    // Shadows from whichever light is up (none once it's down).
    scene.shadows.enabled = shadows_ && scene.lighting.sunDirection.z > 0.02f &&
                            scene.lighting.sunColor != glm::vec3(0.0f);
    scene.shadows.towardLight = scene.lighting.sunDirection;
    scene.shadows.distance = 128.0f;
    scene.reflections.probeFace = renderer_->nextProbeFace();
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_.get(), &width, &height);
    float viewAspect = height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
    int viewHeight = height;
    if(headsetFrame_ && headsetFrame_->render)
    {
        viewAspect = static_cast<float>(headsetFrame_->width) /
                     static_cast<float>(std::max(headsetFrame_->height, 1u));
        viewHeight = static_cast<int>(headsetFrame_->height);
    }
    else if(stereoSize_ > 0)
    {
        // A headset's eye: square, about 90 degrees each way.
        scene.camera.verticalFov = glm::radians(90.0f);
        viewAspect = 1.0f;
        viewHeight = static_cast<int>(stereoSize_);
    }
    textures_->setView(static_cast<uint32_t>(std::max(viewHeight, 1)), scene.camera.verticalFov);
    scene.frustum = render::Frustum::fromCamera(scene.camera, viewAspect);
    // The HUD image: over the window, as big as it, so HUDs lay out as on
    // screen; elsewhere (a headset's), as big as the virtual screen, so they
    // lay out as on a monitor that size and are cut off at its edges.
    if(hudOffWindow())
    {
        scene.hud.aspect = static_cast<float>(hudScreen_.x) / static_cast<float>(hudScreen_.y);
        scene.hud.pixelHeight = static_cast<float>(hudScreen_.y);
    }
    else
    {
        scene.hud.aspect =
            height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
        scene.hud.pixelHeight = static_cast<float>(std::max(height, 1));
    }
    if(avatars_)
    {
        avatars_->setHudAspect(scene.hud.aspect);
    }
    // What the pointer was on (the renderer's answer to an earlier frame),
    // and where it points now.
    if(world_ && objects_)
    {
        const auto before = pointer_.hover();
        // The select distance is from our avatar (none without one).
        std::optional<glm::vec3> from;
        if(const world::Object* me =
               agentKey_ && avatars_ && originHandle_
                   ? world_->object(agentKey_->region, agentKey_->localId)
                   : nullptr;
           me && avatars_->placed(*me, *world_, *originHandle_))
        {
            from = glm::vec3(avatars_->rootFrame(*me, *world_, *originHandle_)[3]);
        }
        pointer_.update(*renderer_, *world_, *objects_, from);
        // Held on what it touched: where on it the pointer is now.
        if(session_ && originHandle_ && session_->agentRegion())
        {
            pointer_.drag(*session_, *world_, *originHandle_, *session_->agentRegion(),
                          SDL_GetTicksNS());
        }
        const auto& after = pointer_.hover();
        // The pointer over a page playing there.
        {
            const world::Object* o =
                after ? world_->object(after->key.region, after->key.localId) : nullptr;
            media_->hover(
                o && after->face >= 0 && after->face < 256
                    ? std::optional(MediaFaceKey{o->id, static_cast<uint8_t>(after->face)})
                    : std::nullopt,
                after ? after->hit.uv : glm::vec2(0.0f));
        }
        if((pointerOverride_ || !pointAt_.isNull()) &&
           (before.has_value() != after.has_value() ||
            (after && (after->key != before->key || after->face != before->face))))
        {
            if(const world::Object* o =
                   after ? world_->object(after->key.region, after->key.localId) : nullptr)
            {
                const world::Object& root = ObjectView::linkRoot(*o, *world_);
                log::info("pointer on {} face {} ({}{}touchable, click action {}; flags {:#x}, "
                          "root {} flags {:#x}) at {:.2f} {:.2f} {:.2f}",
                          o->id.toString(), after->face, after->hud ? "HUD, " : "",
                          after->touchable ? "" : "not ", after->clickAction, o->updateFlags,
                          root.id.toString(), root.updateFlags, after->hit.position.x,
                          after->hit.position.y, after->hit.position.z);
            }
            else
            {
                log::info("pointer on nothing");
            }
        }
    }
    updateControls(scene);
    const auto ray = pointerRay(scene);
    pointer_.aim(scene, ray);
    // Which HUD it meets, so placeHud can give the pick that one's surface
    // number this frame.
    pickHud_.reset();
    if(ray && ray->hudPoint && ray->hudSurface > 0 && ray->hudSurface <= hudLastShown_.size())
    {
        pickHud_ = hudLastShown_[ray->hudSurface - 1].id;
    }
    updateIk(scene, ray);
    // Resting on something clickable for a moment: its properties (touch
    // text, name), selecting it to get them. Not physical objects: selecting
    // stops them.
    {
        const auto& hover = pointer_.hover();
        const bool actionable =
            hover && (hover->touchable || hover->clickAction != world::ClickAction::Touch);
        const uint64_t now = SDL_GetTicksNS();
        if(!actionable || !hoverKey_ || *hoverKey_ != hover->key)
        {
            hoverKey_ = actionable ? std::optional(hover->key) : std::nullopt;
            hoverSinceTicks_ = now;
            hoverInfo_ = nullptr;
        }
        const world::Object* o =
            actionable && world_ ? world_->object(hover->key.region, hover->key.localId) : nullptr;
        if(o && session_ && now - hoverSinceTicks_ > 250'000'000ull &&
           !(o->updateFlags & world::kFlagUsePhysics))
        {
            hoverInfo_ = objectProperties_.get(*session_, o->region, o->localId, o->id);
            if(hoverInfo_ && (pointerOverride_ || !pointAt_.isNull()) && !loggedHoverInfo_)
            {
                loggedHoverInfo_ = true;
                log::info("pointer on '{}': touch text '{}', sit text '{}', description '{}'",
                          hoverInfo_->name, hoverInfo_->touchName, hoverInfo_->sitName,
                          hoverInfo_->description);
            }
        }
    }
    // The page with the keyboard: its face outlined in blue.
    if(!media_->focused())
    {
        mediaFocusPick_ = 0;
    }
    scene.focusHighlight = mediaFocusPick_;
    // Outline what a click would do something to.
    const auto& hover = pointer_.hover();
    scene.highlight = hover && !hover->hud &&
                              (hover->touchable || hover->clickAction != world::ClickAction::Touch)
                          ? hover->hit.pickId
                          : 0;
    addHoverLabel(scene);
    addCenterDot(scene);
    addMicrophoneIndicator(scene);
    if(world_ && originHandle_)
    {
        terrainView_.update(*world_, *renderer_);
        terrainTextures_.update(*textures_, *renderer_);
        const auto placeholder = sceneAssets_->terrainBlinnPhong();
        terrainView_.addTo(scene, *originHandle_,
                           [&](uint64_t handle) -> TerrainView::Material
                           {
                               if(pbrTerrain_)
                               {
                                   // A shader test: procedural PBR layers
                                   // everywhere.
                                   return sceneAssets_->terrainPbr();
                               }
                               return terrainTextures_.material(
                                   *world_->terrain(handle), *textures_, *materials_,
                                   terrainOverrides_->overrides(handle), placeholder);
                           });
        const float seconds = static_cast<float>(SDL_GetTicksNS() - startTicks_) * 1e-9f;
        profile_.mark(FrameProfile::Terrain);
        addWater(scene, seconds);
        objects_->update();
        meshes_->update();
        materials_->update();
        legacyMaterials_->update();
        avatarNames_->update();
        if(animations_)
        {
            animations_->update();
        }
        profile_.mark(FrameProfile::Loading);
        // Before anything is culled: the occlusion map is only used at the
        // origin it was drawn at.
        scene.worldOrigin = glm::dvec2(static_cast<double>(*originHandle_ >> 32),
                                       static_cast<double>(*originHandle_ & 0xFFFFFFFFu));
        updateComplexity();
        updateImpostors(scene);
        if(avatars_)
        {
            const double now = static_cast<double>(SDL_GetTicksNS() - startTicks_) * 1e-9;
            avatars_->setSelfFacing(agent_.yaw(),
                                    camera_.firstPerson() || (headset_ && headset_->running()));
            avatarDrawsFrom_ = scene.objects.size();
            avatars_->addTo(scene, *world_, *originHandle_, *textures_, *animations_, *meshes_, now,
                            128.0f,
                            [this, vr = headset_ && headset_->running()](
                                const world::ObjectKey& key) -> uint64_t
                            {
                                // (in VR, not our own: see below)
                                return vr && key == agentKey_ ? 0 : objects_->pickIdOf(key);
                            });
            for(size_t i = avatarDrawsFrom_; i < scene.objects.size(); i++)
            {
                scene.objects[i].worn = true; // their bodies (RLV's @camtextures)
            }
            if(session_ && session_->login())
            {
                session_->stopAnimations(avatars_->takeEndedAnimations(session_->login()->agentId));
            }
        }
        profile_.mark(FrameProfile::Avatars);
        if(const auto target = dumpTarget())
        {
            objects_->inspectWorn(target);
        }
        else
        {
            objects_->inspectWorn(developer_ && showWornMesh_ ? agentKey_ : std::nullopt);
        }
        objects_->addTo(scene, *world_, *originHandle_, *textures_, *meshes_, *materials_,
                        *legacyMaterials_, avatars_.get(), 128.0f);
        if(headset_ && headset_->running() && agentKey_)
        {
            // In VR the controllers' rays start at our own hands: our
            // rigged mesh (and body, above) isn't in their way.
            if(const world::Object* me = world_->object(agentKey_->region, agentKey_->localId))
            {
                for(render::ObjectDraw& draw : scene.objects)
                {
                    if(!draw.joints.empty() && draw.wearer == me)
                    {
                        draw.pickId = 0;
                    }
                }
            }
        }
        addFloatingText(scene, *world_, *objects_, *originHandle_, avatars_.get(),
                        [this](const world::Object& o, bool hud)
                        { return rlv_ && rlv_->hoverTextHidden(o.id, hud); });
        // After the objects and their hover text: each HUD's panel is as big
        // as what it draws.
        placeHud(scene);
        updateSounds(scene);
        updateMedia(home);
        if(avatars_)
        {
            const auto* login = session_ ? session_->login() : nullptr;
            const uint64_t ticks = SDL_GetTicksNS();
            voiceIndicators_.beginFrame(static_cast<float>(ticks - voiceTicks_) * 1e-9f);
            voiceTicks_ = ticks;
            const bool marks = settings_->get(setting::kVoiceIndicators);
            addNameTags(
                scene, *world_, *avatars_, *avatarNames_, localChat_,
                login ? login->agentId : Uuid{}, *originHandle_, LocalChat::Clock::now(),
                [&](const Uuid& id)
                { return marks ? voiceIndicators_.get(id, voice_->status(id)) : std::nullopt; },
                [this](const world::ObjectKey& key) { return objects_->pickIdOf(key); },
                [this](const Uuid& id) { return rlv_ && rlv_->nameTagsHidden(id); },
                camera_.firstPerson());
        }
        rlvHideFarLabels(scene);
        trees_->addTo(scene, *world_, *originHandle_, *textures_, 128.0f);
        rlvBlankTextures(scene);
        // Automatic reflection probes where objects are dense, at least 2 m
        // over the ground (scene positions are from the origin region's corner).
        const uint64_t origin = *originHandle_;
        const auto groundAt = [&](glm::vec2 p)
        {
            const double gx = static_cast<double>(origin >> 32) + static_cast<double>(p.x);
            const double gy = static_cast<double>(origin & 0xFFFFFFFFu) + static_cast<double>(p.y);
            constexpr double kWidth = world::kRegionWidth;
            const double rx = std::floor(gx / kWidth) * kWidth;
            const double ry = std::floor(gy / kWidth) * kWidth;
            const world::RegionTerrain* terrain =
                world_->terrain(static_cast<uint64_t>(rx) << 32 | static_cast<uint64_t>(ry));
            return terrain
                       ? terrain->heightAt(static_cast<float>(gx - rx), static_cast<float>(gy - ry))
                       : 0.0f;
        };
        auto automatic = placeAutomaticProbes(objects_->probeObjects(), groundAt, origin);
        scene.probes.insert(scene.probes.end(), automatic.begin(), automatic.end());
        profile_.mark(FrameProfile::Objects);
    }
    if(lobby_ && !home)
    {
        sceneAssets_->addFloor(scene, glm::vec2(kLobbyStart), 60.0f);
    }
    if(home && !boardsPlaced_) // the boards are the VR controls' to draw
    {
        // The side panels' places, without their pages: cards as big as
        // the login panel, facing as their markers do.
        auto placeholder = [&](const std::optional<world::HomeMarker>& marker, const char* text)
        {
            if(!marker)
            {
                return;
            }
            render::Panel panel;
            panel.frame =
                panelFacing(marker->position, marker->position + markerForward(marker->rotation));
            panel.size = glm::vec2(LoginScreen::kSize);
            panel.metersPerPixel = 0.00125f;
            panel.boxes.push_back(
                {glm::vec2(0.0f), panel.size, glm::vec4(0.086f, 0.11f, 0.165f, 0.97f), 24.0f});
            panel.texts.push_back({text, panel.size * 0.5f, 40.0f,
                                   glm::vec4(0.72f, 0.76f, 0.84f, 1.0f), panel.size.x - 80.0f});
            scene.panels.push_back(std::move(panel));
        };
        placeholder(home_->news, "News placeholder");
        placeholder(home_->gridStatus, "Grid status placeholder");
    }
    if(showTestScene_ || (!originHandle_ && !home))
    {
        // Logged in: next to the camera's target, so it's easy to find.
        const glm::vec3 origin =
            originHandle_ ? camera_.target() + glm::vec3(0.0f, 30.0f, 0.0f) : glm::vec3(0.0f);
        sceneAssets_->addTestScene(scene, origin);
    }

    // --without: passes left out, to measure what they cost.
    auto without = [&](std::string_view pass)
    { return std::ranges::find(without_, pass) != without_.end(); };
    if(!without_.empty())
    {
        scene.shadows.enabled = scene.shadows.enabled && !without("shadows");
        if(without("lights"))
        {
            scene.lights.clear();
        }
        if(without("probes"))
        {
            scene.reflections.enabled = false;
            scene.probes.clear();
        }
        scene.glow = !without("glow");
        scene.dynamicExposure = !without("exposure");
        scene.clusters = !without("clusters");
        objects_->setParticles(!without("particles")); // from the next frame
        if(without("particles"))
        {
            scene.particles.clear();
        }
        if(without("water"))
        {
            scene.water.enabled = false;
        }
    }
}

void App::addWater(render::Scene& scene, float seconds)
{
    render::Water& water = scene.water;
    water.patches.clear();
    water.enabled = false;
    if(!world_ || !originHandle_)
    {
        return;
    }
    constexpr int64_t kRegion = 256;
    constexpr int kReach = 10; // regions around the camera's that get water
    const int64_t originX = static_cast<int64_t>(*originHandle_ >> 32);
    const int64_t originY = static_cast<int64_t>(*originHandle_ & 0xFFFFFFFFu);
    auto cornerOf = [&](int64_t x, int64_t y)
    { return glm::vec2(static_cast<float>(x - originX), static_cast<float>(y - originY)); };
    // Each known region's water, at its height; the camera's region's
    // height (or the origin's) for the fog and the water beyond.
    const glm::vec3 camera = scene.camera.position;
    const int64_t cameraX =
        static_cast<int64_t>(std::floor((static_cast<double>(originX) + camera.x) / kRegion)) *
        kRegion;
    const int64_t cameraY =
        static_cast<int64_t>(std::floor((static_cast<double>(originY) + camera.y) / kRegion)) *
        kRegion;
    std::optional<float> cameraHeight;
    std::optional<float> originHeight;
    std::unordered_set<uint64_t> known;
    for(const auto& [handle, terrain] : world_->terrain())
    {
        if(!terrain.hasComposition)
        {
            continue;
        }
        const auto x = static_cast<int64_t>(handle >> 32);
        const auto y = static_cast<int64_t>(handle & 0xFFFFFFFFu);
        const float height = terrain.composition.waterHeight;
        known.insert(handle);
        water.patches.push_back({cornerOf(x, y), static_cast<float>(kRegion), height});
        if(x == cameraX && y == cameraY)
        {
            cameraHeight = height;
        }
        if(handle == *originHandle_)
        {
            originHeight = height;
        }
    }
    if(water.patches.empty())
    {
        return;
    }
    water.enabled = true;
    water.height = cameraHeight.value_or(originHeight.value_or(water.patches.front().height));
    for(int i = -kReach; i <= kReach; i++)
    {
        for(int j = -kReach; j <= kReach; j++)
        {
            const int64_t x = cameraX + i * kRegion;
            const int64_t y = cameraY + j * kRegion;
            if(x >= 0 && y >= 0 &&
               !known.contains(static_cast<uint64_t>(x) << 32 | static_cast<uint64_t>(y)))
            {
                water.patches.push_back(
                    {cornerOf(x, y), static_cast<float>(kRegion), water.height});
            }
        }
    }

    const environment::WaterSettings& w = environment_->water();
    water.fogColor = w.fogColor;
    water.fogDensity = w.fogDensityFor(false);
    water.fogDensityBelow = w.fogDensityFor(true);
    water.fresnelScale = w.fresnelScale;
    water.fresnelOffset = w.fresnelOffset;
    water.roughness = std::max(0.0f, w.blurMultiplier) * 2.0f;
    water.scaleAbove = w.scaleAbove;
    water.scaleBelow = w.scaleBelow;
    water.normalScale = w.normalScale;
    water.wave1 = w.wave1;
    water.wave2 = w.wave2;
    water.normalMap = textures_->getLinear(w.normalMap, 512.0f);
    water.nextNormalMap = w.nextNormalMap == w.normalMap
                              ? water.normalMap
                              : textures_->getLinear(w.nextNormalMap, 512.0f);
    water.normalBlend = w.normalBlend;
    water.time = seconds * 0.5f; // as the official phase_time
}

namespace
{

// Where a ray meets the HUD surfaces that are panels in the scene: the
// nearest it crosses, how far along the ray, and where that is in HUD space
// (each sees its own part of it).
struct HudPanelHit
{
    uint16_t surface = 0;
    glm::vec2 point{0.0f};
    float distance = 0.0f; // along the ray: origin + direction * distance
};

std::optional<HudPanelHit> hudPanelHit(const render::Hud& hud, const glm::vec3& origin,
                                       const glm::vec3& direction)
{
    std::optional<HudPanelHit> nearest;
    for(size_t h = 0; h < hud.surfaces.size(); h++)
    {
        const render::HudSurface& surface = hud.surfaces[h];
        if(surface.placement != render::HudSurface::Placement::World ||
           surface.panelHeight <= 0.0f)
        {
            continue;
        }
        const glm::mat4 toPanel = glm::inverse(surface.panel);
        const glm::vec3 o(toPanel * glm::vec4(origin, 1.0f));
        const glm::vec3 d(toPanel * glm::vec4(direction, 0.0f));
        if(std::abs(d.x) <= 1e-6f)
        {
            continue;
        }
        const float along = -o.x / d.x;
        const glm::vec3 p = o + d * along;
        const render::HudSurface::Rect seen = hud.seen(surface);
        const float perMeter = seen.extent().y / surface.panelHeight;
        const glm::vec2 half = seen.extent() * 0.5f / perMeter;
        if(along > 0.0f && (!nearest || along < nearest->distance) && std::abs(p.y) <= half.x &&
           std::abs(p.z) <= half.y)
        {
            nearest = HudPanelHit{static_cast<uint16_t>(h),
                                  seen.center() + glm::vec2(p.y, p.z) * perMeter, along};
        }
    }
    return nearest;
}

} // namespace

std::optional<PointerController::Ray> App::pointerRay(const render::Scene& scene) const
{
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window_.get(), &width, &height);
    if(width <= 0 || height <= 0)
    {
        return std::nullopt;
    }
    // --point-at: from the camera straight at the object.
    if(!pointAt_.isNull() && world_ && objects_ && originHandle_)
    {
        for(const auto& [key, object] : world_->objects())
        {
            if(object.id != pointAt_)
            {
                continue;
            }
            const auto frame =
                objects_->objectFrame(object, *world_, *originHandle_, avatars_.get());
            if(!frame)
            {
                return std::nullopt;
            }
            PointerController::Ray ray;
            ray.origin = scene.camera.position;
            ray.direction = glm::normalize(glm::vec3((*frame)[3]) - ray.origin);
            return ray;
        }
        return std::nullopt;
    }
    // On the VR controls, it isn't on the world.
    if(camera_.firstPerson() && controlsPointed_[mainPointer()].onControls)
    {
        return std::nullopt;
    }
    const render::Hud& hud = scene.hud;
    const float unit = 0.5f / std::max(hud.zoom, 0.01f);
    // On a HUD panel in the scene (unless it's over the screen already).
    auto onHudPanel = [&](PointerController::Ray& ray)
    {
        if(ray.hudPoint)
        {
            return;
        }
        if(const auto hit = hudPanelHit(hud, ray.origin, ray.direction))
        {
            ray.hudPoint = hit->point;
            ray.hudSurface = hit->surface;
        }
    };
    // In a headset: the right controller's ray.
    if(vr_.placed && headsetFrame_ && headsetFrame_->render)
    {
        if(!vrAim_)
        {
            return std::nullopt;
        }
        PointerController::Ray ray = *vrAim_;
        onHudPanel(ray);
        return ray;
    }
    float x = 0.0f;
    float y = 0.0f;
    if(camera_.firstPerson() && cursorFree())
    {
        // The cursor, let go of to point with.
        if(ImGui::GetIO().WantCaptureMouse || SDL_GetMouseFocus() != window_.get())
        {
            return std::nullopt;
        }
        SDL_GetMouseState(&x, &y);
    }
    else if(camera_.firstPerson())
    {
        // The center dot, in the middle.
        x = static_cast<float>(width) * 0.5f;
        y = static_cast<float>(height) * 0.5f;
    }
    else if(pointerOverride_)
    {
        x = (*pointerOverride_)[0] * static_cast<float>(width);
        y = (*pointerOverride_)[1] * static_cast<float>(height);
    }
    else
    {
        if(ImGui::GetIO().WantCaptureMouse || camera_.dragging() ||
           SDL_GetMouseFocus() != window_.get())
        {
            return std::nullopt;
        }
        SDL_GetMouseState(&x, &y);
        // Not through the main menu or a script's dialog over the window.
        const glm::vec2 pixel = glm::vec2(x, y) * SDL_GetWindowPixelDensity(window_.get());
        auto within = [&](const glm::vec4& rect)
        {
            return pixel.x >= rect.x && pixel.y >= rect.y && pixel.x < rect.x + rect.z &&
                   pixel.y < rect.y + rect.w;
        };
        if((mainMenuOverWindow() && within(mainMenuRect())) ||
           (dialogOverWindow() && within(dialogRect())) ||
           (profileOverWindow() && within(profileRect())))
        {
            return std::nullopt;
        }
    }
    // Through the view's projection, back from the window position.
    const glm::vec2 ndc(2.0f * x / static_cast<float>(width) - 1.0f,
                        1.0f - 2.0f * y / static_cast<float>(height));
    const render::Camera& camera = scene.camera;
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const glm::mat4 inverse = glm::inverse(camera.projection(aspect) * camera.view());
    const glm::vec4 far = inverse * glm::vec4(ndc, 1.0f, 1.0f);
    PointerController::Ray ray;
    ray.origin = camera.position;
    ray.direction = glm::normalize(glm::vec3(far) / far.w - camera.position);
    // Where it meets the HUD: over the view, straight from the window
    // position; on a panel, where the ray crosses it.
    for(size_t h = 0; h < hud.surfaces.size(); h++)
    {
        if(hud.surfaces[h].placement == render::HudSurface::Placement::Screen)
        {
            ray.hudPoint = glm::vec2(-ndc.x * unit * hud.aspect, ndc.y * unit);
            ray.hudSurface = static_cast<uint16_t>(h);
            break;
        }
    }
    onHudPanel(ray);
    return ray;
}

void App::placeEyes(render::Camera& camera, const xr::HeadsetFrame& frame)
{
    // The headset's origin where the camera is (the avatar's eyes in first
    // person), facing the camera's heading; its pitch is the head's own.
    const render::Camera base = camera;
    const glm::quat heading = glm::angleAxis(glm::radians(camera_.yaw()), glm::vec3(0, 0, 1));
    vr_.placed = true;
    vr_.base = base.position;
    vr_.heading = heading;
    const uint64_t now = SDL_GetTicksNS();
    vr_.vignette.update(base.position, camera_.yaw(),
                        vr_.vignetteTicks ? static_cast<float>(now - vr_.vignetteTicks) * 1e-9f
                                          : 0.0f);
    vr_.vignetteTicks = now;
    const float scale = vrScale(frame);
    if(std::abs(scale - vr_.loggedScale) > 0.05f)
    {
        vr_.loggedScale = scale;
        log::info("VR: movements scaled by {:.2f} (the avatar's eye height over the wearer's)",
                  scale);
    }
    vr_.scale = scale;
    vr_.head = frame.head.position;
    vr_.neck = vrNeck(frame.head);
    vrEyeHeightNow_ = frame.eyeHeightNow;
    vr_.handScale = vrHandScale(frame);
    if(std::abs(vr_.handScale - vr_.loggedHandScale) > 0.05f)
    {
        vr_.loggedHandScale = vr_.handScale;
        log::info("VR: hands' reach scaled by {:.2f} (the avatar's reach over the wearer's, "
                  "{:.2f} m)",
                  vr_.handScale, frame.reach.value_or(0.0f));
    }
    // The view offset (settings), turning with the head: where the eyes
    // see from moves, not where the avatar's head is (vr_ stays as is).
    glm::vec3 viewOffset = heading * (frame.head.orientation * vrViewOffset_);
    // Looking down, the head goes forward of the body (the spine bending
    // after it: the head's IK goal is this view), so the view clears the
    // chest; none looking level or up, all of it looking straight down.
    {
        const glm::vec3 forward = frame.head.orientation * glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 up = frame.head.orientation * glm::vec3(0.0f, 0.0f, 1.0f);
        // Which way is ahead: the face's, or, looking far down, the top of
        // the head's.
        const glm::vec2 ahead = glm::vec2(forward) + glm::vec2(up);
        const float down = std::max(-forward.z, 0.0f);
        if(glm::length(ahead) > 1e-4f && down > 0.0f)
        {
            viewOffset += heading * glm::vec3(glm::normalize(ahead) *
                                                  (vrLookDownShift_ * scale * down),
                                              0.0f);
        }
    }
    auto place = [&](const xr::Pose& pose)
    {
        render::Camera c = base;
        const glm::quat orientation = heading * pose.orientation;
        c.position = base.position + heading * (pose.position * scale) + viewOffset;
        c.target = c.position + orientation * glm::vec3(1.0f, 0.0f, 0.0f);
        c.up = orientation * glm::vec3(0.0f, 0.0f, 1.0f);
        return c;
    };
    for(size_t e = 0; e < 2; e++)
    {
        eyeCameras_[e] = place(frame.eyes[e].pose);
        eyeCameras_[e].edges = frame.eyes[e].tangents;
    }
    // The scene's camera, which what both eyes share is done from (culling,
    // shadows, level of detail): the head, seeing all both eyes do.
    camera = place(frame.head);
    const glm::vec4& l = frame.eyes[0].tangents;
    const glm::vec4& r = frame.eyes[1].tangents;
    const glm::vec4 edges(std::min(l.x, r.x), std::max(l.y, r.y), std::min(l.z, r.z),
                          std::max(l.w, r.w));
    camera.edges = edges;
    camera.verticalFov = std::atan(edges.w) - std::atan(edges.z);
}

void App::centerWhileMoving(const xr::HeadsetFrame& frame)
{
    // How long it takes to come most of the way (seconds), and how fast it
    // must be going.
    constexpr float kSeconds = 0.4f;
    constexpr float kMovingFrom = 0.5f; // m/s
    const uint64_t now = SDL_GetTicksNS();
    const float seconds =
        vr_.centerTicks ? std::min(static_cast<float>(now - vr_.centerTicks) * 1e-9f, 0.1f) : 0.0f;
    vr_.centerTicks = now;
    const world::Object* me =
        world_ && agentKey_ ? world_->object(agentKey_->region, agentKey_->localId) : nullptr;
    if(!me || lobby_ || me->parentId != 0)
    {
        return;
    }
    const float speed = glm::length(glm::vec2(me->velocity.x, me->velocity.y));
    if(!vr_.walking && speed < kMovingFrom)
    {
        return;
    }
    // The neck brought back, not the eyes: looking down isn't leaning.
    const glm::vec2 lean(vrNeck(frame.head));
    headset_->moveOrigin(lean * (1.0f - std::exp(-seconds / kSeconds)));
}

glm::vec3 App::vrNeck(const xr::Pose& head)
{
    // The eyes from the neck a person turns their head about (metres, the
    // head's frame: forward, up). Only its swing counts: looking straight
    // ahead, the neck is where the headset is.
    const glm::vec3 eyesFromNeck(0.09f, 0.0f, 0.11f);
    return head.position - (head.orientation * eyesFromNeck - eyesFromNeck);
}

std::optional<avatar::IkGoals::Steps> App::vrSteps() const
{
    // How far the body lets the head go (a body that can't follow it, say
    // into a wall: the room follows the head past it).
    const world::Object* me =
        world_ && agentKey_ ? world_->object(agentKey_->region, agentKey_->localId) : nullptr;
    // Standing, on our feet (not sitting on something).
    const bool can = settings_->get(setting::kVrSteps) && !vrSeated_ && !lobby_ && me &&
                     me->parentId == 0 && camera_.firstPerson() && !sittingOnGround();
    if(!can || !headsetFrame_)
    {
        return std::nullopt;
    }
    // The head's way from where the body stands (where it's centered), in
    // the scene.
    avatar::IkGoals::Steps steps;
    const glm::vec2 lean(vr_.neck);
    steps.wanted = vr_.heading * glm::vec3(lean * vr_.scale, 0.0f);
    steps.scale = vr_.scale;
    // Walking or flying: its animation moves the feet, the body keeps up.
    const float speed = glm::length(glm::vec2(me->velocity.x, me->velocity.y));
    steps.moving = agent_.flying() || speed > 0.2f;
    return steps;
}

float App::vrScale(const xr::HeadsetFrame& frame) const
{
    // The wearer's eyes as told, or as measured once they're plausibly
    // someone's (not a headset on the desk). Seated, not measured: that
    // would take them for short (and the world for small).
    constexpr float kLowestEyes = 1.0f;
    if(!vrScaling_)
    {
        return 1.0f;
    }
    const std::optional<float> wearer =
        vrEyeHeight_ ? vrEyeHeight_ : (vrSeated_ ? std::nullopt : frame.eyeHeight);
    if(!wearer || *wearer < (vrEyeHeight_ ? 0.1f : kLowestEyes) || !world_ || !agentKey_ ||
       !avatars_)
    {
        return 1.0f;
    }
    const world::Object* me = world_->object(agentKey_->region, agentKey_->localId);
    const std::optional<float> avatar = me ? avatars_->eyeHeight(*me) : std::nullopt;
    if(!avatar)
    {
        return vr_.scale;
    }
    return std::clamp(*avatar / *wearer, 0.25f, 4.0f);
}

float App::vrHandScale(const xr::HeadsetFrame& frame) const
{
    // The wearer's reach once they've plausibly stretched an arm out; till
    // then, as the rest of their movements.
    constexpr float kShortestReach = 0.5f;
    if(!vrScaling_)
    {
        return 1.0f;
    }
    if(!frame.reach || *frame.reach < kShortestReach || !world_ || !agentKey_ || !avatars_)
    {
        return vr_.scale;
    }
    const world::Object* me = world_->object(agentKey_->region, agentKey_->localId);
    const std::optional<float> avatar = me ? avatars_->reach(*me) : std::nullopt;
    if(!avatar)
    {
        return vr_.scale;
    }
    return std::clamp(*avatar / *frame.reach, 0.25f, 4.0f);
}

void App::setFirstPerson(bool on)
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(on && (!login || !agentKey_ || !avatars_))
    {
        return; // not logged in: nobody's eyes to look from
    }
    if(on == camera_.firstPerson())
    {
        return;
    }
    // RLV (the desktop's camera): kept out of first person, or in it.
    if(rlv_ && !(headset_ && headset_->running()))
    {
        const rlv::CameraLimits limits = rlv_->camera();
        if((on && limits.minDistance && *limits.minDistance > 0.0f) ||
           (!on && limits.maxDistance && *limits.maxDistance <= 0.0f))
        {
            return;
        }
    }
    if(on)
    {
        // Facing the way the avatar does.
        camera_.setFirstPerson(true);
        camera_.lookAt(camera_.target(), 1.0f, agent_.yaw(), 0.0f);
    }
    else
    {
        // Behind the avatar again, the way it faces.
        camera_.setFirstPerson(false);
        const render::Camera c = camera_.camera();
        const glm::vec3 eye = c.position;
        camera_.lookAt(eye - glm::vec3(0.0f, 0.0f, 0.3f), 3.0f, agent_.yaw(), 12.0f);
    }
    agent_.setFirstPerson(on);
    agent_.setMouselookButton(false);
    avatars_->setFirstPerson(on ? std::optional(login->agentId) : std::nullopt);
    // The UI mustn't capture and release the mouse meanwhile (on X11 that
    // would let go of the pointer's grab, freeing it to the screen's edges).
    ui_->setMouseCapture(!on);
    if(!SDL_SetWindowRelativeMouseMode(window_.get(), mouseCaptured()))
    {
        log::warn("first person: relative mouse mode failed: {}", SDL_GetError());
    }
    releasePointer();
}

void App::pressPointer()
{
    // On a face whose media plays (or would, clicked): the media's. Pressing
    // anywhere else lets a page's keyboard go.
    if(const auto& pressed = pointer_.pressed(); pressed && world_)
    {
        const world::Object* o = world_->object(pressed->key.region, pressed->key.localId);
        if(o && media_->press(o->id, pressed->face, pressed->hit.uv))
        {
            // Outlined while it has the keyboard.
            mediaFocusPick_ = media_->focused() ? pressed->hit.pickId : 0;
            return;
        }
    }
    media_->unfocus();
    // Its click action paying or buying: that (once confirmed), not a
    // touch. Buying something known not to be for sale is a touch.
    if(const auto& pressed = pointer_.pressed(); pressed && !pressed->hud && world_ && session_)
    {
        const world::Object* o = world_->object(pressed->key.region, pressed->key.localId);
        if(o && pressed->clickAction == world::ClickAction::Pay && takesMoney(*o))
        {
            startPay(*o);
            return;
        }
        if(o && pressed->clickAction == world::ClickAction::Open && hasContents(*o))
        {
            openContents(*o);
            return;
        }
        if(o && pressed->clickAction == world::ClickAction::Buy &&
           o->type == world::ObjectType::Prim)
        {
            const world::Object& root = ObjectView::linkRoot(*o, *world_);
            const ObjectInfo* info =
                objectProperties_.get(*session_, root.region, root.localId, root.id);
            if(!(info && info->saleType == 0) && root.parentId == 0)
            {
                startBuy(*o);
                return;
            }
        }
    }
    // (Picking up is touching, to RLV.)
    if(const auto& pressed = pointer_.pressed();
       pressed && (pressed->touchable || pressed->movable) && !rlvTouch(*pressed))
    {
        return;
    }
    if(session_ && world_ && objects_ && originHandle_ && session_->agentRegion())
    {
        pointer_.press(*session_, *world_, *objects_, avatars_.get(), *originHandle_,
                       *session_->agentRegion());
    }
    // Pressing on something in the world: the hand reaches for it.
    if(const auto& hover = pointer_.hover(); hover && !hover->hud)
    {
        ik_.reachPoint = hover->hit.position;
        ik_.reaching = true;
        ik_.pressed = hover->key;
        ik_.pressDistance = glm::length(hover->hit.position - ik_.rayOrigin);
    }
}

MenuItem App::radialMenu()
{
    // The radial menu, top level first. An item is an action
    // (MenuItem::run) or a submenu (MenuItem::submenu); .when() greys it
    // out unless it holds, .named() works its label out when shown,
    // .staying() keeps the menu open after it. More than
    // RadialMenu::kSlices to a level page.
    std::vector<MenuItem> items;
    // On something: what can be done to it, what a click does first (its
    // click action), so the two aren't mistaken for each other.
    if(menuTarget_ && world_)
    {
        const PointerController::Hover& target = menuTarget_->hover;
        const world::Object* object = world_->object(target.key.region, target.key.localId);
        const bool prim = object && object->type == world::ObjectType::Prim;
        std::optional<MenuItem> touch;
        std::optional<MenuItem> sit;
        if(target.touchable)
        {
            touch = MenuItem::run(menuTarget_->touchName.empty() ? "Touch" : menuTarget_->touchName,
                                  [this, target]
                                  {
                                      if(session_ && world_ && objects_ && originHandle_ &&
                                         session_->agentRegion() && rlvTouch(target))
                                      {
                                          pointer_.touch(*session_, *world_, *objects_,
                                                         avatars_.get(), *originHandle_,
                                                         *session_->agentRegion(), target);
                                      }
                                  });
        }
        if(prim && !target.attachment && !sitting())
        {
            sit = MenuItem::run(menuTarget_->sitName.empty() ? "Sit here" : menuTarget_->sitName,
                                [this, target] { sitOn(target); });
        }
        auto& first = clickSits(target) ? sit : touch;
        auto& second = clickSits(target) ? touch : sit;
        for(auto* item : {&first, &second})
        {
            if(*item)
            {
                items.push_back(std::move(**item));
            }
        }
        // Paying it (a money event), buying it (for sale): each confirmed
        // on the page first.
        if(prim && !target.attachment && !target.hud)
        {
            const auto key = target.key;
            auto find = [this, key]
            { return world_ ? world_->object(key.region, key.localId) : nullptr; };
            if(takesMoney(*object))
            {
                items.push_back(MenuItem::run("Pay...",
                                              [this, find]
                                              {
                                                  if(const world::Object* o = find())
                                                  {
                                                      startPay(*o);
                                                  }
                                              }));
            }
            const world::Object& openRoot = ObjectView::linkRoot(*object, *world_);
            const ObjectInfo* openInfo = session_
                                             ? objectProperties_.get(*session_, openRoot.region,
                                                                     openRoot.localId, openRoot.id)
                                             : nullptr;
            if(hasContents(*object) &&
               (object->clickAction == world::ClickAction::Open ||
                (openInfo && session_->login() && openInfo->owner == session_->login()->agentId)))
            {
                items.push_back(MenuItem::run("Open...",
                                              [this, find]
                                              {
                                                  if(const world::Object* o = find())
                                                  {
                                                      openContents(*o);
                                                  }
                                              }));
            }
            if(const auto price = forSale(*object))
            {
                items.push_back(MenuItem::run(*price > 0 ? std::format("Buy (L${})...", *price)
                                                         : std::string("Take (free)..."),
                                              [this, find]
                                              {
                                                  if(const world::Object* o = find())
                                                  {
                                                      startBuy(*o);
                                                  }
                                              }));
            }
        }
        // On someone (their body, name tag, or what they wear), their
        // profile: the nearest avatar up from it (not past it to a seat).
        const world::Object* someone = object;
        for(int depth = 0; someone && someone->type != world::ObjectType::Avatar && depth < 16;
            depth++)
        {
            someone = someone->parentId != 0 ? world_->object(someone->region, someone->parentId)
                                             : nullptr;
        }
        if(someone && !(rlv_ && rlv_->namesHidden(someone->id)))
        {
            items.push_back(
                MenuItem::run("Profile", [this, who = someone->id] { openProfile(who); }));
        }
    }
    std::vector<MenuItem> rest = {
        MenuItem::run("Fly",
                      [this]
                      {
                          if(rlv_ && !rlv_->canFly() && !agent_.flying())
                          {
                              rlvTell("Flying is restricted at the moment.");
                              return;
                          }
                          agent_.setFlying(!agent_.flying());
                      })
            .named([this] { return std::string(agent_.flying() ? "Land" : "Fly"); })
            .when([this] { return !sitting(); }),
        // Sitting (on something or the ground): stand up; standing: sit
        // where we are.
        MenuItem::run("Stand up", [this] { standOrSit(); })
            .named(
                [this]
                {
                    return std::string(sitting() || sittingOnGround() ? "Stand up" : "Ground sit");
                }),
        MenuItem::run("Chat",
                      [this]
                      {
                          keyboardForDialog_.reset();
                          keyboardForPurchase_.reset();
                          keyboardForChat_.reset(); // local chat
                          keyboardForSetting_.reset();
                          keyboardForMedia_ = false;
                          controls_.openKeyboard();
                      }),
        MenuItem::run("Camera", [this] { toggleCamera(); })
            .named([this]
                   { return std::string(snapshot_.isOpen() ? "Put camera away" : "Camera"); })
            .when([this] { return cameraPage_ != nullptr; }),
        MenuItem::run("Minimap", [this]
                      { settings_->set(setting::kMinimap, !settings_->get(setting::kMinimap)); })
            .named(
                [this]
                {
                    return std::string(settings_->get(setting::kMinimap) ? "Minimap: on"
                                                                         : "Minimap: off");
                })
            .when([this] { return minimapPage_ != nullptr; })
            .staying(),
        MenuItem::run("Microphone", [this] { setMicrophone(!voice_->talking()); })
            .named([this] { return voiceText(); })
            .when([this] { return voice_->state() == voice::VoiceClient::State::Connected; })
            .staying(),
        MenuItem::submenu(
            "Reset",
            {
                MenuItem::run("Skeleton",
                              [this]
                              {
                                  if(const auto* login = session_ ? session_->login() : nullptr)
                                  {
                                      resetSkeleton(login->agentId, false);
                                  }
                              }),
                MenuItem::run("Skeleton and animations",
                              [this]
                              {
                                  if(const auto* login = session_ ? session_->login() : nullptr)
                                  {
                                      resetSkeleton(login->agentId, true);
                                  }
                              }),
            }),
        MenuItem::submenu(
            "VR",
            {
                MenuItem::run("Recenter",
                              [this]
                              {
                                  if(headset_)
                                  {
                                      headset_->recenter();
                                  }
                              })
                    .when([this] { return headset_ && headset_->running(); }),
                // vr.position, at hand.
                MenuItem::run("Play position",
                              [this]
                              {
                                  settings_->set(setting::kVrPosition,
                                                 std::string(vrSeated_ ? "standing" : "seated"));
                              })
                    .named(
                        [this]
                        { return std::string(vrSeated_ ? "Playing seated" : "Playing standing"); })
                    .staying(),
                // vr.arms, at hand: following the controllers, or as animated.
                MenuItem::run("Arms",
                              [this]
                              {
                                  settings_->set(
                                      setting::kVrArms,
                                      std::string(vrArmsAnimated() ? "tracked" : "animated"));
                              })
                    .named(
                        [this]
                        {
                            return std::string(vrArmsAnimated() ? "Arms: as animated"
                                                                : "Arms: tracked");
                        })
                    .staying(),
                // vr.steps, at hand.
                MenuItem::run(
                    "Body follows", [this]
                    { settings_->set(setting::kVrSteps, !settings_->get(setting::kVrSteps)); })
                    .named(
                        [this]
                        {
                            return std::string(settings_->get(setting::kVrSteps)
                                                   ? "Body follows: on"
                                                   : "Body follows: off");
                        })
                    .staying(),
                // Standing up straight: the wearer's eye height kept (vr.eye_height).
                MenuItem::run("Measure height",
                              [this]
                              {
                                  if(vrEyeHeightNow_)
                                  {
                                      settings_->set(setting::kVrEyeHeight,
                                                     std::round(double(*vrEyeHeightNow_) * 100.0) /
                                                         100.0);
                                  }
                              })
                    .named(
                        [this]
                        {
                            return vrEyeHeight_
                                       ? std::format("Measure height ({:.2f} m)", *vrEyeHeight_)
                                       : std::string("Measure height");
                        })
                    .when([this] { return headset_ && headset_->running() && vrEyeHeightNow_; })
                    .staying(),
                MenuItem::run("Avatar scale", [this] { vrScaling_ = !vrScaling_; })
                    .named(
                        [this]
                        {
                            return std::string(vrScaling_ ? "Avatar scale: on"
                                                          : "Avatar scale: off");
                        })
                    .staying(),
            }),
    };
    // In a call: Hang up, first of the rest (only then: the menu's full).
    if(calls_.current())
    {
        items.push_back(MenuItem::run("Hang up", [this] { calls_.hangUp(); }));
    }
    std::move(rest.begin(), rest.end(), std::back_inserter(items));
    return MenuItem::submenu("", std::move(items));
}

bool App::mainMenuOverWindow() const
{
    return mainMenu_ && mainMenu_->isOpen() && !camera_.firstPerson() &&
           !(headset_ && headset_->running()) && !loginScreenShown();
}

glm::vec4 App::mainMenuRect() const
{
    return pageRect(MainMenu::kSize, 0.92f);
}

glm::vec4 App::pageRect(glm::ivec2 page, float fill) const
{
    // In the middle of the window: at the display's scale, or smaller to
    // fit.
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_.get(), &width, &height);
    const glm::vec2 window(static_cast<float>(width), static_cast<float>(height));
    const glm::vec2 size(page);
    const float scale = std::min({SDL_GetWindowDisplayScale(window_.get()),
                                  window.x * fill / size.x, window.y * fill / size.y});
    const glm::vec2 fitted = glm::floor(size * scale);
    const glm::vec2 topLeft = glm::floor((window - fitted) * 0.5f);
    return glm::vec4(topLeft, fitted);
}

void App::setPanelPage(gui::Surface& surface, glm::ivec2 size, float metersPerPixel)
{
    controls_.setPage(pageOf(surface, size, metersPerPixel));
}

VrControls::Page App::pageOf(gui::Surface& surface, glm::ivec2 size, float metersPerPixel)
{
    VrControls::Page page;
    page.size = glm::vec2(size);
    page.metersPerPixel = metersPerPixel;
    page.image = surface.texture();
    page.point = [&surface](std::optional<glm::vec2> pixel)
    {
        if(pixel)
        {
            surface.pointerMove(*pixel);
        }
        else
        {
            surface.pointerLeave();
        }
    };
    page.button = [&surface](bool down) { surface.pointerButton(0, down); };
    page.scroll = [&surface](glm::vec2 lines) { surface.scroll(lines); };
    page.cursor = [&surface] { return surface.cursor(); };
    return page;
}

void App::placeBoards()
{
    // The news and grid status standing at their markers, facing as they
    // do, while the home scene shows.
    const bool wanted = boards_ && homeShown() && home_->news && home_->gridStatus;
    if(wanted == boardsPlaced_ && !boardsMoved_)
    {
        return;
    }
    boardsPlaced_ = wanted;
    boardsMoved_ = false;
    std::vector<VrControls::StandingPage> pages;
    if(wanted)
    {
        auto standing = [&](gui::Surface& surface, const world::HomeMarker& m)
        {
            return VrControls::StandingPage{
                pageOf(surface, LobbyBoards::kSize, LobbyBoards::kMetersPerPixel), m.position,
                m.position + markerForward(m.rotation)};
        };
        pages.push_back(standing(boards_->newsSurface(), *home_->news));
        pages.push_back(standing(boards_->statusSurface(), *home_->gridStatus));
    }
    controls_.setStandingPages(std::move(pages));
}

void App::updateLobby()
{
    const bool lobby = loginScreenShown();
    if(lobby == lobby_)
    {
        return;
    }
    lobby_ = lobby;
    camera_.setWalking(lobby);
    if(lobby)
    {
        // Standing at the start, at eye height, looking at the panel.
        camera_.lookAt(lobbyStart(), 1.0f, lobbyYaw(), 8.0f);
        const auto [panel, facing] = loginPanelPlace();
        log::info("lobby: eyes at {:.2f} {:.2f} {:.2f} facing {:.0f} degrees; login panel at "
                  "{:.2f} {:.2f} {:.2f} facing {:.2f} {:.2f}",
                  lobbyStart().x, lobbyStart().y, lobbyStart().z, lobbyYaw(), panel.x, panel.y,
                  panel.z, facing.x - panel.x, facing.y - panel.y);
        lobbyTicks_ = SDL_GetTicksNS();
    }
}

void App::loadHomeScene()
{
    home_.reset();
    homeWorld_.reset();
    homeMedia_.clear();
    std::ifstream in(homeScenePath_, std::ios::binary);
    if(!in)
    {
        log::info("no home scene at {}: the lobby is the test scene", homeScenePath_.string());
        return;
    }
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                     std::istreambuf_iterator<char>());
    auto scene = world::loadHomeScene(bytes, kHomeRegion);
    if(!scene)
    {
        log::error("the home scene {} couldn't be read: {}", homeScenePath_.string(),
                   scene.error());
        return;
    }
    auto world = std::make_shared<world::World>();
    for(world::WorldUpdate& update : scene->updates)
    {
        world->apply(std::move(update));
    }
    scene->updates.clear();
    world->standAlone();
    for(auto& [id, material] : scene->legacyMaterials)
    {
        legacyMaterials_->put(id, material);
    }
    materials_->put(world::kHomeBlankMaterial, assets::Material{});
    log::info("home scene {}: {} objects, assets from {}", homeScenePath_.string(),
              world->objectCount(), scene->assetUrl);
    homeMedia_.clear();
    for(const auto& m : scene->media)
    {
        homeMedia_.push_back({m.localId, {m.object, m.face}, parseMediaEntry(m.data)});
    }
    home_ = std::move(*scene);
    homeWorld_ = std::move(world);
}

glm::vec3 App::lobbyStart() const
{
    if(!home_ || (!home_->landing && !home_->floor))
    {
        return kLobbyStart;
    }
    const glm::vec3 at = home_->landing ? home_->landing->position : glm::vec3(128.0f);
    const float floor = home_->floor.value_or(at.z);
    return {at.x, at.y, floor + kLobbyEyeHeight};
}

float App::lobbyYaw() const
{
    if(!home_ || !home_->landing)
    {
        return 90.0f;
    }
    const glm::vec3 forward = markerForward(home_->landing->rotation);
    return glm::degrees(std::atan2(forward.y, forward.x));
}

std::pair<glm::vec3, glm::vec3> App::loginPanelPlace() const
{
    if(home_ && home_->login)
    {
        const world::HomeMarker& m = *home_->login;
        return {m.position, m.position + markerForward(m.rotation)};
    }
    const glm::vec3 start = lobbyStart();
    const float yaw = glm::radians(lobbyYaw());
    const glm::vec3 ahead(std::cos(yaw), std::sin(yaw), 0.0f);
    return {start + ahead * 1.4f + glm::vec3(0.0f, 0.0f, -0.3f), start};
}

void App::setViewerAssetUrl(const std::string& url)
{
    textures_->setViewerAssetUrl(url);
    meshes_->setViewerAssetUrl(url);
    materials_->setViewerAssetUrl(url);
    if(animations_)
    {
        animations_->setViewerAssetUrl(url);
    }
}

void App::walkLobby(const VrControls::Input& input, const glm::vec3& headForward)
{
    const uint64_t now = SDL_GetTicksNS();
    const float seconds = std::min(static_cast<float>(now - lobbyTicks_) * 1e-9f, 0.1f);
    lobbyTicks_ = now;
    glm::vec3 forward(headForward.x, headForward.y, 0.0f);
    if(glm::length(forward) < 1e-3f)
    {
        return;
    }
    forward = glm::normalize(forward);
    const glm::vec3 right = glm::cross(forward, glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec2 walk = input.pointers[controllerBindings_.offHand()].stick;
    if(glm::length(walk) > 0.15f)
    {
        camera_.shift((forward * walk.y + right * walk.x) * 1.6f * seconds);
    }
}

bool App::loginScreenShown() const
{
    return loginScreen_ && LoginScreen::wanted(session_.get());
}

bool App::loginScreenEvent(const SDL_Event& event)
{
    if(!loginScreenShown())
    {
        return false;
    }
    if(event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
       event.key.scancode == SDL_SCANCODE_F5 && !ImGui::GetIO().WantCaptureKeyboard)
    {
        gui_->forgetStyles();
        loginScreen_->reload();
        if(boards_)
        {
            boards_->reload();
        }
        log::info("the login screen's documents read again");
        // And the home scene (after converting it again), the panels placed
        // anew from its markers.
        loadHomeScene();
        pageIsLogin_ = false;
        boardsMoved_ = true;
        return true;
    }
    // The wheel over one of the lobby's pages (the mouse is the right
    // pointer) scrolls it; the wheel turned away from us scrolls up.
    if(event.type == SDL_EVENT_MOUSE_WHEEL &&
       controls_.scrollPointed(1, glm::vec2(event.wheel.x, -event.wheel.y)))
    {
        return true;
    }
    // Typing into a field on its panel (pointing at it is VrControls').
    gui::Surface& surface = loginScreen_->surface();
    if(surface.typing() && !ImGui::GetIO().WantCaptureKeyboard)
    {
        if(event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP)
        {
            surface.key(event.key.key, event.key.mod, event.type == SDL_EVENT_KEY_DOWN);
            return true;
        }
        if(event.type == SDL_EVENT_TEXT_INPUT)
        {
            surface.text(event.text.text);
            return true;
        }
    }
    return false;
}

bool App::mainMenuEvent(const SDL_Event& event)
{
    if(!mainMenu_ || loginScreenShown())
    {
        return false;
    }
    const bool keyboardFree = !ImGui::GetIO().WantCaptureKeyboard;
    if(event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && keyboardFree)
    {
        // Escape (its key) opens and closes it, as other worlds' main
        // menus; F5 reads its documents again (after editing them:
        // paths.ui).
        if(keyBindings_.is(KeyAction::MainMenu, event.key.scancode))
        {
            mainMenu_->toggle();
            return true;
        }
        if(event.key.scancode == SDL_SCANCODE_F5)
        {
            gui_->forgetStyles();
            mainMenu_->reload();
            if(dialogPage_)
            {
                dialogPage_->reload();
            }
            if(profilePage_)
            {
                profilePage_->reload();
            }
            log::info("the interface's documents read again");
            return true;
        }
    }
    if(!mainMenuOverWindow())
    {
        return false;
    }
    return pageEvent(mainMenu_->surface(), mainMenuRect(), MainMenu::kSize, mainMenuPressed_,
                     event);
}

bool App::dialogOverWindow() const
{
    return dialogPage_ && noticeWaiting() && !camera_.firstPerson() &&
           !(headset_ && headset_->running()) && !loginScreenShown();
}

glm::vec4 App::dialogRect() const
{
    // The window's top right: at the display's scale, or smaller to fit.
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_.get(), &width, &height);
    const glm::vec2 window(static_cast<float>(width), static_cast<float>(height));
    const glm::vec2 size(ScriptDialogPage::kSize);
    const float scale = std::min({SDL_GetWindowDisplayScale(window_.get()),
                                  window.x * 0.45f / size.x, window.y * 0.7f / size.y});
    const glm::vec2 fitted = glm::floor(size * scale);
    const float margin = std::floor(16.0f * scale);
    return glm::vec4(window.x - fitted.x - margin, margin, fitted);
}

gui::Surface* App::panelTyping() const
{
    // Pages on the VR controls' panels (first person, a headset), the
    // window's keyboard typing into one's text field.
    if(dialogPage_ && controls_.noticeOpen() && dialogPage_->surface().typing())
    {
        return &dialogPage_->surface();
    }
    if(mainMenu_ && controls_.pageOpen() && !pageIsLogin_ && mainMenu_->surface().typing())
    {
        return &mainMenu_->surface();
    }
    return nullptr;
}

bool App::typingOnPage() const
{
    return (media_ && media_->focused()) ||
           (lobby_ && loginScreen_ && loginScreen_->surface().typing()) ||
           (mainMenu_ && mainMenu_->isOpen() && mainMenu_->surface().typing()) ||
           (dialogPage_ && noticeWaiting() && dialogPage_->surface().typing());
}

bool App::panelTypingEvent(const SDL_Event& event)
{
    gui::Surface* page = panelTyping();
    if(!page || ImGui::GetIO().WantCaptureKeyboard)
    {
        return false;
    }
    // Escape still closes the menu (mainMenuEvent).
    if((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
       event.key.scancode != SDL_SCANCODE_ESCAPE)
    {
        page->key(event.key.key, event.key.mod, event.type == SDL_EVENT_KEY_DOWN);
        return true;
    }
    if(event.type == SDL_EVENT_TEXT_INPUT)
    {
        page->text(event.text.text);
        return true;
    }
    return false;
}

bool App::mediaKeyEvent(const SDL_Event& event)
{
    if(!media_->focused() || ImGui::GetIO().WantCaptureKeyboard)
    {
        return false;
    }
    if(event.type == SDL_EVENT_TEXT_INPUT)
    {
        media_->text(event.text.text);
        return true;
    }
    if(event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP)
    {
        return false;
    }
    const bool down = event.type == SDL_EVENT_KEY_DOWN;
    const SDL_Keycode k = event.key.key;
    const SDL_Keymod mod = event.key.mod;
    const bool control = (mod & SDL_KMOD_CTRL) != 0;
    // Escape lets the page go (the keys are the avatar's again).
    if(k == SDLK_ESCAPE)
    {
        if(down)
        {
            media_->unfocus();
        }
        return true;
    }
    // The clipboard: the page's (Chromium's, headless) isn't the system's,
    // so pasting types what's on the system's, and copying takes what's
    // selected on the page.
    const bool paste = (control && k == SDLK_V) || ((mod & SDL_KMOD_SHIFT) && k == SDLK_INSERT);
    const bool copy = (control && (k == SDLK_C || k == SDLK_X)) || (control && k == SDLK_INSERT);
    if(paste)
    {
        if(down && SDL_HasClipboardText())
        {
            if(char* clip = SDL_GetClipboardText())
            {
                media_->text(clip);
                SDL_free(clip);
            }
        }
        return true;
    }
    if(copy && down)
    {
        if(const std::string selected = media_->selection(); !selected.empty())
        {
            SDL_SetClipboardText(selected.c_str());
        }
        if(k != SDLK_X)
        {
            return true;
        }
    }
    if(const auto key = mediaKey(k, event.key.scancode, mod, down, event.key.repeat))
    {
        media_->key(*key);
        // Enter and Tab: what they type is in the key (a form sent, focus
        // moved), not text.
        if(down && (key->keyCode == 0x0D || key->keyCode == 0x09))
        {
            media::Key c = *key;
            c.kind = media::KeyKind::Char;
            c.character = key->keyCode == 0x0D ? '\r' : '\t';
            media_->key(c);
        }
    }
    return true; // every key is the page's while it has the keyboard
}

bool App::mediaWheelEvent(const SDL_Event& event)
{
    if(event.type != SDL_EVENT_MOUSE_WHEEL || ImGui::GetIO().WantCaptureMouse)
    {
        return false;
    }
    // 120 a notch, as Windows' wheel delta; up and right as SDL says
    // (natural scrolling already in it).
    return media_->wheel(static_cast<int>(std::lround(event.wheel.x * 120.0f)),
                         static_cast<int>(std::lround(event.wheel.y * 120.0f)));
}

bool App::scriptDialogEvent(const SDL_Event& event)
{
    if(!dialogOverWindow())
    {
        dialogPressed_ = false;
        return false;
    }
    return pageEvent(dialogPage_->surface(), dialogRect(), ScriptDialogPage::kSize, dialogPressed_,
                     event);
}

void App::openProfile(const Uuid& who)
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(who.isNull() || !login)
    {
        return;
    }
    if(rlv_ && who != login->agentId && rlv_->namesHidden(who))
    {
        rlvTell("Who people are is hidden at the moment.");
        return;
    }
    // Ours is the main menu's; anyone else's has a page of its own.
    if(who == login->agentId)
    {
        if(mainMenu_)
        {
            mainMenu_->showTab("profile");
            mainMenu_->setOpen(true);
        }
        return;
    }
    if(!profilePage_)
    {
        return;
    }
    log::info("showing the profile of {}", who.toString());
    profiles_->request(who, true); // afresh, the last one shown meanwhile
    profilePage_->open(who);
    if(controls_.profileOpen())
    {
        controls_.openProfile(); // where we look now
    }
}

void App::showMapDestination(const std::string& object, const std::string& region,
                             const glm::dvec3& position)
{
    if(!mainMenu_ || !worldMap_ || region.empty() || !session_)
    {
        return;
    }
    if(rlv_ && rlv_->mapHidden())
    {
        log::info("[rlv] a script's map destination ({}) not shown: the map's hidden", region);
        return;
    }
    log::info("a script shows {} ({:.0f}, {:.0f}, {:.0f}) on the map", region, position.x,
              position.y, position.z);
    worldMap_->lookFor(region, position);
    session_->requestMapRegion(region);
    mainMenu_->setOpen(true);
    mainMenu_->showTab("explore");
    mainMenu_->showExplore("map");
    localChat_.handle(ChatSource::System, ChatType::Normal, 1, Uuid(), Uuid(),
                      object.empty() ? std::string("An object") : object,
                      std::format("shows you {} ({:.0f}, {:.0f}, {:.0f}) on the map.", region,
                                  position.x, position.y, position.z),
                      nullptr, LocalChat::Clock::now());
}

void App::teleportToPick(const glm::dvec3& global, rlv::Teleport kind)
{
    if(!session_ || global == glm::dvec3(0.0) || !rlvTeleport(kind))
    {
        return;
    }
    // The region it's in (regions 256 m across) and where in it.
    const double cornerX = std::floor(global.x / 256.0) * 256.0;
    const double cornerY = std::floor(global.y / 256.0) * 256.0;
    const uint64_t handle = static_cast<uint64_t>(cornerX) << 32 | static_cast<uint64_t>(cornerY);
    log::info("teleporting to {:.0f}, {:.0f}, {:.0f}", global.x, global.y, global.z);
    session_->teleportTo(handle, protocol::Vector3{static_cast<float>(global.x - cornerX),
                                                   static_cast<float>(global.y - cornerY),
                                                   static_cast<float>(global.z)});
}

void App::updateProfilePage()
{
    profiles_->update(session_ ? session_->capability("AgentProfile").value_or("") : std::string());
    for(const AvatarProfiles::PickRequest& r : profiles_->takePickRequests())
    {
        if(session_)
        {
            session_->requestPickInfo(r.creator, r.pick);
        }
    }
    if(!profilePage_)
    {
        return;
    }
    const bool headset = headset_ && headset_->running();
    const bool shown = profilePage_->isOpen() && session_ && !loginScreenShown();
    const bool onPanel = shown && (camera_.firstPerson() || headset);
    if(shown)
    {
        ProfilePage::Status status;
        status.profiles = profiles_.get();
        status.names = [this](const Uuid& id) { return avatarNames_->get(id); };
        status.friends = &friends_;
        status.inWorld = session_->state() == session::SessionState::Connected;
        status.pointHint = camera_.firstPerson() && !headset && !cursorFree();
        status.today = std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
        profilePage_->update(status);
    }
    if(onPanel != controls_.profileOpen())
    {
        onPanel ? controls_.openProfile() : controls_.closeProfile();
    }
    if(const auto where = profilePage_->takeTeleport())
    {
        teleportToPick(*where);
        profilePage_->close();
    }
    if(const auto link = profilePage_->takeLink())
    {
        openLink(*link);
    }
    if(const auto action = profilePage_->takeAction(); action && session_)
    {
        peopleAction(*action);
        if(action->kind == PeopleView::Action::Kind::Message && mainMenu_)
        {
            mainMenu_->setOpen(true); // the conversation, on the Chat tab
        }
    }
}

bool App::profileOverWindow() const
{
    return profilePage_ && profilePage_->isOpen() && session_ && !camera_.firstPerson() &&
           !(headset_ && headset_->running()) && !loginScreenShown();
}

glm::vec4 App::profileRect() const
{
    // The window's left: at the display's scale, or smaller to fit.
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_.get(), &width, &height);
    const glm::vec2 window(static_cast<float>(width), static_cast<float>(height));
    const glm::vec2 size(ProfilePage::kSize);
    const float scale = std::min({SDL_GetWindowDisplayScale(window_.get()),
                                  window.x * 0.45f / size.x, window.y * 0.9f / size.y});
    const glm::vec2 fitted = glm::floor(size * scale);
    const float margin = std::floor(16.0f * scale);
    return glm::vec4(margin, std::floor((window.y - fitted.y) * 0.5f), fitted);
}

bool App::profilePageEvent(const SDL_Event& event)
{
    if(!profileOverWindow())
    {
        profilePressed_ = false;
        return false;
    }
    return pageEvent(profilePage_->surface(), profileRect(), ProfilePage::kSize, profilePressed_,
                     event);
}

std::string App::agentLinkLabel(const Uuid& who, std::string_view verb)
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(rlv_ && !(login && who == login->agentId) && rlv_->namesHidden(who))
    {
        return rlv::Engine::dummyName(who);
    }
    if(!avatarNames_)
    {
        return {};
    }
    if(const AvatarName* name = avatarNames_->get(who))
    {
        return agentLabel(*name, verb);
    }
    return avatarNames_->missing(who) ? std::string("Unknown") : std::string();
}

void App::openLink(const std::string& url)
{
    const auto action = linkAction(url);
    if(!action)
    {
        log::info("not following {}: not a link the viewer follows", url);
        return;
    }
    const bool inWorld = session_ && session_->state() == session::SessionState::Connected;
    using Kind = LinkAction::Kind;
    switch(action->kind)
    {
    case Kind::Web:
        log::info("opening {} in the web browser (a link)", url);
        if(!SDL_OpenURL(url.c_str()))
        {
            log::warn("the web browser couldn't be opened: {}", SDL_GetError());
        }
        break;
    case Kind::Teleport:
        // Asked first (the notice page): a link's label can say anything,
        // the notice says where it goes.
        if(inWorld && offers_ && rlvTeleport(rlv::Teleport::Location))
        {
            const session::Location& l = action->location;
            offers_->confirmTeleport(url, std::format("{} ({:.0f}, {:.0f}, {:.0f})", l.region,
                                                      l.x, l.y, l.z));
        }
        break;
    case Kind::Profile:
        openProfile(action->who);
        break;
    case Kind::Message:
        if(inWorld && mainMenu_)
        {
            PeopleView::Action a;
            a.kind = PeopleView::Action::Kind::Message;
            a.who = action->who;
            a.name = agentLinkLabel(action->who, "completename");
            peopleAction(a);
            mainMenu_->setOpen(true); // the conversation, on the Chat tab
        }
        break;
    case Kind::Chat:
        if(inWorld)
        {
            log::info("saying on channel {} (a link)", action->channel);
            sayChat(action->text, action->channel);
        }
        break;
    }
}

void App::sayIn(const std::string& conversation, std::string_view typed)
{
    const auto* login = session_ ? session_->login() : nullptr;
    const auto session = Uuid::parse(conversation);
    if(conversation == ChatView::kNearby || !session || !login)
    {
        say(typed);
        return;
    }
    const std::string name =
        login->name.last.empty() ? login->name.first : login->name.first + " " + login->name.last;
    // RLV: a conversation not yet begun may not be; what's sent may be
    // replaced (the other end sees it was blocked).
    std::string text(typed);
    if(const ImConversation* c = rlv_ ? ims_->find(*session) : nullptr)
    {
        const bool direct = c->kind == ImConversation::Kind::Direct;
        if(direct && c->lines.empty() && !rlv_->canStartIm(c->other))
        {
            rlvTell("Starting a conversation with them is restricted at the moment.");
            return;
        }
        if(direct ? !rlv_->canSendIm(c->other)
                  : !rlv_->canSendIm(c->session, c->name.empty() ? "(group)" : c->name))
        {
            text = rlv::Engine::kImBlocked;
        }
    }
    if(const auto out =
           ims_->send(*session, text, login->agentId, name, std::chrono::system_clock::now()))
    {
        session_->sendInstantMessage(out->to, out->session, out->dialog, out->text);
    }
}

void App::logChat()
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(!login)
    {
        return;
    }
    if(!chatLogs_.isOpen())
    {
        chatLogs_.open(ChatLogs::accountFolder(login->name.first, login->name.last,
                                               session_->loginUri()));
    }
    chatLogs_.record(localChat_);
    chatLogs_.record(*ims_,
                     [this](const Uuid& id) -> std::optional<std::string>
                     {
                         if(const AvatarName* name = avatarNames_->get(id))
                         {
                             return name->username;
                         }
                         if(avatarNames_->missing(id))
                         {
                             return std::string(); // never known: the conversation's name
                         }
                         return std::nullopt;
                     });
}

void App::objectMessage(const InstantMessages::FromObject& m)
{
    localChat_.handle(ChatSource::Object, ChatType::Owner, 1, m.object, m.owner, m.name, m.text,
                      nullptr, LocalChat::Clock::now());
}

void App::say(std::string_view typed)
{
    // "/5 text": on channel 5 (as the official chat bar).
    if(const auto input = parseChatInput(typed); input && session_)
    {
        sayChat(input->text, input->channel);
    }
}

bool App::noticeWaiting() const
{
    return purchases_.current() || objectContents_.current() || !calls_.invitations().empty() ||
           scriptDialogs_.front() || (offers_ && offers_->front());
}

void App::updateScriptDialogs()
{
    updateOfferAnswers();
    updatePurchases();
    if(!dialogPage_)
    {
        return;
    }
    const bool headset = headset_ && headset_->running();
    const bool shown = noticeWaiting() && !loginScreenShown();
    const bool onPanel = shown && (camera_.firstPerson() || headset);
    if(shown)
    {
        PurchaseShown purchase;
        if(const Purchases::Purchase* p = purchases_.current())
        {
            const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
            purchase.purchase = p;
            purchase.owner = purchaseOwner();
            purchase.balance = session_ ? session_->balance() : std::nullopt;
            purchase.armed = p->stage == Purchases::Stage::Confirming && now >= p->confirmFrom;
            purchase.version = purchases_.version();
        }
        dialogPage_->update(scriptDialogs_, *offers_, purchase,
                            calls_.invitations().empty() ? nullptr : &calls_.invitations().front(),
                            objectContents_, headset, headset,
                            camera_.firstPerson() && !headset && !cursorFree());
    }
    if(onPanel != controls_.noticeOpen())
    {
        onPanel ? controls_.openNotice() : controls_.closeNotice();
    }
    if(const auto link = dialogPage_->takeLink())
    {
        openLink(*link);
    }

    const auto action = dialogPage_->takeAction();
    if(action && action->purchase)
    {
        purchaseAction(*action);
        return;
    }
    if(action && action->contents)
    {
        // Copied, or closed.
        const auto& c = objectContents_.current();
        const bool copy = c && c->stage == ObjectContents::Stage::Shown &&
                          action->kind == ScriptDialogPage::Action::Kind::Accept &&
                          objectContents_.copyableCount() > 0;
        if(copy)
        {
            objectContents_.copy(callNow());
        }
        else if(!c || c->stage != ObjectContents::Stage::Copying)
        {
            objectContents_.close();
        }
        return;
    }
    if(action && !action->call.isNull())
    {
        // A call answered or declined.
        if(action->kind == ScriptDialogPage::Action::Kind::Accept)
        {
            calls_.answer(action->call, callNow());
        }
        else
        {
            calls_.decline(action->call);
        }
        return;
    }
    if(action && action->offer)
    {
        // An offer's answer (if it's still the one shown).
        const Offer* offer = offers_->front();
        if(!scriptDialogs_.front() && offer && offer->serial == action->serial)
        {
            bool accept = action->kind == ScriptDialogPage::Action::Kind::Accept;
            if(accept && rlv_ && offer->kind == Offer::Kind::Teleport &&
               rlv_->refusesLure(offer->from))
            {
                rlvTell("Teleports offered by others are restricted at the moment.");
                accept = false;
            }
            rlvOfferAnswered(*offer, accept);
            accept ? offers_->accept() : offers_->decline();
            updateOfferAnswers();
        }
        return;
    }

    // What was clicked: the answer to the script.
    const ScriptNotice* notice = scriptDialogs_.front();
    if(!action || !notice || notice->serial != action->serial)
    {
        return; // nothing, or about one that's gone
    }
    auto sendReply = [&](const std::optional<ScriptDialogs::DialogReply>& r)
    {
        if(r && session_)
        {
            session_->replyToScriptDialog(r->region, r->object, r->channel, r->index, r->label);
        }
    };
    auto sendAnswer = [&](const std::optional<ScriptDialogs::PermissionReply>& r)
    {
        if(r && session_)
        {
            session_->answerScriptPermissions(r->region, r->task, r->item, r->questions);
        }
    };
    using Kind = ScriptDialogPage::Action::Kind;
    switch(action->kind)
    {
    case Kind::Choose:
        sendReply(scriptDialogs_.choose(action->button));
        break;
    case Kind::Send:
        sendReply(scriptDialogs_.reply(action->text));
        break;
    case Kind::Allow:
    case Kind::Deny:
        sendAnswer(scriptDialogs_.answer(action->kind == Kind::Allow));
        break;
    case Kind::Open:
        if(const auto url = scriptDialogs_.open())
        {
            log::info("opening {} in the web browser (offered by a script)", *url);
            if(!SDL_OpenURL(url->c_str()))
            {
                log::warn("the web browser couldn't be opened: {}", SDL_GetError());
            }
        }
        break;
    case Kind::Ignore:
        sendAnswer(scriptDialogs_.dismiss());
        break;
    case Kind::Keyboard:
        keyboardForDialog_ = action->serial;
        keyboardForPurchase_.reset();
        keyboardForSetting_.reset();
        keyboardForMedia_ = false;
        controls_.openKeyboard();
        break;
    case Kind::Accept:
    case Kind::Decline:
        break; // offers' (above)
    case Kind::Amount:
    case Kind::AmountTyped:
    case Kind::Confirm:
    case Kind::Back:
    case Kind::Cancel:
    case Kind::Close:
        break; // purchases' (above)
    }
}

bool App::takesMoney(const world::Object& prim) const
{
    if(!world_ || prim.type != world::ObjectType::Prim)
    {
        return false;
    }
    // Not what's worn: paying that pays its wearer (not here yet).
    const world::Object& root = ObjectView::linkRoot(prim, *world_);
    if(root.parentId != 0)
    {
        return false;
    }
    return ((prim.updateFlags | root.updateFlags) & world::kFlagTakesMoney) != 0;
}

std::optional<int32_t> App::forSale(const world::Object& prim)
{
    if(!session_ || !world_ || prim.type != world::ObjectType::Prim)
    {
        return std::nullopt;
    }
    const world::Object& root = ObjectView::linkRoot(prim, *world_);
    if(root.parentId != 0)
    {
        return std::nullopt;
    }
    const ObjectInfo* info = objectProperties_.get(*session_, root.region, root.localId, root.id);
    if(!info || info->saleType == 0 || info->salePrice < 0)
    {
        return std::nullopt;
    }
    return info->salePrice;
}

void App::startPay(const world::Object& prim)
{
    if(!session_ || !takesMoney(prim))
    {
        return;
    }
    const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    if(!purchases_.pay({prim.region, prim.id, prim.localId}, now))
    {
        rlvTell("Wait for the last payment's answer first.");
        return;
    }
    // What it takes, whose it is (as now), and our balance.
    session_->requestPayPrice(prim.region, prim.id);
    objectProperties_.refresh(*session_, prim.region, prim.localId, prim.id);
    session_->requestBalance();
    log::info("[pay] asking what {} takes", prim.id.toString());
}

void App::startBuy(const world::Object& prim)
{
    if(!session_ || !world_ || prim.type != world::ObjectType::Prim)
    {
        return;
    }
    const world::Object& root = ObjectView::linkRoot(prim, *world_);
    if(root.parentId != 0)
    {
        return;
    }
    const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    if(!purchases_.buy({root.region, root.id, root.localId}, now))
    {
        rlvTell("Wait for the last purchase's answer first.");
        return;
    }
    // Its price as it is now, not as last seen.
    objectProperties_.refresh(*session_, root.region, root.localId, root.id);
    session_->requestBalance();
    log::info("[buy] asking the price of {}", root.id.toString());
}

std::string App::purchaseOwner()
{
    const Purchases::Purchase* p = purchases_.current();
    if(!p || p->owner.isNull())
    {
        return {};
    }
    if(p->groupOwned)
    {
        const auto [it, added] = groupNames_.try_emplace(p->owner);
        if(added && session_)
        {
            const Uuid groups[] = {p->owner};
            session_->requestGroupNames(groups);
        }
        return it->second;
    }
    const AvatarName* name = avatarNames_ ? avatarNames_->get(p->owner) : nullptr;
    return name ? name->userName() : std::string();
}

void App::updatePurchases()
{
    purchases_.update(static_cast<double>(SDL_GetTicksNS()) * 1e-9);
    const Purchases::Purchase* p = purchases_.current();
    if(!p || purchaseReported_ == p->serial ||
       (p->stage != Purchases::Stage::Done && p->stage != Purchases::Stage::Failed))
    {
        return;
    }
    // What happened, kept in local chat too; the balance as it is now.
    purchaseReported_ = p->serial;
    log::info("[pay] {}", p->outcome);
    localChat_.handle(ChatSource::System, ChatType::Normal, 1, Uuid(), Uuid(),
                      p->kind == Purchases::Kind::Pay ? "Payment" : "Purchase", p->outcome, nullptr,
                      LocalChat::Clock::now());
    if(session_)
    {
        session_->requestBalance();
    }
}

void App::purchaseAction(const ScriptDialogPage::Action& action)
{
    const Purchases::Purchase* p = purchases_.current();
    if(!p || p->serial != action.serial)
    {
        return; // about one that's gone
    }
    const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    const std::optional<int32_t> balance = session_ ? session_->balance() : std::nullopt;
    using Kind = ScriptDialogPage::Action::Kind;
    switch(action.kind)
    {
    case Kind::Amount:
        if(action.button < p->amounts.size())
        {
            purchases_.choose(p->amounts[action.button], balance, now);
        }
        break;
    case Kind::AmountTyped:
        purchases_.chooseTyped(action.text, balance, now);
        break;
    case Kind::Keyboard:
        keyboardForDialog_.reset();
        keyboardForChat_.reset();
        keyboardForSetting_.reset();
        keyboardForMedia_ = false;
        keyboardForPurchase_ = p->serial;
        controls_.openKeyboard();
        break;
    case Kind::Back:
        purchases_.back();
        break;
    case Kind::Cancel:
        purchases_.cancel();
        break;
    case Kind::Close:
        purchases_.dismiss();
        break;
    case Kind::Confirm:
        if(const auto request = purchases_.confirm(balance, now); request && session_)
        {
            const PurchaseTarget& t = request->target;
            if(request->kind == Purchases::Kind::Pay)
            {
                session_->payObject(t.region, t.object, request->amount, request->name);
            }
            else
            {
                // A copy or the object into Objects; its contents into a
                // folder of their own (the region makes it) in the root.
                constexpr int kObjectsFolder = 6; // llfoldertype.h FT_OBJECT
                const std::optional<Uuid> folder = systemFolder(
                    request->saleType == Purchases::kSaleContents ? -1 : kObjectsFolder, 1e9);
                session_->buyObject(t.region, t.localId, request->saleType, request->amount,
                                    folder.value_or(Uuid()), activeGroupId_);
            }
        }
        break;
    default:
        break;
    }
}

std::optional<Uuid> App::systemFolder(int type, double waited)
{
    // Asking for the root's contents (the Inventory tab does too): the
    // system folders.
    const std::optional<Uuid> root = inventoryBrowser_ ? inventoryBrowser_->root() : std::nullopt;
    if(root)
    {
        if(type >= 0)
        {
            if(const inventory::Folder* folder = inventory_->folderOfType(type))
            {
                return folder->id;
            }
        }
        return root;
    }
    if(waited < 15.0)
    {
        return std::nullopt;
    }
    const auto* login = session_ ? session_->login() : nullptr;
    return login ? login->reply["inventory-root"][0]["folder_id"].asUuid() : Uuid();
}

bool App::carryOut(const OfferAnswer& a, double waited)
{
    if(!session_ || !session_->login())
    {
        return true; // logged out: gone
    }
    // What needs a folder first, all or nothing.
    std::optional<Uuid> imFolder;
    if(a.im && a.im->folderType)
    {
        imFolder = systemFolder(*a.im->folderType, waited);
        if(!imFolder)
        {
            return false;
        }
    }
    std::optional<Uuid> callingCards;
    if((a.friendship && *a.friendship) || a.offerFriendshipTo)
    {
        callingCards = systemFolder(inventory::kCallingCardFolder, waited);
        if(!callingCards)
        {
            return false;
        }
    }
    std::optional<Uuid> trash;
    if(a.trash)
    {
        trash = systemFolder(inventory::kTrash, waited);
        if(!trash)
        {
            return false;
        }
    }

    if(a.im)
    {
        std::vector<uint8_t> bucket;
        if(imFolder)
        {
            bucket.assign(imFolder->bytes.begin(), imFolder->bytes.end());
        }
        session_->sendInstantMessage(a.im->to, a.im->id, a.im->dialog, "", bucket);
    }
    if(a.lure)
    {
        session_->teleportViaLure(*a.lure, a.godlike);
    }
    if(a.offerTeleportTo)
    {
        // "Join me in Region" and where (the region fills in the lure).
        std::string text = "Join me";
        const auto handle = session_->agentRegion();
        if(const session::Region* region = handle ? session_->regionByHandle(*handle) : nullptr;
           region && !region->name.empty())
        {
            const protocol::Vector3 p = session_->agentPosition();
            std::string escaped;
            for(const char c : region->name)
            {
                escaped += c == ' ' ? std::string("%20") : std::string(1, c);
            }
            text += std::format(" in {}\r\nhttps://maps.secondlife.com/secondlife/{}/{}/{}/{}",
                                region->name, escaped, static_cast<int>(p.x), static_cast<int>(p.y),
                                static_cast<int>(p.z));
        }
        session_->offerTeleport(*a.offerTeleportTo, text);
    }
    if(a.friendship)
    {
        session_->answerFriendship(a.transaction, *a.friendship, callingCards.value_or(Uuid()));
    }
    if(a.offerFriendshipTo)
    {
        // LLAvatarActions::requestFriendship: our calling card folder as
        // the message's id.
        session_->sendInstantMessage(*a.offerFriendshipTo, callingCards.value_or(Uuid()),
                                     ImDialog::FriendshipOffered, "Would you be my friend?");
    }
    if(a.trash && trash && *trash != Uuid())
    {
        session_->moveInventoryItem(*a.trash, *trash);
        if(const inventory::Item* item = inventory_->item(*a.trash))
        {
            inventory::Item moved = *item;
            moved.parent = *trash;
            inventory_->put(std::move(moved));
        }
    }
    if(a.teleportLink)
    {
        const auto link = linkAction(*a.teleportLink);
        // RLV asked again: it may have changed while the notice waited.
        if(link && link->kind == LinkAction::Kind::Teleport &&
           session_->state() == session::SessionState::Connected &&
           rlvTeleport(rlv::Teleport::Location))
        {
            log::info("teleporting to {} (a link, confirmed)", link->location.region);
            session_->teleportTo(link->location);
            if(mainMenu_)
            {
                mainMenu_->setOpen(false);
            }
            if(profilePage_)
            {
                profilePage_->close();
            }
        }
    }
    if(a.url)
    {
        log::info("opening {} in the web browser (offered by the grid)", *a.url);
        if(!SDL_OpenURL(a.url->c_str()))
        {
            log::warn("the web browser couldn't be opened: {}", SDL_GetError());
        }
    }
    return true;
}

void App::updateOfferAnswers()
{
    if(!offers_)
    {
        return;
    }
    const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    for(OfferAnswer& a : offers_->takeAnswers())
    {
        offerAnswers_.push_back({std::move(a), now});
    }
    // Friends: the login's list once, then friendships formed.
    if(const auto* login = session_ ? session_->login() : nullptr; login && !friendsLoaded_)
    {
        friends_.load(login->reply["buddy-list"]);
        friendsLoaded_ = true;
        log::info("{} friends", friends_.all().size());
    }
    for(const Uuid& id : offers_->takeFriendships())
    {
        friends_.form(id);
    }
    std::erase_if(offerAnswers_,
                  [&](const PendingAnswer& p) { return carryOut(p.answer, now - p.since); });
}

namespace
{

// A parcel's music URL, if it's one to play (llviewerparcelmgr.cpp: trimmed,
// http or https, longer than "http://a.b/c").
std::string playableMusicUrl(std::string_view url)
{
    while(!url.empty() && std::isspace(static_cast<unsigned char>(url.front())))
    {
        url.remove_prefix(1);
    }
    while(!url.empty() && std::isspace(static_cast<unsigned char>(url.back())))
    {
        url.remove_suffix(1);
    }
    if(url.size() <= 12 || !(url.starts_with("http://") || url.starts_with("https://")))
    {
        return {};
    }
    return std::string(url);
}

} // namespace

void App::updateMedia(bool home)
{
    // The parcel's music: on coming onto a parcel, or its URL changing,
    // what it says plays (if it starts by itself) or what played stops.
    const auto& parcel = parcel_.parcel();
    const std::string url = parcel ? playableMusicUrl(parcel->musicUrl) : std::string();
    const std::optional<std::pair<uint64_t, int>> here =
        parcel ? std::optional(std::pair(parcel_.region(), parcel->localId)) : std::nullopt;
    if(here != musicParcel_ || url != musicWanted_)
    {
        musicParcel_ = here;
        musicWanted_ = url;
        if(url.empty() || !musicAutoPlay_)
        {
            music_->stop();
        }
        else if(url != music_->status().url || music_->status().state == MusicStream::State::Failed)
        {
            music_->play(url);
        }
    }
    music_->update();

    // Prims' media: asked for from their regions.
    if(world_ && session_)
    {
        objectMedia_->update(objects_->mediaSources(), *world_,
                             [this](uint64_t handle)
                             {
                                 const session::Region* r = session_->regionByHandle(handle);
                                 if(!r)
                                 {
                                     return std::string();
                                 }
                                 const auto it = r->capabilities.find("ObjectMedia");
                                 return it == r->capabilities.end() ? std::string() : it->second;
                             });
    }

    // Playing it: the faces around with media, the lobby's or the session's.
    mediaSources_.clear();
    std::string profile;
    if(world_ && originHandle_)
    {
        const glm::vec3 eye = scene_.camera.position;
        auto distanceTo = [&](const world::Object& o) -> std::optional<float>
        {
            const auto frame = objects_->objectFrame(o, *world_, *originHandle_, avatars_.get());
            return frame ? std::optional(glm::distance(glm::vec3((*frame)[3]), eye)) : std::nullopt;
        };
        if(home)
        {
            profile = "lobby";
            for(const HomeMedia& m : homeMedia_)
            {
                if(const world::Object* o = world_->object(*originHandle_, m.localId))
                {
                    if(const auto d = distanceTo(*o))
                    {
                        mediaSources_.push_back({m.key, &m.entry, *d, true});
                    }
                }
            }
        }
        else if(session_ && session_->login())
        {
            profile = session_->login()->agentId.toString();
            for(const auto& [id, data] : objectMedia_->all())
            {
                const world::Object* o = world_->object(data.key.region, data.key.localId);
                const auto d = o && o->id == id ? distanceTo(*o) : std::nullopt;
                if(!d)
                {
                    continue;
                }
                // Worn by us: ours (as its owner). On the HUD: as near as
                // can be (its place is the HUD's, not the world's).
                const world::Object& root = ObjectView::linkRoot(*o, *world_);
                const bool ours = agentKey_ && root.region == agentKey_->region &&
                                  root.parentId == agentKey_->localId && root.parentId != 0;
                const bool hud = objects_->onHud(*o, *world_, avatars_.get());
                for(size_t f = 0; f < data.faces.size() && f < world::kMaxFaces; f++)
                {
                    if(const auto& e = data.faces[f])
                    {
                        // Who may use the page: anyone, or its owner (us,
                        // on what we wear). (Others' objects' owners and
                        // groups aren't known here yet.)
                        const bool interact =
                            (e->permsInteract & 4) != 0 || (ours && (e->permsInteract & 1) != 0);
                        mediaSources_.push_back(
                            {{id, static_cast<uint8_t>(f)}, &*e, hud ? 0.0f : *d, interact});
                    }
                }
            }
        }
    }
    media_->update(mediaSources_, viewerConfig_->mediaWhitelist(), profile);
}

void App::updateVoice()
{
    if(!session_ || session_->state() != session::SessionState::Connected || !world_ ||
       !originHandle_ || !session_->login())
    {
        // Logging out: the microphone closes now.
        if(voice_->state() != voice::VoiceClient::State::Off)
        {
            voice_->stop();
        }
        return;
    }
    const auto agent = agentGlobalPosition();
    const world::Object* self =
        agentKey_ ? world_->object(agentKey_->region, agentKey_->localId) : nullptr;
    if(!agent || !self)
    {
        return; // on our way somewhere
    }
    voice::VoiceClient::World w;
    w.self = session_->login()->agentId;
    w.loginUri = session_->loginUri();
    w.agentRegion = session_->agentRegion().value_or(0);
    for(const auto& [circuit, region] : session_->regions())
    {
        const auto capability = [&](std::string_view name)
        {
            const auto it = region->capabilities.find(name);
            return it == region->capabilities.end() ? std::string() : it->second;
        };
        if(region->handshakeReceived)
        {
            w.regions.push_back({region->handle, region->regionId, region->name,
                                 (region->flags & session::Region::kAllowVoice) != 0,
                                 capability("SimulatorFeatures"),
                                 capability("ProvisionVoiceAccountRequest"),
                                 capability("VoiceSignalingRequest")});
        }
    }
    if(const auto& parcel = parcel_.parcel(); parcel && parcel_.region() == w.agentRegion)
    {
        w.parcel =
            voice::VoiceClient::Parcel{parcel->localId, parcel->has(parcel_flags::kAllowVoice),
                                       parcel->has(parcel_flags::kUseEstateVoice)};
    }
    // We speak from the head (a meter over the avatar's middle, as the
    // official viewer), and listen from the camera, or there.
    w.placement.speaker = *agent + glm::dvec3(0.0, 0.0, 1.0);
    glm::quat facing = self->rotation;
    if(avatars_ && avatars_->placed(*self, *world_, *originHandle_))
    {
        const glm::mat3 frame(avatars_->rootFrame(*self, *world_, *originHandle_));
        facing = glm::quat_cast(glm::mat3(glm::normalize(frame[0]), glm::normalize(frame[1]),
                                          glm::normalize(frame[2])));
    }
    w.placement.speakerRotation = facing;
    if(voiceFromAvatar_)
    {
        w.placement.listener = w.placement.speaker;
        w.placement.listenerRotation = facing;
    }
    else
    {
        const render::Camera& c = scene_.camera;
        const glm::vec3 forward = c.forward();
        const glm::vec3 left = glm::normalize(glm::cross(c.up, forward));
        const glm::mat3 frame(forward, left, glm::cross(forward, left));
        w.placement.listener = glm::dvec3(static_cast<double>(*originHandle_ >> 32),
                                          static_cast<double>(*originHandle_ & 0xFFFFFFFFu), 0.0) +
                               glm::dvec3(c.position);
        w.placement.listenerRotation = glm::quat_cast(frame);
    }
    updateCalls();
    voice_->update(w, voice::VoiceClient::Clock::now());
}

void App::setMicrophone(bool on)
{
    voice_->setTalking(on && voice_->enabled() && session_ &&
                       session_->state() == session::SessionState::Connected);
}

void App::voiceKeyEvent(const SDL_Event& event, bool consumed)
{
    // Push to talk lets go whatever has the keyboard by then.
    const bool key = (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
                     !event.key.repeat && keyBindings_.is(KeyAction::Talk, event.key.scancode);
    if(pushToTalk_ &&
       (event.type == SDL_EVENT_WINDOW_FOCUS_LOST || (key && event.type == SDL_EVENT_KEY_UP)))
    {
        setMicrophone(false);
        return;
    }
    if(key && event.type == SDL_EVENT_KEY_DOWN && !consumed && !typingOnPage() &&
       !ImGui::GetIO().WantCaptureKeyboard &&
       (event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) == 0)
    {
        setMicrophone(pushToTalk_ || !voice_->talking());
    }
}

void App::standOrSit()
{
    if(sitting() || sittingOnGround())
    {
        if(rlvStand())
        {
            agent_.standUp();
        }
    }
    else if(rlv_ && !rlv_->canSit())
    {
        rlvTell("Sitting down is restricted at the moment.");
    }
    else
    {
        agent_.sitOnGround();
    }
}

void App::updateVrButtons(const xr::HeadsetFrame& frame)
{
    // The free inputs (A, X, the other hand's stick click and grip), and
    // what they do once pressed. Not while typing on the VR keyboard or
    // in the lobby (no avatar).
    const auto& hands = frame.hands;
    const size_t off = controllerBindings_.offHand();
    constexpr float kGripped = 0.7f;
    std::array<bool, kFreeButtons> down{hands[1].tracked && hands[1].primary,
                                        hands[0].tracked && hands[0].primary,
                                        hands[off].tracked && hands[off].stickClick,
                                        hands[off].tracked && hands[off].squeeze > kGripped};
    if(lobby_ || !session_)
    {
        down = {};
    }
    vrButtons_ = controllerBindings_.update(down);
    if(vrButtons_.wasPressed(ButtonAction::Fly))
    {
        agent_.setFlying(!agent_.flying());
    }
    if(vrButtons_.wasPressed(ButtonAction::MainMenu) && mainMenu_)
    {
        mainMenu_->toggle();
    }
    if(vrButtons_.wasPressed(ButtonAction::Recenter) && headset_)
    {
        headset_->recenter();
        hudFollow_.recenter();
    }
    if(vrButtons_.wasPressed(ButtonAction::StandUp))
    {
        standOrSit();
    }
}

void App::voiceButtonChanged(bool held)
{
    if(held == vrVoiceButton_)
    {
        return;
    }
    vrVoiceButton_ = held;
    if(pushToTalk_)
    {
        // Talking while it's held; let go (or no longer the microphone's),
        // quiet again, if it's what turned it on.
        if(held)
        {
            setMicrophone(true);
            vrVoiceTalking_ = voice_->talking();
        }
        else if(vrVoiceTalking_)
        {
            setMicrophone(false);
            vrVoiceTalking_ = false;
        }
    }
    else if(held)
    {
        setMicrophone(!voice_->talking());
    }
}

std::string App::voiceText() const
{
    using State = voice::VoiceClient::State;
    switch(voice_->state())
    {
    case State::Off:
        return "Voice off";
    case State::NotAllowed:
        return "No voice here";
    case State::Connecting:
        return voice_->failing() ? "Voice: trying again" : "Voice: connecting";
    case State::Connected:
        break;
    }
    if(voice_->talking() && voice_->input().failed())
    {
        return "No microphone";
    }
    if(voice_->talking() && voice_->moderatorMuted())
    {
        return "Muted by a moderator";
    }
    return voice_->talking() ? "Mic on" : "Mic off";
}

std::vector<std::string> App::ourNames() const
{
    std::vector<std::string> names;
    const auto* login = session_ ? session_->login() : nullptr;
    if(!login)
    {
        return names;
    }
    if(const AvatarName* name = avatarNames_ ? avatarNames_->get(login->agentId) : nullptr)
    {
        names.push_back(name->legacyFirstName);
        names.push_back(name->username);
        names.push_back(name->displayName);
    }
    return names;
}

void App::noticeMention(const Uuid& from, std::string_view text)
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(sounds_ && login && from != login->agentId && mentions(text, ourNames()))
    {
        sounds_->ui(SoundManager::UiSound::ChatMention);
    }
}

void App::updateUiSounds()
{
    using Ui = SoundManager::UiSound;
    // Which kinds are on (the Sound settings).
    const bool menus = settings_->get(setting::kUiSoundMenus);
    for(const Ui s : {Ui::MenuAppear, Ui::MenuSlice0, Ui::Click, Ui::WindowOpen, Ui::WindowClose})
    {
        sounds_->setEnabled(s, menus);
    }
    sounds_->setEnabled(Ui::Alert, settings_->get(setting::kUiSoundAlerts));
    sounds_->setEnabled(Ui::Restart, settings_->get(setting::kUiSoundAlerts));
    sounds_->setEnabled(Ui::NewIncomingIm, settings_->get(setting::kUiSoundChats));
    sounds_->setEnabled(Ui::StartIm, settings_->get(setting::kUiSoundChats));
    sounds_->setEnabled(Ui::ChatMention, settings_->get(setting::kUiSoundMentions));
    sounds_->setEnabled(Ui::MoneyUp, settings_->get(setting::kUiSoundMoney));
    sounds_->setEnabled(Ui::MoneyDown, settings_->get(setting::kUiSoundMoney));
    sounds_->setEnabled(Ui::TeleportOut, settings_->get(setting::kUiSoundTeleports));
    sounds_->setEnabled(Ui::Snapshot, settings_->get(setting::kUiSoundShutter));

    UiSoundState& was = uiSoundState_;
    // Pages opened or closed (the main menu, someone's profile).
    const bool menuOpen = mainMenu_ && mainMenu_->isOpen() && !homeShown();
    const bool profileOpen = profilePage_ && profilePage_->isOpen();
    if(menuOpen != was.menuOpen || profileOpen != was.profileOpen)
    {
        const bool opened = (menuOpen && !was.menuOpen) || (profileOpen && !was.profileOpen);
        sounds_->ui(opened ? Ui::WindowOpen : Ui::WindowClose);
    }
    was.menuOpen = menuOpen;
    was.profileOpen = profileOpen;
    // A script's dialog or an offer come.
    const size_t notices = scriptDialogs_.waiting() + (offers_ ? offers_->waiting() : 0);
    if(notices > was.notices)
    {
        sounds_->ui(Ui::Alert);
    }
    was.notices = notices;
    // A call to answer: the alert, and again every few seconds while it
    // waits (easily missed with a headset on).
    constexpr double kRingEvery = 5.0;
    const size_t calls = calls_.invitations().size();
    const double now = callNow();
    if(calls > was.calls || (calls > 0 && now - was.ringedAt > kRingEvery))
    {
        sounds_->ui(Ui::Alert);
        was.ringedAt = now;
    }
    was.calls = calls;
    // L$ come or gone (more than L$1, as the official viewer's threshold);
    // not the balance first heard.
    const std::optional<int32_t> balance = session_ ? session_->balance() : std::nullopt;
    if(balance && was.balance && std::abs(*balance - *was.balance) > 1)
    {
        sounds_->ui(*balance > *was.balance ? Ui::MoneyUp : Ui::MoneyDown);
    }
    was.balance = balance;
    // A teleport's start (asked for, or the region moving us).
    const bool teleporting = session_ && session_->teleport().state != session::TeleportState::None;
    if(teleporting && !was.teleporting)
    {
        sounds_->ui(Ui::TeleportOut);
    }
    was.teleporting = teleporting;
}

void App::updateSounds(const render::Scene& scene)
{
    soundAssets_->update();
    // Someone started a conversation with us (UISndNewIncomingIMSession).
    if(ims_ && ims_->takeNewIncoming() > 0)
    {
        sounds_->ui(SoundManager::UiSound::NewIncomingIm);
    }
    updateUiSounds();
    sounds_->updateUi();
    if(!world_ || !originHandle_)
    {
        return;
    }
    const uint64_t origin = *originHandle_;
    const glm::dvec3 corner(static_cast<double>(origin >> 32),
                            static_cast<double>(origin & 0xFFFFFFFFu), 0.0);
    // A linkset's root (or an avatar's seat's).
    const auto rootOf = [&](const world::Object* o)
    {
        for(int depth = 0; depth < 16 && o->parentId != 0; depth++)
        {
            const world::Object* parent = world_->object(o->region, o->parentId);
            if(!parent)
            {
                break;
            }
            o = parent;
        }
        return o;
    };
    // What we sit on (its root; null: standing): its sounds go where we go,
    // across borders too (llaudiosourcevo.cpp).
    const world::Object* seat = nullptr;
    if(agentKey_)
    {
        if(const world::Object* me = world_->object(agentKey_->region, agentKey_->localId);
           me && me->parentId != 0)
        {
            seat = rootOf(me);
        }
    }
    const auto locate = [&](const world::ObjectKey& key) -> std::optional<SoundManager::Source>
    {
        const world::Object* o = world_->object(key.region, key.localId);
        if(!o)
        {
            return std::nullopt;
        }
        SoundManager::Source s;
        s.object = o->id;
        s.sound = o->sound;
        s.events = o->soundEvents;
        s.hud = objects_->onHud(*o, *world_, avatars_.get());
        if(!s.hud)
        {
            const auto frame = objects_->objectFrame(*o, *world_, *originHandle_, avatars_.get());
            if(!frame)
            {
                return std::nullopt; // its parent isn't here yet
            }
            s.position = glm::vec3((*frame)[3]);
            s.audible = parcelSounds_.canHear(corner + glm::dvec3(s.position)) ||
                        (seat && rootOf(o) == seat);
        }
        return s;
    };
    const render::Camera& c = scene.camera;
    sounds_->update(objects_->soundSources(), locate, c.position, c.forward(), c.up);

    // A scene position's region and where in it.
    auto regionAt = [&](const glm::vec3& p)
    {
        const glm::dvec3 g = corner + glm::dvec3(p);
        constexpr double kWidth = world::kRegionWidth;
        const double rx = std::floor(g.x / kWidth) * kWidth;
        const double ry = std::floor(g.y / kWidth) * kWidth;
        return std::pair(static_cast<uint64_t>(rx) << 32 | static_cast<uint64_t>(ry),
                         glm::vec2(static_cast<float>(g.x - rx), static_cast<float>(g.y - ry)));
    };

    // Footsteps: on the highest of the land and the objects under a foot.
    if(avatars_)
    {
        const AvatarView::GroundBelow ground = [&](const glm::vec3& top,
                                                   float depth) -> std::optional<AvatarView::Ground>
        {
            std::optional<AvatarView::Ground> best;
            const auto [handle, local] = regionAt(top);
            if(const world::RegionTerrain* terrain = world_->terrain(handle))
            {
                const float land = terrain->heightAt(local.x, local.y);
                if(land <= top.z && land >= top.z - depth)
                {
                    best = AvatarView::Ground{land, std::nullopt};
                }
            }
            if(const auto hit = objects_->groundBelow(corner + glm::dvec3(top), depth))
            {
                const auto height = static_cast<float>(hit->height);
                if(!best || height > best->height)
                {
                    const world::Object* o = world_->object(hit->prim.region, hit->prim.localId);
                    best = AvatarView::Ground{height, static_cast<uint8_t>(o ? o->material : 0)};
                }
            }
            return best;
        };
        for(const AvatarView::Footstep& step : avatars_->footsteps(*world_, origin, ground))
        {
            if(parcelSounds_.canHear(corner + glm::dvec3(step.position)))
            {
                sounds_->footstep(step.position, step.material);
            }
        }
    }

    // Wind: the region's where we are, less our own motion.
    const uint64_t ticks = SDL_GetTicksNS();
    const float seconds = lastSoundTicks_
                              ? std::min(static_cast<float>(ticks - lastSoundTicks_) * 1e-9f, 0.25f)
                              : 0.0f;
    lastSoundTicks_ = ticks;
    glm::vec3 weather(0.0f);
    glm::vec3 velocity(0.0f);
    if(agentKey_)
    {
        if(const world::Object* me = world_->object(agentKey_->region, agentKey_->localId))
        {
            velocity = me->velocity;
            if(const world::WindField* wind = world_->wind(agentKey_->region);
               wind && me->parentId == 0)
            {
                weather = world::windVelocity(*wind, glm::vec2(me->position),
                                              static_cast<float>(world::kRegionWidth));
            }
        }
    }
    sounds_->updateWind(weather, velocity, agent_.flying(), seconds);
}

void App::resetSkeleton(const Uuid& avatar, bool animations)
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(!avatars_ || !login)
    {
        return;
    }
    const bool ours = avatar == login->agentId;
    const std::vector<Uuid> stopped = avatars_->resetSkeleton(avatar, animations, ours);
    if(!ours)
    {
        return;
    }
    session_->sendResetSkeleton(animations);
    if(animations)
    {
        session_->stopAnimations(stopped);
        session_->resetAnimationState();
    }
}

void App::peopleAction(const PeopleView::Action& action)
{
    const auto* login = session_->login();
    if(!login)
    {
        return;
    }
    using Kind = PeopleView::Action::Kind;
    switch(action.kind)
    {
    case Kind::Call:
    {
        const AvatarName* name = avatarNames_ ? avatarNames_->get(action.who) : nullptr;
        callPerson(action.who, name ? name->completeName() : std::string("Someone"));
        break;
    }
    case Kind::Message:
    {
        if(rlv_ && !ims_->find(directSession(login->agentId, action.who)) &&
           !rlv_->canStartIm(action.who))
        {
            rlvTell("Starting a conversation with them is restricted at the moment.");
            break;
        }
        const Uuid session =
            ims_->start(login->agentId, action.who, action.name, std::chrono::system_clock::now());
        if(sounds_)
        {
            sounds_->ui(SoundManager::UiSound::StartIm);
        }
        mainMenu_->chat().open(session.toString());
        mainMenu_->showTab("chat");
        break;
    }
    case Kind::OfferTeleport:
    {
        log::info("offering '{}' a teleport", action.name);
        OfferAnswer a;
        a.offerTeleportTo = action.who;
        offerAnswers_.push_back({std::move(a), static_cast<double>(SDL_GetTicksNS()) * 1e-9});
        break;
    }
    case Kind::RequestTeleport:
        // LLAvatarActions::teleportRequest: IM_TELEPORT_REQUEST, no id.
        log::info("asking '{}' for a teleport", action.name);
        session_->sendInstantMessage(action.who, Uuid(), ImDialog::TeleportRequest,
                                     "Can I teleport to you?");
        break;
    case Kind::OfferFriendship:
    {
        log::info("offering '{}' friendship", action.name);
        OfferAnswer a;
        a.offerFriendshipTo = action.who;
        offerAnswers_.push_back({std::move(a), static_cast<double>(SDL_GetTicksNS()) * 1e-9});
        break;
    }
    case Kind::EndFriendship:
    {
        log::info("ending the friendship with '{}'", action.name);
        session_->endFriendship(action.who);
        friends_.remove(action.who);
        break;
    }
    case Kind::SetRender:
        log::info("showing '{}' {}", action.name,
                  action.render == PeopleView::Render::Always  ? "always whole"
                  : action.render == PeopleView::Render::Never ? "as a jelly doll"
                                                               : "by the complexity limit");
        complexity_->setChoice(action.who, static_cast<AvatarComplexity::Choice>(action.render));
        decideJellyDolls();
        break;
    case Kind::ResetSkeleton:
        resetSkeleton(action.who, false);
        break;
    case Kind::ResetAnimations:
        resetSkeleton(action.who, true);
        break;
    case Kind::SetRights:
        session_->grantRights(action.who, action.rights);
        friends_.setRightsGiven(action.who, action.rights);
        break;
    case Kind::Profile:
        openProfile(action.who);
        break;
    }
}

bool App::pageEvent(gui::Surface& surface, const glm::vec4& rect, glm::ivec2 size, bool& pressed,
                    const SDL_Event& event)
{
    const bool keyboardFree = !ImGui::GetIO().WantCaptureKeyboard;
    // Typing into a field on it.
    if(surface.typing() && keyboardFree)
    {
        if(event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP)
        {
            surface.key(event.key.key, event.key.mod, event.type == SDL_EVENT_KEY_DOWN);
            return true;
        }
        if(event.type == SDL_EVENT_TEXT_INPUT)
        {
            surface.text(event.text.text);
            return true;
        }
    }
    // The mouse: window coordinates to the page's pixels.
    const float density = SDL_GetWindowPixelDensity(window_.get());
    auto toPage = [&](float x, float y, bool& inside)
    {
        const glm::vec2 pixel = glm::vec2(x, y) * density;
        const glm::vec2 local = (pixel - glm::vec2(rect.x, rect.y)) / glm::vec2(rect.z, rect.w);
        inside = local.x >= 0.0f && local.y >= 0.0f && local.x < 1.0f && local.y < 1.0f;
        return local * glm::vec2(size);
    };
    bool inside = false;
    switch(event.type)
    {
    case SDL_EVENT_MOUSE_MOTION:
    {
        const glm::vec2 at = toPage(event.motion.x, event.motion.y, inside);
        if(inside || pressed)
        {
            surface.pointerMove(at);
        }
        else
        {
            surface.pointerLeave();
        }
        return inside || pressed;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    {
        const glm::vec2 at = toPage(event.button.x, event.button.y, inside);
        if(!inside)
        {
            return false;
        }
        surface.pointerMove(at);
        const int button = event.button.button == SDL_BUTTON_LEFT    ? 0
                           : event.button.button == SDL_BUTTON_RIGHT ? 1
                                                                     : 2;
        surface.pointerButton(button, true);
        pressed = true;
        return true;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP:
    {
        if(!pressed)
        {
            return false;
        }
        const int button = event.button.button == SDL_BUTTON_LEFT    ? 0
                           : event.button.button == SDL_BUTTON_RIGHT ? 1
                                                                     : 2;
        surface.pointerButton(button, false);
        pressed = (SDL_GetMouseState(nullptr, nullptr) &
                   (SDL_BUTTON_LMASK | SDL_BUTTON_RMASK | SDL_BUTTON_MMASK)) != 0;
        return true;
    }
    case SDL_EVENT_MOUSE_WHEEL:
    {
        toPage(event.wheel.mouse_x, event.wheel.mouse_y, inside);
        if(!inside)
        {
            return false;
        }
        // The wheel turned away from us scrolls up.
        surface.scroll(glm::vec2(event.wheel.x, -event.wheel.y));
        return true;
    }
    default:
        return false;
    }
}

namespace
{

// The places the resident wants to see ("g", "gm" or "gma"), from the
// login's agent_region_access (PG, M or A: the preference), else
// agent_access_max (what they may see).
std::string maturityPreference(const session::LoginSuccess& login)
{
    std::string access = login.reply["agent_region_access"].asString();
    if(access.empty())
    {
        access = login.reply["agent_access_max"].asString();
    }
    return access.starts_with('A') ? "gma" : access.starts_with('M') ? "gm" : "g";
}

} // namespace

void App::updateMainMenu()
{
    if(!mainMenu_ || !mainMenu_->isOpen())
    {
        return;
    }
    MainMenu::Status status;
    status.viewerFps = ImGui::GetIO().Framerate;
    if(session_)
    {
        if(const session::Region* main = session_->mainRegion())
        {
            status.region = main->name;
            if(main->stats)
            {
                status.regionFps = main->stats->fps;
                status.timeDilation = main->stats->timeDilation;
            }
            const protocol::Vector3 at = session_->agentPosition();
            status.position = std::format("{:.0f}, {:.0f}, {:.0f}", static_cast<double>(at.x),
                                          static_cast<double>(at.y), static_cast<double>(at.z));
        }
        if(const session::LoginSuccess* login = session_->login())
        {
            status.name = login->name.first;
            const AvatarName* own = avatarNames_->get(login->agentId);
            status.displayName = own && !own->displayName.empty() ? own->displayName
                                 : login->name.last.empty() || login->name.last == "Resident"
                                     ? login->name.first
                                     : login->name.first + " " + login->name.last;
            status.picture = profilePicture_;
            status.balance = session_->balance();
            status.maturity = maturityPreference(*login);
        }
        status.inWorld = session_->state() == session::SessionState::Connected;
        // The parcel we're on, and the names of who has it.
        const auto avatar = [&](const Uuid& id)
        {
            const AvatarName* name = id.isNull() ? nullptr : avatarNames_->get(id);
            return name ? name->completeName() : std::string();
        };
        if(const auto& parcel = parcel_.parcel())
        {
            status.parcel = &*parcel;
            status.parcelOwner =
                parcel->groupOwned ? parcel_.group(parcel->owner) : avatar(parcel->owner);
            status.parcelGroup = parcel_.group(parcel->group);
        }
        if(const auto& estate = parcel_.estate())
        {
            status.estate = &*estate;
            status.estateOwner = avatar(estate->owner);
        }
        status.worn = &worn_;
        status.changing = [this](const Uuid& item) { return currentOutfit_->pending(item); };
        status.wearing = [this](const Uuid& item) { return currentOutfit_->wearing(item); };
        status.baseOutfit = currentOutfit_->baseOutfit();
        status.outfitChanging = currentOutfit_->outfitPending() || !outfitAttachQueue_.empty();
    }
    destinations_->update();
    status.chat = &localChat_;
    status.ims = ims_.get();
    status.chatLogs = chatLogs_.isOpen() ? &chatLogs_ : nullptr;
    if(const auto* login = session_ ? session_->login() : nullptr)
    {
        status.self = login->agentId;
    }
    status.headset = headset_ && headset_->running();
    status.friends = &friends_;
    status.nearby = &nearby_;
    status.names = [this](const Uuid& id) { return avatarNames_->get(id); };
    if(session_ && session_->login())
    {
        peopleSearch_.update(callNow());
        status.peopleFound = &peopleSearch_;
    }
    status.profiles = profiles_.get();
    status.rendering = [this](const Uuid& id) -> std::optional<PeopleView::Rendering>
    {
        PeopleView::Rendering r;
        if(const AvatarComplexity::Info* info = complexity_->find(id))
        {
            r.complexity = info->complexity;
            r.pending = info->pending;
            r.jelly = info->jelly;
        }
        r.reported = renderInfo_->reported(id);
        r.choice = static_cast<PeopleView::Render>(complexity_->choice(id));
        return r;
    };
    if(session_ && session_->state() == session::SessionState::Connected)
    {
        if(const auto handle = session_->agentRegion())
        {
            const protocol::Vector3 p = session_->agentPosition();
            status.here = globalPosition(*handle, glm::vec3(p.x, p.y, p.z));
        }
    }
    // Explore's world map: the grid's map server (while it's shown).
    if(worldMap_ && mainMenu_->tab() == "explore" && session_)
    {
        if(const auto* login = session_->login())
        {
            worldMap_->setServer(login->reply["map-server-url"].asString());
        }
    }
    // Home's map: the regions around ours (while it's shown).
    if(regionMap_ && mainMenu_->tab() == "home")
    {
        std::optional<glm::uvec2> centre;
        if(session_ && session_->state() == session::SessionState::Connected)
        {
            if(const auto* login = session_->login())
            {
                regionMap_->setServer(login->reply["map-server-url"].asString());
            }
            if(const auto handle = session_->agentRegion())
            {
                centre = glm::uvec2(static_cast<uint32_t>(*handle >> 32) / 256,
                                    static_cast<uint32_t>(*handle & 0xFFFFFFFFu) / 256);
            }
        }
        regionMap_->update(centre);
        status.regionMap = regionMap_.get();
    }
    // RLV: where we are, the map and who's near, hidden.
    if(rlv_)
    {
        if(rlv_->locationHidden())
        {
            status.region = "(hidden)";
            status.position.clear();
            status.parcel = nullptr;
            status.estate = nullptr;
            status.here.reset();
        }
        if(rlv_->mapHidden())
        {
            status.regionMap = nullptr;
            status.mapHidden = true;
        }
        if(rlv_->nearbyHidden())
        {
            static const Nearby kNobody;
            status.nearby = &kNobody;
        }
    }
    // Media: the music, and (while the tab shows them) the prims around
    // with media, nearest first.
    status.music = music_.get();
    status.musicAutoPlay = musicAutoPlay_;
    status.parcelMediaPlay = &parcel_.mediaPlay();
    status.primMediaState = [this](const Uuid& object, size_t face) -> std::string
    {
        if(face > 255)
        {
            return {};
        }
        switch(media_->state({object, static_cast<uint8_t>(face)}))
        {
        case MediaFaceState::Playing:
            return "playing";
        case MediaFaceState::Starting:
            return "starting";
        case MediaFaceState::Click:
            return "click it to play";
        case MediaFaceState::Blocked:
            return "stopped: it went outside its allowed sites";
        case MediaFaceState::Unavailable:
            return "media can't play here";
        case MediaFaceState::Off:
        case MediaFaceState::None:
            break;
        }
        return {};
    };
    if(mainMenu_->tab() == "media" && world_ && originHandle_ && session_)
    {
        constexpr size_t kListed = 30;
        constexpr size_t kNamed = 10; // asked for (they're selected to be)
        for(const auto& [id, media] : objectMedia_->all())
        {
            const world::Object* o = world_->object(media.key.region, media.key.localId);
            if(!o || o->id != id)
            {
                continue;
            }
            const auto frame = objects_->objectFrame(*o, *world_, *originHandle_, avatars_.get());
            if(!frame)
            {
                continue;
            }
            status.primMedia.push_back(
                {id, {}, glm::distance(glm::vec3((*frame)[3]), scene_.camera.position), &media});
        }
        status.primMediaTotal = status.primMedia.size();
        std::ranges::sort(status.primMedia, {}, &MainMenu::Status::PrimMedia::distance);
        if(status.primMedia.size() > kListed)
        {
            status.primMedia.resize(kListed);
        }
        for(size_t i = 0; i < status.primMedia.size() && i < kNamed; i++)
        {
            auto& p = status.primMedia[i];
            const auto& key = p.media->key;
            if(const ObjectInfo* info =
                   objectProperties_.get(*session_, key.region, key.localId, p.object))
            {
                p.name = info->name;
            }
        }
    }
    // In a headset: the HUDs we wear that are hidden (temporary ones too;
    // by where they're worn, then name), to show again; the others have
    // title bars.
    status.hudBar = hudOffWindow() && agentKey_ && world_;
    if(status.hudBar && avatars_)
    {
        for(const world::Object* o : ownHuds())
        {
            if(hudPlaceOf(hudKey(*o)).attachment != HudAttachment::Never)
            {
                continue;
            }
            const int point = avatar::attachmentPointFromState(o->state);
            MainMenu::Status::Hud h;
            h.object = o->id;
            const inventory::Item* it =
                inventory_ && !o->attachItemId.isNull() ? inventory_->item(o->attachItemId) : nullptr;
            h.name = it && !it->name.empty() ? it->name : std::string("Object");
            h.point = avatars_->attachmentPointName(point);
            status.huds.push_back(std::move(h));
        }
        std::ranges::sort(status.huds, [](const auto& a, const auto& b)
                          { return std::tie(a.point, a.name) < std::tie(b.point, b.name); });
    }
    status.voiceStatus = [this](const Uuid& id) { return voice_->status(id); };
    status.voice = session_ ? voiceText() : std::string();
    status.microphone = voice_->talking();
    // A call: what it's doing, and whether one can be made (voice on, in
    // the world).
    if(const auto& call = calls_.current())
    {
        using State = VoiceCalls::State;
        const size_t others = call->participants.size();
        status.callLine = call->state == State::Starting     ? "Calling " + call->name + "..."
                          : call->state == State::Ringing    ? "Ringing " + call->name + "..."
                          : call->state == State::Connecting ? "Joining " + call->name + "..."
                          : call->kind == VoiceCalls::Kind::Direct
                              ? "In a call with " + call->name
                              : std::format("{}: {} in the call", call->name, others + 1);
        status.callSession = call->session.toString();
    }
    status.callable = session_ && session_->login() && voice_->enabled();
    if(mainMenu_->tab() == "settings")
    {
        const std::string& page = mainMenu_->settings().pageName();
        const SettingDefinition* mic = settings_->definition(setting::kMicrophone.name);
        if(mic && page == mic->page)
        {
            microphones_->update(static_cast<double>(SDL_GetTicks()) / 1000.0);
            mainMenu_->settings().setList(
                mic->name,
                microphoneChoices(microphones_->names().value_or(std::vector<std::string>{}),
                                  microphones_->names() ? settings_->get(setting::kMicrophone)
                                                        : std::string()));
        }
    }
    mainMenu_->update(status);
    if(mainMenu_->takeProfileWanted() && !status.self.isNull())
    {
        profiles_->request(status.self, true);
    }
    if(const auto where = mainMenu_->takeProfileTeleport())
    {
        teleportToPick(*where);
        mainMenu_->setOpen(false);
    }
    if(const auto link = mainMenu_->takeLink())
    {
        openLink(*link);
    }
    if(const auto action = mainMenu_->takeMediaAction())
    {
        switch(*action)
        {
        case MainMenu::MediaAction::PlayMusic:
            musicAutoPlay_ = true;
            if(!musicWanted_.empty())
            {
                music_->play(musicWanted_);
            }
            break;
        case MainMenu::MediaAction::StopMusic:
            musicAutoPlay_ = false; // until played again
            music_->stop();
            break;
        case MainMenu::MediaAction::Louder:
        case MainMenu::MediaAction::Quieter:
        {
            // The setting (kept; applySettings sets the stream's).
            const int32_t step = *action == MainMenu::MediaAction::Louder ? 10 : -10;
            settings_->set(setting::kMusicVolume, settings_->get(setting::kMusicVolume) + step);
            break;
        }
        }
    }
    if(mainMenu_->takeMicrophone())
    {
        setMicrophone(!voice_->talking());
    }
    if(const auto shown = mainMenu_->takeHudShown())
    {
        // A hidden HUD shown again: in front, where its point puts it.
        const auto huds = ownHuds();
        const auto o = std::ranges::find(huds, *shown, &world::Object::id);
        if(o != huds.end())
        {
            HudPlace place;
            place.attachment = HudAttachment::Always;
            setHudPlace(hudKey(**o), hudIsTemporary(**o), place);
        }
    }
    if(const auto action = mainMenu_->people().takeAction(); action && session_)
    {
        peopleAction(*action);
    }
    // Attaching from inventory, or taking off: the COF follows once the
    // simulator has done it (CurrentOutfit).
    if(const auto action = mainMenu_->takeInventoryAction();
       action && session_ && rlvInventoryAction(*action))
    {
        const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
        const inventory::Item* item = inventory_->item(action->item);
        if(action->kind == MainMenu::InventoryAction::Kind::Attach && item &&
           item->type == inventory::kObject)
        {
            log::info("[inv] Attaching: {}", inventoryPath(item->id));
            const OutfitAttachments::Item attach = OutfitAttachments::toAttach(*item);
            session_->attachFromInventory(std::span(&attach, 1));
            currentOutfit_->attaching(item->id, now);
        }
        else if((action->kind == MainMenu::InventoryAction::Kind::Wear ||
                 action->kind == MainMenu::InventoryAction::Kind::Add) &&
                item && CurrentOutfit::isWearable(*item))
        {
            log::info("[inv] Wearing: {}", inventoryPath(item->id));
            currentOutfit_->wear(item->id, action->kind == MainMenu::InventoryAction::Kind::Add
                                               ? CurrentOutfit::How::Add
                                               : CurrentOutfit::How::Replace);
        }
        else if(action->kind == MainMenu::InventoryAction::Kind::WearOutfit)
        {
            // Only once what's in it is known (or everything would come off).
            const inventory::Folder* folder = inventory_->folder(action->item);
            if(folder &&
               inventoryBrowser_->openLinks(folder->id) == InventoryBrowser::State::Loaded)
            {
                log::info("wearing the outfit '{}'", folder->name);
                currentOutfit_->wearOutfit(folder->id, rlvOutfitHolds());
            }
        }
        else if(action->kind == MainMenu::InventoryAction::Kind::Teleport && item &&
                item->type == inventory::kLandmark && !item->assetId.isNull() &&
                rlvTeleport(rlv::Teleport::Landmark))
        {
            log::info("[inv] Teleporting to the landmark: {}", inventoryPath(item->id));
            session_->teleportToLandmark(item->assetId);
            mainMenu_->setOpen(false);
        }
        else if(action->kind == MainMenu::InventoryAction::Kind::TakeOff && item)
        {
            log::info("[inv] Taking off: {}", inventoryPath(item->id));
            currentOutfit_->takeOff(item->id);
        }
        else if(action->kind == MainMenu::InventoryAction::Kind::Detach)
        {
            if(const auto objects = wornObjects_.find(action->item); objects != wornObjects_.end())
            {
                log::info("[inv] Detaching: {}", inventoryPath(action->item));
                session_->detach(objects->second);
                currentOutfit_->detaching(action->item, now);
                outfit_->forget(action->item); // not put back by a later outfit pass
            }
        }
    }
    // Chat typed on the Chat tab, or the VR keyboard asked for to type it.
    if(const auto said = mainMenu_->chat().takeSay(); said && session_)
    {
        sayIn(said->conversation, said->text);
    }
    if(const auto into = mainMenu_->chat().takeKeyboard())
    {
        keyboardForDialog_.reset();
        keyboardForPurchase_.reset();
        keyboardForChat_ = *into;
        keyboardForSetting_.reset();
        keyboardForMedia_ = false;
        controls_.openKeyboard();
    }
    // A setting to type on the VR keyboard.
    if(const auto setting = mainMenu_->settings().takeKeyboard())
    {
        keyboardForDialog_.reset();
        keyboardForPurchase_.reset();
        keyboardForChat_.reset();
        keyboardForSetting_ = *setting;
        keyboardForMedia_ = false;
        controls_.openKeyboard();
    }
    if(mainMenu_->takeQuit())
    {
        running_ = false; // as closing the window
    }
    if(mainMenu_->takeLogOut() && session_)
    {
        mainMenu_->setOpen(false);
        handleLoginAction({LoginAction::Kind::LogOut, {}});
    }
    // Search's chosen place or event.
    if(const auto where = mainMenu_->search().takeTeleport(); where && session_)
    {
        if(rlvTeleport(rlv::Teleport::Landmark))
        {
            teleportToPick(*where, rlv::Teleport::Landmark);
            mainMenu_->setOpen(false);
        }
    }
    // A call asked for on the menu: hung up, or a conversation's.
    if(const auto call = mainMenu_->takeCallAction())
    {
        if(call->hangUp)
        {
            calls_.hangUp();
        }
        else if(const auto session = Uuid::parse(call->session))
        {
            callSession(*session);
        }
    }
    // The world map's chosen spot.
    if(const auto where = mainMenu_->worldMap().takeTeleport(); where && session_)
    {
        if(rlvTeleport(rlv::Teleport::Location))
        {
            teleportToPick(*where, rlv::Teleport::Location);
            mainMenu_->setOpen(false);
        }
    }
    if(const auto where = mainMenu_->takeTeleport(); where && session_)
    {
        if(const auto location = session::parseLocation(*where);
           location && rlvTeleport(rlv::Teleport::Landmark))
        {
            log::info("teleporting to {} (from Destinations)", location->region);
            session_->teleportTo(*location);
            mainMenu_->setOpen(false);
        }
    }
}

bool App::cursorFree() const
{
    if(!camera_.firstPerson() || (headset_ && headset_->running()))
    {
        return false;
    }
    const bool* keys = SDL_GetKeyboardState(nullptr);
    const bool tab =
        keyBindings_.held(KeyAction::FreeCursor, keys) && !ImGui::GetIO().WantCaptureKeyboard;
    return tab || controls_.menuPointer().has_value() || controls_.pageOpen();
}

bool App::mouseCaptured() const
{
    return camera_.firstPerson() && !cursorFree() && !(headset_ && headset_->running());
}

bool App::sitting() const
{
    if(!world_ || !agentKey_)
    {
        return false;
    }
    const world::Object* me = world_->object(agentKey_->region, agentKey_->localId);
    return me && me->parentId != 0;
}

bool App::sittingOnGround() const
{
    static const Uuid kSitGround = *Uuid::parse("1a2bd58e-87ff-0df8-0b4c-53e047b0bb6e");
    const auto* login = session_ ? session_->login() : nullptr;
    const auto* playing = login && world_ ? world_->animations(login->agentId) : nullptr;
    return playing && std::ranges::any_of(*playing, [](const world::PlayingAnimation& p)
                                          { return p.id == kSitGround; });
}

void App::updateControls(render::Scene& scene)
{
    VrControls::Input input;
    input.eye = scene.camera.position;
    input.forward = glm::normalize(scene.camera.target - scene.camera.position);
    // In the lobby the panels stand in the world: a fixed anchor.
    input.anchor = lobby_ ? glm::vec3(0.0f) : vr_.placed ? vr_.base : scene.camera.position;
    input.now = static_cast<double>(SDL_GetTicks()) / 1000.0;
    vrAim_.reset();
    const bool headset = vr_.placed && headsetFrame_ && headsetFrame_->render;
    if(!headset)
    {
        vrSqueeze_ = false;
        pointer_.setTurning(false);
        voiceButtonChanged(false);
    }
    if(headset)
    {
        // The controllers: their aim rays, triggers (pressed past most of
        // the way, let go past half), menu buttons (B, Y; a Vive's menu
        // button) and sticks; the menu opens at the hand and follows it.
        const uint64_t aimTicks = SDL_GetTicksNS();
        const float aimSeconds =
            vrAimTicks_ ? static_cast<float>(aimTicks - vrAimTicks_) * 1e-9f : 0.0f;
        vrAimTicks_ = aimTicks;
        for(size_t h = 0; h < 2; h++)
        {
            const xr::HeadsetFrame::Hand& hand = headsetFrame_->hands[h];
            VrControls::Pointer& p = input.pointers[h];
            vrHandTracked_[h] = hand.tracked;
            if(!hand.tracked)
            {
                vrTrigger_[h] = false;
                vrSqueeze_ = h == controllerBindings_.mainHand() ? false : vrSqueeze_;
                vrAimSmoothing_[h].reset();
                continue;
            }
            // Steadied where the controller's tracked, before it's put in
            // the scene: the avatar's moving and turning aren't smoothed.
            xr::Pose steadied = hand.aim;
            steadied.orientation = vrAimSmoothing_[h].update(hand.aim.orientation, aimSeconds);
            const xr::Pose aim = vrHandToScene(steadied);
            p.active = true;
            // From our avatar's index fingertip (as it is unanimated), along
            // the controller's aim; the controller's own, when the arms
            // don't follow it.
            p.origin = vrArmsAnimated() ? aim.position : vrFingertip(h).value_or(aim.position);
            p.direction = glm::normalize(aim.orientation * glm::vec3(1.0f, 0.0f, 0.0f));
            if(h == controllerBindings_.mainHand())
            {
                vrAimOrientation_ = aim.orientation; // turns what it holds
                vrSqueeze_ = hand.squeeze > (vrSqueeze_ ? 0.4f : 0.7f);
            }
            p.held =
                glm::normalize(vrHandToScene(hand.aim).orientation * glm::vec3(1.0f, 0.0f, 0.0f));
            vrTrigger_[h] = hand.trigger > (vrTrigger_[h] ? 0.4f : 0.7f);
            p.button = vrTrigger_[h];
            p.menu = hand.secondary;
            p.stick = hand.stick;
            p.menuAt = vrHandToScene(hand.grip).position + glm::vec3(0.0f, 0.0f, 0.12f);
            // What the snapshot camera's held by: the grip's place, the
            // aim's turn.
            vrHandPoses_[h] =
                SnapshotCamera::Pose{vrHandToScene(hand.grip).position, aim.orientation};
            const xr::Pose grip = vrHandToScene(hand.grip);
            vrGripPoses_[h] = SnapshotCamera::Pose{grip.position, grip.orientation};
        }
        pointer_.setTurning(vrSqueeze_);
        // Both controllers: the main hand's menu button is the menus', the
        // other's the microphone's (pressed: on or off; with push to talk,
        // on while held), as is a free input set to it.
        const size_t main = controllerBindings_.mainHand();
        const size_t off = controllerBindings_.offHand();
        const bool bothHands =
            !lobby_ && headsetFrame_->hands[0].tracked && headsetFrame_->hands[1].tracked;
        if(bothHands)
        {
            input.pointers[off].menu = false;
        }
        voiceButtonChanged((bothHands && headsetFrame_->hands[off].secondary) ||
                           (!lobby_ && vrButtons_.isHeld(ButtonAction::Microphone)));
        if(input.pointers[main].active)
        {
            vrAim_ =
                PointerController::Ray{input.pointers[main].origin, input.pointers[main].direction,
                                       std::nullopt, 0, vrAimOrientation_};
        }
        if(lobby_)
        {
            walkLobby(input, input.forward);
        }
    }
    else if(camera_.firstPerson() || lobby_)
    {
        // The mouse: through the center dot, or the cursor while it's free
        // (always, in the lobby); the left button presses, the right one
        // (held) opens the menu (in the lobby it looks around instead).
        int width = 0;
        int height = 0;
        SDL_GetWindowSize(window_.get(), &width, &height);
        float x = 0.0f;
        float y = 0.0f;
        SDL_MouseButtonFlags buttons = SDL_GetMouseState(&x, &y);
        if(!cursorFree() && !lobby_)
        {
            x = static_cast<float>(width) * 0.5f;
            y = static_cast<float>(height) * 0.5f;
        }
        // --pointer (and --click-at's press): the mouse's stand-in, for
        // trying the pages without one.
        if(pointerOverride_)
        {
            x = (*pointerOverride_)[0] * static_cast<float>(width);
            y = (*pointerOverride_)[1] * static_cast<float>(height);
            const bool clicking =
                clickedTicks_ && SDL_GetTicksNS() - clickedTicks_ <= 200'000'000ull;
            buttons = clicking ? SDL_BUTTON_LMASK : 0;
        }
        const bool overUi = (cursorFree() || lobby_) && ImGui::GetIO().WantCaptureMouse;
        const bool focused = SDL_GetKeyboardFocus() == window_.get() || pointerOverride_;
        if(width > 0 && height > 0 && focused && !overUi)
        {
            const glm::vec2 ndc(2.0f * x / static_cast<float>(width) - 1.0f,
                                1.0f - 2.0f * y / static_cast<float>(height));
            const float aspect = static_cast<float>(width) / static_cast<float>(height);
            const glm::mat4 inverse =
                glm::inverse(scene.camera.projection(aspect) * scene.camera.view());
            const glm::vec4 far = inverse * glm::vec4(ndc, 1.0f, 1.0f);
            VrControls::Pointer& p = input.pointers[1];
            p.active = true;
            p.origin = scene.camera.position;
            p.direction = glm::normalize(glm::vec3(far) / far.w - scene.camera.position);
            p.button = (buttons & SDL_BUTTON_LMASK) != 0;
            p.menu = !lobby_ && (buttons & SDL_BUTTON_RMASK) != 0;
            p.active = !(lobby_ && camera_.dragging());
        }
    }
    // A pointer that isn't a controller (the mouse in first person or the
    // lobby): its ray as a pose, to drag the snapshot camera by.
    mousePose_.reset();
    if(!headset && input.pointers[1].active)
    {
        const glm::vec3 f = input.pointers[1].direction;
        glm::vec3 left = glm::cross(glm::vec3(0.0f, 0.0f, 1.0f), f);
        left = glm::length(left) > 1e-4f ? glm::normalize(left) : glm::vec3(0.0f, 1.0f, 0.0f);
        mousePose_ = SnapshotCamera::Pose{input.pointers[1].origin,
                                          glm::quat_cast(glm::mat3(f, left, glm::cross(f, left)))};
    }
    controlsPointed_ = controls_.update(input);
    updateCameraGrab();
    placeCamera(scene);
    updateHudDrag(input.now);
    // The main menu on a panel while it's open in first person or VR (placed
    // from where the eyes are now); over the window otherwise.
    // The login screen instead, on the same panel, in a headset until
    // we're in the world.
    const bool loginOnPanel = lobby_;
    if(loginOnPanel != pageIsLogin_ && (loginOnPanel || mainMenu_))
    {
        pageIsLogin_ = loginOnPanel;
        if(loginOnPanel)
        {
            // Where the scene's marker says (or in front of where the
            // lobby starts, facing it), 90 cm across.
            setPanelPage(loginScreen_->surface(), LoginScreen::kSize, 0.00125f);
            const auto [center, facing] = loginPanelPlace();
            controls_.openPageAt(center, facing, glm::vec3(0.0f));
        }
        else
        {
            controls_.closePage();
            setPanelPage(mainMenu_->surface(), MainMenu::kSize);
        }
    }
    const bool menuOnPanel =
        loginOnPanel || (mainMenu_ && mainMenu_->isOpen() && !loginScreenShown() &&
                         (camera_.firstPerson() || (headset_ && headset_->running())));
    if(menuOnPanel && !controls_.pageOpen())
    {
        controls_.openPage();
    }
    else if(!menuOnPanel && controls_.pageOpen())
    {
        controls_.closePage();
    }

    // The right pointer's presses not on the controls: the world's. On the
    // desktop with the center dot, the mouselook button scripts take.
    const VrControls::Pointed& right = controlsPointed_[mainPointer()];
    if(right.pressed)
    {
        if(headset || cursorFree())
        {
            primaryPress();
        }
        else if(camera_.firstPerson())
        {
            agent_.setMouselookButton(true);
            mouselookPressed_ = true;
        }
    }
    if(right.released)
    {
        if(mouselookPressed_)
        {
            agent_.setMouselookButton(false);
            mouselookPressed_ = false;
        }
        else
        {
            primaryRelease();
        }
    }
    // Held on something that isn't touched: sit on it.
    constexpr uint64_t kSitHold = 600'000'000ull;
    if(sitHold_ && SDL_GetTicksNS() - sitHold_->sinceTicks > kSitHold)
    {
        const auto& hover = pointer_.hover();
        if(hover && !hover->hud && hover->key == sitHold_->key)
        {
            sitOn(*hover);
        }
        sitHold_.reset();
    }

    std::array<std::optional<glm::vec3>, VrControls::kPointers> worldHits{};
    if(const auto& hover = pointer_.hover(); hover && !hover->hud && headset)
    {
        worldHits[1] = hover->hit.position;
    }
    else if(hover && hover->hud && headset && vrAim_)
    {
        // On a HUD (its hit is in HUD space): where the ray meets its panel.
        if(const auto hit = hudPanelHit(scene.hud, vrAim_->origin, vrAim_->direction))
        {
            worldHits[1] = vrAim_->origin + vrAim_->direction * hit->distance;
        }
    }
    controls_.addTo(scene, headset, worldHits);
    scene.panels.insert(scene.panels.end(), cameraPanels_.begin(), cameraPanels_.end());
    if(headset)
    {
        addControllers(scene);
    }
    // The minimap on the wrist of the hand that walks, as a watch: on the
    // back of the hand, its top toward the fingers.
    // (only while that controller's tracked: its last pose would hang there)
    if(minimapShown_ && headset && vrHandTracked_[controllerBindings_.offHand()])
    {
        if(const auto& hand = vrHandPoses_[controllerBindings_.offHand()])
        {
            const glm::vec3 forward = hand->forward();
            const glm::vec3 up = hand->up();
            glm::mat4 frame(1.0f);
            frame[0] = glm::vec4(glm::normalize(glm::cross(forward, up)), 0.0f);
            frame[1] = glm::vec4(forward, 0.0f);
            frame[2] = glm::vec4(up, 0.0f);
            frame[3] = glm::vec4(hand->position - forward * 0.07f + up * 0.04f, 1.0f);
            render::Panel watch;
            watch.frame = frame;
            watch.size = glm::vec2(MinimapPage::kSize);
            watch.metersPerPixel = MinimapPage::kMetersPerPixel;
            watch.image = minimapPage_->surface().texture();
            scene.panels.push_back(std::move(watch));
        }
    }
}

bool App::clickSits(const PointerController::Hover& hover) const
{
    return !hover.hud && !hover.attachment && hover.clickAction == world::ClickAction::Sit &&
           !sitting() && (!rlv_ || rlv_->canSit());
}

void App::primaryPress()
{
    // What a press would touch (the transparent pick, as the official left
    // click chooses) decides what clicking does.
    const auto& pressed = pointer_.pressed();
    if(pressed && clickSits(*pressed))
    {
        sitOn(*pressed);
        return;
    }
    pressPointer();
    const auto& hover = pointer_.hover();
    if(hover && !hover->hud && !hover->attachment && !hover->touchable && !pointer_.carrying() &&
       !sitting())
    {
        sitHold_ = SitHold{hover->key, SDL_GetTicksNS()};
    }
}

void App::radialMenuOpening()
{
    // What the pointer's on: the menu offers what can be done to it
    // (radialMenu).
    menuTarget_.reset();
    if(const auto& pressed = pointer_.pressed(); pressed && !pressed->hud)
    {
        MenuTarget target{*pressed, {}, {}};
        const auto& hover = pointer_.hover();
        if(hoverInfo_ && hover && hover->key == pressed->key)
        {
            target.touchName = hoverInfo_->touchName;
            target.sitName = hoverInfo_->sitName;
        }
        menuTarget_ = std::move(target);
    }
    controls_.setMenu(radialMenu());
}

void App::primaryRelease()
{
    sitHold_.reset();
    releasePointer();
}

void App::sitOn(const PointerController::Hover& hover)
{
    if(!session_ || !world_ || !objects_ || !originHandle_)
    {
        return;
    }
    const world::Object* object = world_->object(hover.key.region, hover.key.localId);
    if(!object || object->type != world::ObjectType::Prim || !rlvSit(*object))
    {
        return;
    }
    // Where on it, in its frame (as the official viewer's "Sit Here").
    glm::vec3 offset(0.0f);
    if(const auto frame = objects_->objectFrame(*object, *world_, *originHandle_, avatars_.get()))
    {
        const glm::mat3 rotation(*frame);
        offset = glm::transpose(rotation) * (hover.hit.position - glm::vec3((*frame)[3]));
    }
    log::info("sitting on {}", object->id.toString());
    session_->requestSit(object->region, object->id, {offset.x, offset.y, offset.z});
    releasePointer();
}

void App::releasePointer()
{
    media_->release();
    if(session_)
    {
        pointer_.release(*session_);
    }
    ik_.reaching = false; // eases back to the animation
    ik_.pressed.reset();
}

void App::updateIk(const render::Scene& scene, const std::optional<PointerController::Ray>& ray)
{
    const auto* login = session_ ? session_->login() : nullptr;
    if(!avatars_ || !login)
    {
        return;
    }
    const uint64_t now = SDL_GetTicksNS();
    const float seconds =
        ik_.lastTicks == 0 ? 0.0f : std::min(static_cast<float>(now - ik_.lastTicks) * 1e-9f, 0.1f);
    ik_.lastTicks = now;
    // How far towards a value in `seconds`, by half-life.
    auto towards = [&](float halfLife) { return 1.0f - std::exp2(-seconds / halfLife); };

    if(vr_.placed && headsetFrame_ && headsetFrame_->render)
    {
        updateVrIk(scene, login->agentId);
        updateOthersIk(login->agentId, seconds);
        sendAttention(login->agentId, true, static_cast<double>(now) * 1e-9,
                      scene.camera.target - scene.camera.position);
        return;
    }
    // The head: at what the pointer's on, or along its ray; following it
    // with the official look-at's lag (HEAD_LOOKAT_LAG_HALF_LIFE).
    std::optional<glm::vec3> look;
    if(const auto& hover = pointer_.hover(); hover && !hover->hud && ray)
    {
        look = hover->hit.position;
    }
    else if(ray)
    {
        look = ray->origin + ray->direction * 10.0f;
    }
    if(look)
    {
        ik_.lookPoint =
            ik_.lookWeight <= 0.0f ? *look : glm::mix(ik_.lookPoint, *look, towards(0.15f));
    }
    ik_.lookWeight = glm::mix(ik_.lookWeight, look ? 1.0f : 0.0f, towards(0.15f));

    // The left hand (as the official editing motion, lleditingmotion.cpp):
    // reaching while pressing (following the drag: on what
    // was pressed, or along the pointer's ray as far as it was), easing
    // back after.
    if(ray)
    {
        ik_.rayOrigin = ray->origin;
    }
    if(ik_.reaching && ray)
    {
        const auto& hover = pointer_.hover();
        ik_.reachPoint = hover && !hover->hud && ik_.pressed && hover->key == *ik_.pressed
                             ? hover->hit.position
                             : ray->origin + ray->direction * ik_.pressDistance;
    }
    ik_.handWeight = glm::mix(ik_.handWeight, ik_.reaching ? 1.0f : 0.0f, towards(0.08f));

    avatar::IkGoals goals;
    if(ik_.lookWeight > 0.001f)
    {
        goals.lookAt = ik_.lookPoint;
        goals.lookAtWeight = ik_.lookWeight;
    }
    if(ik_.reachPoint && ik_.handWeight > 0.001f)
    {
        goals.leftHand = avatar::IkGoals::Effector{*ik_.reachPoint, std::nullopt, ik_.handWeight};
    }
    addOscBones(goals);
    const bool any =
        goals.lookAt || goals.leftHand || !goals.chains.empty() || goals.gaze || goals.lids;
    avatars_->setIk(login->agentId, any ? std::optional(goals) : std::nullopt);
    updateOthersIk(login->agentId, seconds);
    sendAttention(login->agentId, look.has_value(), static_cast<double>(now) * 1e-9,
                  scene.camera.target - scene.camera.position);
}

xr::Pose App::vrWrist(size_t h) const
{
    // The wrist a little behind the grip, the hand turned from the grip's
    // axes to the wrist's. The grip's +X (OpenXR's -Z) runs through the
    // closed fist from the little finger to the thumb, its -Y (OpenXR's +X)
    // is the left palm's normal and its +Y the right's; so the knuckles'
    // line (the wrist's +X, pinky to index) lies along the grip's +X, the
    // palm (the wrist's -Z) faces the way the spec says, and the fingers
    // (the wrist's +Y on the left, -Y on the right) come out along the
    // grip's -Z, across the handle.
    constexpr float kWristBehindGrip = 0.08f;
    static const std::array<glm::quat, 2> kGripToWrist = {
        glm::quat_cast(glm::mat3(glm::vec3(1, 0, 0), glm::vec3(0, 0, -1), glm::vec3(0, 1, 0))),
        glm::quat_cast(glm::mat3(glm::vec3(1, 0, 0), glm::vec3(0, 0, 1), glm::vec3(0, -1, 0)))};
    const xr::HeadsetFrame::Hand& hand = headsetFrame_->hands[h];
    const xr::Pose grip = vrHandToScene(hand.grip);
    const glm::quat held = glm::normalize(grip.orientation * kGripToWrist[h]);
    // Across the handle the fingers point down a little from the laser (as
    // far as the handle leans): swung onto the aim's +X, they point along it.
    const glm::vec3 out(0.0f, h == 0 ? 1.0f : -1.0f, 0.0f);
    const glm::vec3 across = held * out;
    const glm::vec3 points = vrHandToScene(hand.aim).orientation * glm::vec3(1.0f, 0.0f, 0.0f);
    // (the shortest turn from one to the other; none if they're opposed)
    const float along = glm::dot(across, points);
    const glm::vec3 axis = glm::cross(across, points);
    const glm::quat swing = along > -0.99f
                                ? glm::normalize(glm::quat(1.0f + along, axis.x, axis.y, axis.z))
                                : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    const glm::quat wrist = glm::normalize(swing * held);
    return {grip.position - wrist * out * (kWristBehindGrip * vr_.handScale), wrist};
}

std::optional<glm::vec3> App::vrFingertip(size_t h) const
{
    const world::Object* me =
        world_ && agentKey_ ? world_->object(agentKey_->region, agentKey_->localId) : nullptr;
    const auto tip = me && avatars_ ? avatars_->indexTip(*me, h) : std::nullopt;
    if(!tip)
    {
        return std::nullopt;
    }
    const xr::Pose wrist = vrWrist(h);
    return wrist.position + wrist.orientation * *tip;
}

void App::updateVrIk(const render::Scene& scene, const Uuid& self)
{
    const world::Object* me =
        world_ && agentKey_ ? world_->object(agentKey_->region, agentKey_->localId) : nullptr;
    if(!me)
    {
        return;
    }
    const avatar::Skeleton& skeleton = avatars_->base().skeleton;
    avatar::IkGoals goals;

    // The head where the headset is (its eyes on the headset's), the spine
    // reaching for it: the torso, chest, neck and head by name (a chain up
    // from mHead would take the folded Bento mSpine3 and mSpine4 for the
    // torso and chest).
    const render::Camera& c = scene.camera;
    const glm::vec3 forward = glm::normalize(c.target - c.position);
    const glm::vec3 up = glm::normalize(c.up);
    const glm::quat head =
        glm::quat_cast(glm::mat3(forward, glm::normalize(glm::cross(up, forward)), up));
    if(const auto eyes = avatars_->eyesFromHead(*me))
    {
        goals.head = avatar::IkGoals::Effector{c.position - head * *eyes, head, 1.0f};
    }
    // Moving (walking, running, flying), the head goes with the animation
    // (its lean and bob), the headset's movements on top; standing, where
    // the headset is. Eased, so starting and stopping don't jerk it.
    const uint64_t now = SDL_GetTicksNS();
    const float seconds =
        vr_.headTicks ? std::min(static_cast<float>(now - vr_.headTicks) * 1e-9f, 0.1f) : 0.0f;
    vr_.headTicks = now;
    {
        constexpr float kMovingFrom = 0.2f; // m/s: none below
        constexpr float kMovingAt = 1.0f;   // all from here
        constexpr float kHalfLife = 0.1f;   // seconds
        const float speed = glm::length(glm::vec2(me->velocity.x, me->velocity.y));
        const float target =
            me->parentId != 0
                ? 0.0f
                : std::clamp((speed - kMovingFrom) / (kMovingAt - kMovingFrom), 0.0f, 1.0f);
        vr_.headWithAnimation +=
            (target - vr_.headWithAnimation) * (1.0f - std::exp2(-seconds / kHalfLife));
        goals.headWithAnimation = vr_.headWithAnimation;
    }

    // The hands where the controllers are (unless the arms are as animated),
    // their fingers as the wearer's: as they're tracked, else closed as the
    // grip and trigger are (eased: a Vive's grip is only a button).
    const std::array<int, 2> wrists = {skeleton.find("mWristLeft"), skeleton.find("mWristRight")};
    for(size_t h = 0; h < 2; h++)
    {
        if(!headsetFrame_->hands[h].tracked || wrists[h] < 0 || vrArmsAnimated())
        {
            continue;
        }
        const xr::Pose wrist = vrWrist(h);
        avatar::IkGoals::Chain chain;
        chain.joint = wrists[h];
        chain.length = 3;
        chain.goal = {wrist.position, wrist.orientation, 1.0f};
        chain.limits = false; // the hands go where the wearer's do
        goals.chains.push_back(chain);

        const xr::HeadsetFrame::Hand& hand = headsetFrame_->hands[h];
        constexpr float kHalfLife = 0.04f; // seconds
        vr_.gripped[h] += (glm::vec2(hand.squeeze, hand.trigger) - vr_.gripped[h]) *
                          (1.0f - std::exp2(-seconds / kHalfLife));
        if(!settings_->get(setting::kVrFingers))
        {
            continue;
        }
        avatar::HandPose pose;
        if(hand.fingers)
        {
            for(size_t f = 0; f < avatar::kFingers; f++)
            {
                pose.fingers[f] = {(*hand.fingers)[f], 1.0f};
            }
        }
        else
        {
            pose = avatar::gripPose(h, vr_.gripped[h].x, vr_.gripped[h].y);
        }
        const auto turns = avatar::fingerTurns(skeleton, h, pose);
        goals.turns.insert(goals.turns.end(), turns.begin(), turns.end());
    }
    // The body under the head, stepping after it (vr.steps); the room
    // follows the head past the leash.
    goals.steps = vrSteps();
    headset_->setLeash(goals.steps ? kVrStepsLeash : xr::Headset::kDefaultLeash);
    if(goals.steps.has_value() != vr_.stepsLogged)
    {
        vr_.stepsLogged = goals.steps.has_value();
        log::info("VR: the body {}",
                  goals.steps ? "steps after the head" : "stays put (the room follows the head)");
    }
    addOscBones(goals);
    avatars_->setIk(self, goals.chains.empty() && !goals.head && !goals.gaze && !goals.lids
                              ? std::nullopt
                              : std::optional(goals));

    // Send motion here: (boneid, position, rotation). goals.head and
    // goals.chains are in the scene's space; goals.turns (the fingers) are
    // (joint, rotation from its parent, weight), ready to go as they are,
    // by Skeleton::boneNumber: whoever receives them gives them back to
    // setIk for that avatar.
}

void App::updateControllerModel(size_t h)
{
    HandController& c = handControllers_[h];
    const int hand = static_cast<int>(h);
    const std::string profile = headset_->controllerProfile(hand);
    if(profile != c.profile)
    {
        // Another controller (or none): looked for anew.
        c = HandController{};
        c.profile = profile;
    }
    if(c.load)
    {
        std::optional<LoadedController> model;
        {
            const std::lock_guard lock(c.load->mutex);
            if(!c.load->done)
            {
                return;
            }
            model = std::move(c.load->model);
        }
        c.load.reset();
        if(model)
        {
            // Made into meshes and pictures here (the renderer's).
            ControllerLook look;
            const auto upload = [&](std::vector<gui::Pixels>& images, bool srgb)
            {
                std::vector<image::TextureData> data;
                data.reserve(images.size());
                for(gui::Pixels& p : images)
                {
                    image::TextureData t;
                    t.levels = image::buildMipChain(image::MipLevel{static_cast<uint32_t>(p.size.x),
                                                                    static_cast<uint32_t>(p.size.y),
                                                                    std::move(p.rgba)});
                    data.push_back(std::move(t));
                }
                std::vector<const image::TextureData*> uploads;
                for(const image::TextureData& t : data)
                {
                    uploads.push_back(&t);
                }
                return uploads.empty() ? std::vector<render::GpuTexture>()
                                       : renderer_->uploadTextures(uploads, srgb);
            };
            look.textures = upload(model->pictures, true);
            look.surfaces = upload(model->surfaces, false);
            const auto at = [](const std::vector<render::GpuTexture>& list,
                               int i) -> const render::GpuTexture*
            {
                return i >= 0 && static_cast<size_t>(i) < list.size()
                           ? &list[static_cast<size_t>(i)]
                           : nullptr;
            };
            for(const ControllerPart& part : model->parts)
            {
                look.meshes.push_back(renderer_->createMesh(part.vertices, part.indices));
                // As the model has it (glTF's PBR, or as SteamVR's shines).
                render::PbrMaterial m;
                m.albedo = at(look.textures, part.picture);
                m.orm = at(look.surfaces, part.surface);
                m.baseColorFactor = part.color;
                m.roughness = part.roughness;
                m.metallic = part.metallic;
                m.occlusionStrength = 0.0f; // (the maps' R isn't occlusion)
                look.materials.push_back(m);
            }
            log::info("VR: the {} controller's model shown ({} parts)", h == 0 ? "left" : "right",
                      look.meshes.size());
            c.look = std::move(look);
        }
        return;
    }
    if(c.look || !jobs_)
    {
        return;
    }
    // The runtime's own, asked a few times (it may not have it till the
    // controller's on).
    static constexpr int kRuntimeTries = 5;
    static constexpr double kRetrySeconds = 2.0;
    const double now = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    if(headset_->givesControllerModels() && c.runtimeTries < kRuntimeTries)
    {
        if(now - c.askedAt < kRetrySeconds)
        {
            return;
        }
        c.askedAt = now;
        c.runtimeTries++;
        std::vector<uint8_t> file = headset_->controllerModel(hand);
        if(file.empty())
        {
            return;
        }
        c.runtimeTries = kRuntimeTries; // (unreadable: SteamVR's next)
        c.load = std::make_shared<ControllerLoad>();
        jobs_->submit(
            [load = c.load, file = std::move(file)]
            {
                auto model = loadGltfController(file);
                const std::lock_guard lock(load->mutex);
                load->model = std::move(model);
                load->done = true;
            });
        return;
    }
    if(!c.steamVrTried && !c.profile.empty())
    {
        c.steamVrTried = true;
        const std::string name = steamVrModelName(c.profile, hand);
        if(name.empty())
        {
            log::info("VR: no model known for {}", c.profile);
            return;
        }
        c.load = std::make_shared<ControllerLoad>();
        jobs_->submit(
            [load = c.load, name]
            {
                std::optional<LoadedController> model;
                if(const auto folder = xr::steamVrRenderModel(name))
                {
                    model = loadSteamVrController(*folder);
                }
                else
                {
                    log::info("VR: SteamVR's model {} isn't installed", name);
                }
                const std::lock_guard lock(load->mutex);
                load->model = std::move(model);
                load->done = true;
            });
    }
}

void App::addControllers(render::Scene& scene)
{
    // While the arms are as animated; always in the lobby (no body there).
    if(!vrArmsAnimated() && !lobby_)
    {
        return;
    }
    if(!controllerMesh_)
    {
        const ControllerModel model = makeControllerModel();
        controllerMesh_ = renderer_->createMesh(model.vertices, model.indices);
    }
    // In front of what's around (the panels are over the world: they'd hide
    // a hand held in front of them). The stand-in: dark plastic.
    render::PbrMaterial material;
    material.baseColorFactor = glm::vec4(0.16f, 0.17f, 0.2f, 1.0f);
    material.roughness = 0.6f;
    material.metallic = 0.0f;
    for(size_t h = 0; h < 2; h++)
    {
        if(headset_)
        {
            updateControllerModel(h);
        }
        const HandController& c = handControllers_[h];
        if(c.look)
        {
            // The real one, at the grip.
            const auto& grip = vrGripPoses_[h];
            if(!vrHandTracked_[h] || !grip)
            {
                continue;
            }
            const glm::mat4 at =
                glm::translate(glm::mat4(1.0f), grip->position) * glm::mat4_cast(grip->rotation);
            for(size_t i = 0; i < c.look->meshes.size(); i++)
            {
                render::ObjectDraw draw{&c.look->meshes[i], at, c.look->materials[i]};
                draw.inFront = true;
                scene.objects.push_back(draw);
            }
            continue;
        }
        // The stand-in, along the aim.
        const auto& pose = vrHandPoses_[h];
        if(!vrHandTracked_[h] || !pose)
        {
            continue;
        }
        render::ObjectDraw draw{&*controllerMesh_,
                                glm::translate(glm::mat4(1.0f), pose->position) *
                                    glm::mat4_cast(pose->rotation),
                                material};
        draw.inFront = true;
        scene.objects.push_back(draw);
    }
}

std::optional<glm::vec3> App::attentionPoint(const ViewerEffects::Target& target, bool look)
{
    const glm::dvec3 corner(static_cast<double>(*originHandle_ >> 32),
                            static_cast<double>(*originHandle_ & 0xFFFFFFFFu), 0.0);
    const glm::vec3 offset(static_cast<float>(target.position[0]),
                           static_cast<float>(target.position[1]),
                           static_cast<float>(target.position[2]));
    if(target.object.isNull())
    {
        // Global.
        return glm::vec3(glm::dvec3(target.position[0], target.position[1], target.position[2]) -
                         corner);
    }
    // What it's at: found once, then checked.
    const world::Object* object = nullptr;
    if(const auto it = ik_.targetKeys.find(target.object); it != ik_.targetKeys.end())
    {
        object = world_->object(it->second.region, it->second.localId);
        object = object && object->id == target.object ? object : nullptr;
    }
    if(!object)
    {
        for(const auto& [key, o] : world_->objects())
        {
            if(o.id == target.object)
            {
                ik_.targetKeys[target.object] = key;
                object = &o;
                break;
            }
        }
    }
    if(!object)
    {
        return std::nullopt;
    }
    if(object->type == world::ObjectType::Avatar)
    {
        // An avatar: its head, the offset in world axes for free looks and
        // mouselook, turned by the avatar otherwise (llhudeffectlookat.cpp,
        // llhudeffectpointat.cpp calcTargetPosition).
        const auto head = avatars_->jointPosition(*object, *world_, "mHead", *originHandle_);
        if(!head)
        {
            return std::nullopt;
        }
        const bool worldAxes = look && (target.type == ViewerEffects::kLookFreeLook ||
                                        target.type == ViewerEffects::kLookMouselook);
        const glm::quat turn =
            worldAxes
                ? glm::quat(1.0f, 0.0f, 0.0f, 0.0f)
                : glm::quat_cast(glm::mat3(avatars_->rootFrame(*object, *world_, *originHandle_)));
        return *head + turn * offset;
    }
    const auto frame = objects_->objectFrame(*object, *world_, *originHandle_, avatars_.get());
    if(!frame || objects_->onHud(*object, *world_, avatars_.get()))
    {
        return std::nullopt;
    }
    return glm::vec3((*frame)[3]) + glm::quat_cast(glm::mat3(*frame)) * offset;
}

void App::updateOthersIk(const Uuid& self, float seconds)
{
    if(!world_ || !originHandle_ || !objects_ || !avatars_)
    {
        return;
    }
    auto towards = [&](float halfLife) { return 1.0f - std::exp2(-seconds / halfLife); };
    // The avatars here, by id.
    std::unordered_map<Uuid, const world::Object*> here;
    for(const world::ObjectKey& key : world_->avatarKeys())
    {
        if(const world::Object* o = world_->object(key.region, key.localId))
        {
            here[o->id] = o;
        }
    }
    const auto& received = ik_.effects.received();
    for(const auto& [id, attention] : received)
    {
        if(id != self && here.contains(id))
        {
            ik_.others.try_emplace(id);
        }
    }
    for(auto it = ik_.others.begin(); it != ik_.others.end();)
    {
        const Uuid& id = it->first;
        App::Ik::Other& o = it->second;
        const auto r = received.find(id);
        std::optional<glm::vec3> look;
        std::optional<glm::vec3> point;
        if(r != received.end() && here.contains(id))
        {
            if(r->second.look)
            {
                look = attentionPoint(*r->second.look, true);
            }
            if(r->second.point)
            {
                point = attentionPoint(*r->second.point, false);
            }
        }
        if(look)
        {
            o.lookPoint =
                o.lookWeight <= 0.0f ? *look : glm::mix(o.lookPoint, *look, towards(0.15f));
        }
        o.lookWeight = glm::mix(o.lookWeight, look ? 1.0f : 0.0f, towards(0.15f));
        if(point)
        {
            o.pointPoint =
                o.pointWeight <= 0.0f ? *point : glm::mix(o.pointPoint, *point, towards(0.08f));
        }
        o.pointWeight = glm::mix(o.pointWeight, point ? 1.0f : 0.0f, towards(0.08f));
        avatar::IkGoals goals;
        if(o.lookWeight > 0.001f)
        {
            goals.lookAt = o.lookPoint;
            goals.lookAtWeight = o.lookWeight;
        }
        if(o.pointWeight > 0.001f)
        {
            // The official editing motion points with the left arm.
            goals.leftHand = avatar::IkGoals::Effector{o.pointPoint, std::nullopt, o.pointWeight};
        }
        if(!goals.lookAt && !goals.leftHand && !look && !point)
        {
            avatars_->setIk(id, std::nullopt);
            it = ik_.others.erase(it);
            continue;
        }
        avatars_->setIk(id, goals);
        ++it;
    }
    // Avatars gone: their attention forgotten.
    std::vector<Uuid> gone;
    for(const auto& [id, attention] : received)
    {
        if(!here.contains(id))
        {
            gone.push_back(id);
        }
    }
    for(const Uuid& id : gone)
    {
        ik_.effects.forget(id);
    }
}

void App::sendAttention(const Uuid& self, bool looking, double seconds,
                        const glm::vec3& cameraForward)
{
    if(!session_ || !world_ || !originHandle_ || !objects_)
    {
        return;
    }
    const glm::dvec3 corner(static_cast<double>(*originHandle_ >> 32),
                            static_cast<double>(*originHandle_ & 0xFFFFFFFFu), 0.0);
    auto global = [&](const glm::vec3& p)
    {
        const glm::dvec3 g = corner + glm::dvec3(p);
        return std::array<double, 3>{g.x, g.y, g.z};
    };
    std::optional<ViewerEffects::Target> lookAt;
    std::optional<ViewerEffects::Target> pointAt;
    if(ik_.reaching && ik_.reachPoint)
    {
        // Pressing: pointing at it and looking at it (as lltoolgrab.cpp):
        // the point in the object's own frame, so it moves with it; for
        // anything else (an avatar), where it is.
        ViewerEffects::Target target;
        target.position = global(*ik_.reachPoint);
        const world::Object* object =
            ik_.pressed ? world_->object(ik_.pressed->region, ik_.pressed->localId) : nullptr;
        if(object && object->type == world::ObjectType::Prim)
        {
            if(const auto frame =
                   objects_->objectFrame(*object, *world_, *originHandle_, avatars_.get()))
            {
                const glm::vec3 local = glm::inverse(glm::quat_cast(glm::mat3(*frame))) *
                                        (*ik_.reachPoint - glm::vec3((*frame)[3]));
                target.object = object->id;
                target.position = {local.x, local.y, local.z};
            }
        }
        target.type = ViewerEffects::kPointGrab;
        pointAt = target;
        target.type = ViewerEffects::kLookSelect;
        lookAt = target;
    }
    else if(const world::Object* me = avatars_ && agentKey_
                                          ? world_->object(agentKey_->region, agentKey_->localId)
                                          : nullptr)
    {
        constexpr int kSkull = 2;
        const auto head = avatars_->attachmentFrame(*me, *world_, kSkull, *originHandle_);
        const glm::vec3 offset = head ? ik_.lookPoint - glm::vec3((*head)[3]) : glm::vec3(0.0f);
        if(const auto gaze = oscGazeDirection(*me))
        {
            // Eye tracking: a free look where the eyes do (others' viewers
            // turn our eyes, and head, towards it).
            const glm::vec3 d = *gaze * 2.0f;
            lookAt = ViewerEffects::Target{ViewerEffects::kLookFreeLook, self, {d.x, d.y, d.z}};
        }
        else if(camera_.firstPerson() && glm::length(cameraForward) > 1e-4f)
        {
            // First person: a mouselook look, the camera's direction in
            // world axes (as llagentcamera.cpp updateLookAt).
            const glm::vec3 d = glm::normalize(cameraForward);
            lookAt = ViewerEffects::Target{ViewerEffects::kLookMouselook, self, {d.x, d.y, d.z}};
        }
        else if(looking && ik_.lookWeight > 0.5f && glm::length(offset) > 0.01f)
        {
            // The cursor: a free look at ourselves, an offset from our head
            // in world axes; only its direction, 2 m long, as the official
            // one (it doesn't tell where we're looking further off).
            const glm::vec3 d = glm::normalize(offset) * 2.0f;
            lookAt = ViewerEffects::Target{ViewerEffects::kLookFreeLook, self, {d.x, d.y, d.z}};
        }
        else if(glm::length(cameraForward) > 1e-4f)
        {
            // No cursor in the view: idle, looking 2 m ahead the way the
            // camera does, an offset in our avatar's own frame (as
            // llagentcamera.cpp updateLookAt with the mouse still).
            const glm::quat body =
                glm::quat_cast(glm::mat3(avatars_->rootFrame(*me, *world_, *originHandle_)));
            const glm::vec3 d = glm::inverse(body) * (glm::normalize(cameraForward) * 2.0f);
            lookAt = ViewerEffects::Target{ViewerEffects::kLookIdle, self, {d.x, d.y, d.z}};
        }
    }
    ik_.effects.update([&](const session::Session::AttentionEffect& e)
                       { session_->sendAttention(e); }, lookAt, pointAt, seconds);
}

void App::logOutBeforeExit()
{
    if(!session_)
    {
        return;
    }
    // Tell the region we're leaving, so the avatar doesn't linger until the
    // circuit times out. update() gives up on its own after a few seconds.
    log::info("shutdown: logging out");
    voice_->stop();
    session_->requestLogout();
    while(session_ && session_->state() == session::SessionState::LoggingOut)
    {
        SDL_Delay(10);
        updateSession();
    }
    endSession();
    log::info("shutdown: logged out");
}

// Top-right corner: frames per second and frame times over the last second
// (average and worst), with a graph of recent frames.
void App::drawFpsOverlay()
{
    if(frameTimes_.empty())
    {
        return;
    }
    float total = 0.0f;
    float worst = 0.0f;
    size_t count = 0;
    for(auto it = frameTimes_.rbegin(); it != frameTimes_.rend() && total < 1000.0f; ++it)
    {
        total += *it;
        worst = std::max(worst, *it);
        count++;
    }
    const float average = total / static_cast<float>(count);

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    constexpr float kMargin = 10.0f;
    ImGui::SetNextWindowPos(
        ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - kMargin, viewport->WorkPos.y + kMargin),
        ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::SetNextWindowBgAlpha(0.5f);
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    if(ImGui::Begin("##fps", nullptr, kFlags))
    {
        ImGui::Text("%.0f FPS", static_cast<double>(average > 0.0f ? 1000.0f / average : 0.0f));
        ImGui::Text("%.2f ms avg, %.2f ms worst", static_cast<double>(average),
                    static_cast<double>(worst));
        ImGui::PlotLines("##frames", frameTimes_.data(), static_cast<int>(frameTimes_.size()), 0,
                         nullptr, 0.0f, std::max(33.3f, worst), ImVec2(200.0f, 40.0f));
        // Where the main thread's time goes (averages, stages over 0.05 ms).
        const FrameProfile::Times stages = profile_.average();
        for(size_t i = 0; i < FrameProfile::kStageCount; i++)
        {
            if(stages[i] >= 0.05f)
            {
                ImGui::Text("%-9s %5.2f ms", FrameProfile::kNames[i],
                            static_cast<double>(stages[i]));
            }
        }
    }
    ImGui::End();
}

// What was decided for the rigged mesh worn by the avatar inspected
// (ObjectView::wornReports), as text: for finding why some draws wrong.
std::string App::wornMeshText()
{
    const auto shortId = [](const Uuid& id) { return id.toString().substr(0, 8); };
    const auto modeName = [](assets::DiffuseAlphaMode mode) -> std::string_view
    {
        switch(mode)
        {
        case assets::DiffuseAlphaMode::None:
            return "none";
        case assets::DiffuseAlphaMode::Blend:
            return "blend";
        case assets::DiffuseAlphaMode::Mask:
            return "mask";
        case assets::DiffuseAlphaMode::Emissive:
            return "emissive";
        case assets::DiffuseAlphaMode::Default:
            return "default";
        }
        return "?";
    };
    std::string text;
    for(const ObjectView::RiggedReport& r : objects_->wornReports())
    {
        std::string name = "?";
        const world::Object* root =
            world_ ? world_->object(r.root.region, r.root.localId) : nullptr;
        if(root && session_)
        {
            if(const auto* info =
                   objectProperties_.get(*session_, root->region, root->localId, root->id))
            {
                name = info->name;
            }
        }
        text += std::format("'{}' (attached {}, prim {}) mesh {} {}, detail {}\n", name,
                            r.root.localId, r.key.localId, shortId(r.mesh),
                            r.animated ? "animesh (own skeleton)" : "rigged (wearer's skeleton)",
                            r.detail);
        text += std::format("  determinants: frame {:+.3f}, bind shape {:+.3f}; mirrored joints "
                            "{} of {}\n",
                            r.rootDeterminant, r.bindShapeDeterminant, r.mirroredJoints, r.joints);
        if(r.faces.empty())
        {
            text += "  (mesh not loaded)\n";
        }
        for(const ObjectView::FaceReport& f : r.faces)
        {
            text += std::format("  face {}: ", f.face);
            if(!f.skipped.empty())
            {
                text += std::format("not drawn ({})\n", f.skipped);
                continue;
            }
            const std::string drawn = f.blend ? std::string("BLENDED")
                                      : f.alphaCutoff >= 0.0f
                                          ? std::format("MASKED at {:.2f}", f.alphaCutoff)
                                      : f.opaque ? std::string("OPAQUE (alpha ignored)")
                                                 : std::string("OPAQUE");
            text += std::format(
                "{} {}{}; texture {} alpha {}; material {} {}{}; tint alpha {:.2f}, glow {:.2f}\n",
                f.pbr ? "PBR" : "legacy", drawn, f.doubleSided ? ", double sided" : "",
                shortId(f.texture),
                f.textureAlpha ? image::alphaModeName(*f.textureAlpha) : "not loaded",
                f.legacy.isNull() ? std::string("none") : shortId(f.legacy), f.legacyState,
                f.alphaMode
                    ? std::format(", mode {} cutoff {:.2f}", modeName(*f.alphaMode), f.maskCutoff)
                    : std::string(),
                static_cast<double>(f.tintAlpha), static_cast<double>(f.glow));
        }
    }
    return text;
}

void App::drawWornMeshWindow()
{
    if(!ImGui::Begin("Worn mesh", &showWornMesh_))
    {
        ImGui::End();
        return;
    }
    std::string text = wornMeshText();
    if(text.empty())
    {
        text = agentKey_ ? "No rigged mesh worn (or none in view)." : "Not in world.";
    }
    if(ImGui::Button("Copy"))
    {
        ImGui::SetClipboardText(text.c_str());
    }
    ImGui::SameLine();
    if(ImGui::Button("Log"))
    {
        log::info("worn mesh:\n{}", text);
    }
    ImGui::Separator();
    ImGui::TextUnformatted(text.c_str());
    ImGui::End();
}

std::optional<world::ObjectKey> App::dumpTarget() const
{
    if(dumpAvatar_.empty() || dumped_ || !world_)
    {
        return std::nullopt;
    }
    if(dumpAvatar_ == "self")
    {
        return agentKey_;
    }
    const auto id = Uuid::parse(dumpAvatar_);
    auto lower = [](std::string t)
    {
        std::ranges::transform(t, t.begin(), [](unsigned char c) { return std::tolower(c); });
        return t;
    };
    const std::string wanted = lower(dumpAvatar_);
    for(const auto& [key, o] : world_->objects())
    {
        if(o.type != world::ObjectType::Avatar)
        {
            continue;
        }
        if(id ? o.id == *id
              : lower(o.firstName + " " + o.lastName).find(wanted) != std::string::npos)
        {
            return key;
        }
    }
    return std::nullopt;
}

void App::dumpAvatar(const world::Object& avatar)
{
    const world::World& world = *world_;
    std::string text =
        std::format("avatar {} {} ({})\n", avatar.firstName, avatar.lastName, avatar.id.toString());
    auto faceText = [&](const world::TextureFace& f)
    {
        std::string t = f.texture.toString();
        if(avatars_)
        {
            if(const auto bake = avatars_->bakeId(world, avatar, f.texture))
            {
                t += " (bake -> " + bake->toString() + ")";
            }
        }
        t += std::format(" color {:.3f} {:.3f} {:.3f} {:.3f}", f.color.r, f.color.g, f.color.b,
                         f.color.a);
        if(f.fullbright())
        {
            t += " fullbright";
        }
        if(f.shiny() || f.bump())
        {
            t += std::format(" shiny {} bump {}", f.shiny(), f.bump());
        }
        if(f.glow > 0.0f)
        {
            t += std::format(" glow {:.2f}", f.glow);
        }
        if(!f.material.isNull())
        {
            t += " legacy material " + f.material.toString();
        }
        if(f.repeats != glm::vec2(1.0f) || f.offset != glm::vec2(0.0f) || f.rotation != 0.0f)
        {
            t += std::format(" repeats {:.3f} {:.3f} offset {:.3f} {:.3f} rotation {:.3f}",
                             f.repeats.x, f.repeats.y, f.offset.x, f.offset.y, f.rotation);
        }
        if(f.mediaTexGen)
        {
            t += std::format(" mediaTexGen {:#x}", f.mediaTexGen);
        }
        return t;
    };

    // The appearance: its bakes (texture entry), visual parameters, hover.
    if(const world::World::Appearance* a = world.appearance(avatar.id))
    {
        text += std::format("appearance: {} visual params, hover {:.3f}\n", a->visualParams.size(),
                            a->hover.z);
        for(size_t i = 0; i < a->faces.size(); i++)
        {
            if(!a->faces[i].texture.isNull())
            {
                text += std::format("  slot {}: {}\n", i, faceText(a->faces[i]));
            }
        }
        std::string params;
        for(const uint8_t v : a->visualParams)
        {
            params += std::format("{} ", v);
        }
        text += "  visual params: " + params + "\n";
    }
    else
    {
        text += "no appearance yet\n";
    }
    if(const auto* playing = world.animations(avatar.id))
    {
        text += "animations:";
        for(const auto& p : *playing)
        {
            text += " " + p.id.toString();
        }
        text += "\n";
    }

    // Its attachments, prim by prim, as received.
    std::vector<const world::Object*> roots;
    for(const auto& [key, o] : world.objects())
    {
        if(o.region == avatar.region && o.parentId == avatar.localId)
        {
            roots.push_back(&o);
        }
    }
    for(const world::Object* root : roots)
    {
        std::string name = "?";
        if(session_)
        {
            if(const auto* info =
                   objectProperties_.get(*session_, root->region, root->localId, root->id))
            {
                name = info->name;
            }
        }
        const int point = ((root->state & 0xF0) >> 4) | ((root->state & 0x0F) << 4);
        text += std::format("attachment '{}' at point {} (local {})\n", name, point, root->localId);
        std::vector<const world::Object*> prims{root};
        for(const auto& [key, o] : world.objects())
        {
            if(o.region == root->region && o.parentId == root->localId)
            {
                prims.push_back(&o);
            }
        }
        for(const world::Object* o : prims)
        {
            const bool mesh = (o->sculptType & world::SculptType::Mask) == world::SculptType::Mesh;
            text += std::format("  prim {}{}: {} {}, scale {:.3f} {:.3f} {:.3f}{}\n", o->localId,
                                o == root ? " (root)" : "", mesh ? "mesh" : "prim",
                                mesh ? o->sculptTexture.toString() : std::string(), o->scale.x,
                                o->scale.y, o->scale.z, o->animatedMesh ? ", animesh" : "");
            const world::FaceOverrides* overrides =
                world.materialOverrides({o->region, o->localId});
            // Faces past the last that differs from the one after it all
            // look alike: up to 8 for mesh.
            const size_t faces = mesh ? 8 : 9;
            for(size_t i = 0; i < faces; i++)
            {
                std::string line = faceText(o->faces[i]);
                for(const auto& [face, material] : o->materials)
                {
                    if(face == i)
                    {
                        line += " PBR " + material.toString();
                    }
                }
                if(overrides)
                {
                    for(const auto& [face, ov] : *overrides)
                    {
                        if(face != i)
                        {
                            continue;
                        }
                        line += " override:";
                        if(ov.baseColor)
                        {
                            line += std::format(" bc {:.3f} {:.3f} {:.3f} {:.3f}", ov.baseColor->r,
                                                ov.baseColor->g, ov.baseColor->b, ov.baseColor->a);
                        }
                        for(size_t t = 0; t < ov.textures.size(); t++)
                        {
                            if(ov.textures[t])
                            {
                                line += std::format(" tex{} {}", t, ov.textures[t]->toString());
                            }
                        }
                        if(ov.alphaMode)
                        {
                            line += std::format(" am {}", static_cast<int>(*ov.alphaMode));
                        }
                        if(ov.metallic)
                        {
                            line += std::format(" mf {:.2f}", *ov.metallic);
                        }
                        if(ov.roughness)
                        {
                            line += std::format(" rf {:.2f}", *ov.roughness);
                        }
                    }
                }
                text += std::format("    face {}: {}\n", i, line);
            }
        }
    }
    if(avatars_)
    {
        text += avatars_->physicsText(world, avatar, *meshes_);
    }
    text += "as drawn:\n" + wornMeshText();
    log::info("dump:\n{}", text);
}

void App::drawEnvironmentWindow()
{
    if(ImGui::Begin("Environment"))
    {
        const EnvironmentManager::Status& s = environment_->status();
        ImGui::Text("%s%s", s.name.c_str(), s.fromRegion ? "" : " (none from the region)");
        if(s.dayLength > 0.0)
        {
            ImGui::Text("Day: %.0f%% through, %.1f hours long", s.position * 100.0,
                        s.dayLength / 3600.0);
        }
        const float up = std::clamp(s.sunDirection.z, -1.0f, 1.0f);
        ImGui::Text("Sun %.0f degrees up", static_cast<double>(glm::degrees(std::asin(up))));
        bool fixed = environment_->dayPosition().has_value();
        if(ImGui::Checkbox("Fixed time of day", &fixed))
        {
            environment_->setDayPosition(
                fixed ? std::optional<float>(static_cast<float>(s.position)) : std::nullopt);
        }
        ImGui::Checkbox("Sun shadows", &shadows_);
        ImGui::Checkbox("HUDs as in VR", &hudAsInVr_);
        ImGui::SetItemTooltip("Where the VR settings put HUDs, on the desktop too");
        float exposure = environment_->exposure();
        if(ImGui::SliderFloat("Exposure", &exposure, 0.1f, 4.0f, "%.2f",
                              ImGuiSliderFlags_Logarithmic))
        {
            environment_->setExposure(exposure);
        }
        if(fixed)
        {
            float position = *environment_->dayPosition();
            if(ImGui::SliderFloat("Time of day", &position, 0.0f, 1.0f))
            {
                environment_->setDayPosition(position);
            }
        }
    }
    ImGui::End();
}

void App::drawTeleportWindow()
{
    if(!session_ || session_->state() != session::SessionState::Connected)
    {
        return;
    }
    if(ImGui::Begin("Teleport"))
    {
        if(const session::Region* main = session_->mainRegion())
        {
            const auto p = session_->agentPosition();
            ImGui::Text("In %s (grid %u, %u)%s", main->name.c_str(), main->gridX(), main->gridY(),
                        session_->agentRegion() == main->handle ? "" : ", arriving");
            if(const auto global = agentGlobalPosition())
            {
                ImGui::Text("Avatar at %.1f, %.1f, %.1f", std::fmod(global->x, 256.0),
                            std::fmod(global->y, 256.0), global->z);
            }
            else
            {
                ImGui::Text("Arrived at %.1f, %.1f, %.1f", static_cast<double>(p.x),
                            static_cast<double>(p.y), static_cast<double>(p.z));
            }
        }
        const session::TeleportStatus& status = session_->teleport();
        const bool idle = status.state == session::TeleportState::None;
        ImGui::BeginDisabled(!idle);
        ImGui::SetNextItemWidth(-80.0f);
        const bool entered = ImGui::InputTextWithHint(
            "##where", "Region/x/y/z or secondlife:// link", teleportInput_.data(),
            teleportInput_.size(), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if(ImGui::Button("Teleport") || entered)
        {
            if(const auto location = session::parseLocation(teleportInput_.data());
               location && rlvTeleport(rlv::Teleport::Location))
            {
                session_->teleportTo(*location);
            }
        }
        if(ImGui::Button("Home") && rlvTeleport(rlv::Teleport::Location))
        {
            session_->teleportHome();
        }
        ImGui::EndDisabled();
        if(!idle)
        {
            ImGui::Text("%s%s%s", std::string(session::teleportStateName(status.state)).c_str(),
                        status.message.empty() ? "" : ": ", status.message.c_str());
        }
        else if(!status.failure.empty())
        {
            ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "%s", status.failure.c_str());
        }
    }
    ImGui::End();
}

void App::addHoverLabel(render::Scene& scene) const
{
    // What a click on what the pointer's on does, and its name: a bubble
    // by where the pointer meets it, the same size on screen at any
    // distance, so it shows in first person and in a headset (in each
    // eye) as on the desktop. On a HUD attachment, on the HUD.
    const auto& hover = pointer_.hover();
    if(!hover || !(hover->touchable || hover->clickAction != world::ClickAction::Touch))
    {
        return;
    }
    static constexpr const char* kActions[] = {"Touch", "Sit",  "Buy",        "Pay",
                                               "Open",  "Play", "Open media", "Zoom"};
    if(hover->clickAction >= std::size(kActions))
    {
        return;
    }
    // The script's own words for touching or sitting (llSetTouchText,
    // llSetSitText), once its properties are in.
    std::string action = kActions[hover->clickAction];
    if(hoverInfo_ && hover->clickAction == world::ClickAction::Touch &&
       !hoverInfo_->touchName.empty())
    {
        action = hoverInfo_->touchName;
    }
    if(hoverInfo_ && hover->clickAction == world::ClickAction::Sit && !hoverInfo_->sitName.empty())
    {
        action = hoverInfo_->sitName;
    }
    render::Label label;
    label.style = render::Label::Style::NameTag;
    label.hud = hover->hud;
    if(label.hud && world_ && objects_)
    {
        const world::Object* o = world_->object(hover->key.region, hover->key.localId);
        const auto surface = o ? objects_->hudSurface(*o, *world_) : std::nullopt;
        if(!surface)
        {
            return;
        }
        label.hudSurface = *surface;
    }
    label.position = hover->hit.position;
    label.overAll = true; // not hidden by what's in front of the point
    label.lines.push_back({std::move(action), glm::vec4(1.0f), 10.0f});
    if(hoverInfo_ && !hoverInfo_->name.empty())
    {
        // (People's names in it made up, and where we are left out: RLV.)
        std::string name = rlv_ && rlv_->namesHidden() ? rlvCensorNames(hoverInfo_->name)
                                                       : hoverInfo_->name;
        if(rlv_ && rlv_->locationHidden())
        {
            name = rlvCensorLocation(std::move(name));
        }
        label.lines.push_back({std::move(name), glm::vec4(0.75f, 0.78f, 0.84f, 1.0f), 9.0f});
    }
    // The interface's panels' color: seen against a night sky too.
    label.background = glm::vec4(0.086f, 0.11f, 0.165f, 0.9f);
    label.raise = 14.0f;
    scene.labels.push_back(std::move(label));
}

void App::addMicrophoneIndicator(render::Scene& scene)
{
    const auto* login = session_ ? session_->login() : nullptr;
    const auto status = login ? voice_->status(login->agentId) : std::nullopt;
    if(!status || !settings_->get(setting::kMicIndicator))
    {
        return;
    }
    const render::Camera& c = scene.camera;
    const glm::vec3 forward = c.forward();
    const glm::vec3 right = glm::normalize(glm::cross(forward, c.up));
    const glm::vec3 up = glm::cross(right, forward);

    render::Panel panel;
    panel.size = glm::vec2(116.0f, 30.0f);
    float below = 0.0f; // the view's middle, at 1 m
    if(headset_ && headset_->running())
    {
        panel.metersPerPixel = 0.0011f;
        below = 0.36f; // (20 degrees down)
    }
    else
    {
        int height = 0;
        SDL_GetWindowSizeInPixels(window_.get(), nullptr, &height);
        const float tangent = std::tan(c.verticalFov * 0.5f);
        panel.metersPerPixel = 2.0f * tangent / static_cast<float>(std::max(height, 1));
        panel.metersPerPixel *= SDL_GetWindowDisplayScale(window_.get());
        below = tangent - panel.metersPerPixel * 34.0f;
    }
    panel.frame = glm::mat4(glm::vec4(right, 0.0f), glm::vec4(up, 0.0f), glm::vec4(-forward, 0.0f),
                            glm::vec4(c.position + forward - up * below, 1.0f));
    panel.boxes.push_back({glm::vec2(0.0f), panel.size, {0.0f, 0.0f, 0.0f, 0.5f}, 8.0f});
    const float power = status->speaking && !status->moderatorMuted ? status->power : 0.0f;
    const glm::vec4 color = status->moderatorMuted ? glm::vec4(0.9f, 0.4f, 0.4f, 1.0f)
                                                   : glm::vec4(VoiceIndicators::color(power), 1.0f);
    constexpr glm::vec4 kEmpty{1.0f, 1.0f, 1.0f, 0.2f};
    panel.boxes.push_back({{10.0f, 10.0f}, glm::vec2(10.0f), color, 5.0f});
    const float level = VoiceIndicators::level(power);
    for(int i = 0; i < 4; i++)
    {
        const float n = static_cast<float>(i);
        const float tall = 6.0f + 4.0f * n;
        panel.boxes.push_back({{86.0f + 6.0f * n, 24.0f - tall},
                               {4.0f, tall},
                               level * 4.0f > n ? color : kEmpty,
                               0.0f});
    }
    panel.texts.push_back({status->moderatorMuted ? "Muted" : "Mic on",
                           {53.0f, 15.0f},
                           15.0f,
                           glm::vec4(1.0f),
                           0.0f});
    scene.panels.push_back(std::move(panel));
}

void App::addCenterDot(render::Scene& scene) const
{
    // First person on a screen, the mouse captured: clicks and the look-at
    // go through the middle of the view, marked by a small dot (a pointer
    // line of no length, all dot), white in a dark ring to show on light
    // and dark alike. Not a crosshair: this is a place to be, not a shooter.
    if(!camera_.firstPerson() || cursorFree() || (headset_ && headset_->running()))
    {
        return;
    }
    const glm::vec3 forward = scene.camera.target - scene.camera.position;
    if(glm::length(forward) < 1e-6f)
    {
        return;
    }
    render::PointerLine dot;
    dot.from = dot.to = scene.camera.position + glm::normalize(forward);
    dot.color = glm::vec4(0.0f, 0.0f, 0.0f, 0.45f);
    dot.dot = 8.0f;
    scene.pointerLines.push_back(dot);
    dot.color = glm::vec4(1.0f, 1.0f, 1.0f, 0.9f);
    dot.dot = 5.0f;
    scene.pointerLines.push_back(dot);
}

namespace
{

// A CSS cursor name as the system's cursor (the usual one for those it
// has none like).
SDL_SystemCursor systemCursor(std::string_view css)
{
    static constexpr std::pair<std::string_view, SDL_SystemCursor> kNames[] = {
        {"pointer", SDL_SYSTEM_CURSOR_POINTER},
        {"text", SDL_SYSTEM_CURSOR_TEXT},
        {"move", SDL_SYSTEM_CURSOR_MOVE},
        {"not-allowed", SDL_SYSTEM_CURSOR_NOT_ALLOWED},
        {"wait", SDL_SYSTEM_CURSOR_WAIT},
        {"progress", SDL_SYSTEM_CURSOR_PROGRESS},
        {"crosshair", SDL_SYSTEM_CURSOR_CROSSHAIR},
        {"ew-resize", SDL_SYSTEM_CURSOR_EW_RESIZE},
        {"col-resize", SDL_SYSTEM_CURSOR_EW_RESIZE},
        {"ns-resize", SDL_SYSTEM_CURSOR_NS_RESIZE},
        {"row-resize", SDL_SYSTEM_CURSOR_NS_RESIZE},
        {"nwse-resize", SDL_SYSTEM_CURSOR_NWSE_RESIZE},
        {"nesw-resize", SDL_SYSTEM_CURSOR_NESW_RESIZE},
    };
    for(const auto& [name, cursor] : kNames)
    {
        if(name == css)
        {
            return cursor;
        }
    }
    return SDL_SYSTEM_CURSOR_DEFAULT;
}

} // namespace

void App::updateCursor()
{
    auto show = [&](SDL_SystemCursor wanted)
    {
        auto& cursor = cursors_[static_cast<size_t>(wanted)];
        if(!cursor)
        {
            cursor.reset(SDL_CreateSystemCursor(wanted));
        }
        if(cursor)
        {
            SDL_SetCursor(cursor.get());
        }
    };
    // Over ImGui's windows (developer), it picks its own cursor. It sets
    // one only when it changes from the last it set: the arrow, as when it
    // last had it.
    ImGuiIO& io = ImGui::GetIO();
    if(io.WantCaptureMouse)
    {
        if(cursorShown_)
        {
            show(SDL_SYSTEM_CURSOR_DEFAULT);
            cursorShown_.reset();
        }
        io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
        return;
    }
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

    // The page under the mouse (the main menu over the window, or a panel
    // the mouse points at), else a hand over what a click does something
    // to (what it does is a label by it: addHoverLabel).
    std::string name = dialogOverWindow() ? dialogPage_->surface().cursor() : std::string();
    if(name.empty() && profileOverWindow())
    {
        name = profilePage_->surface().cursor();
    }
    if(name.empty() && mainMenuOverWindow())
    {
        name = mainMenu_->surface().cursor();
    }
    if(name.empty())
    {
        name = controls_.cursorPointed(1);
    }
    if(const auto& hover = pointer_.hover();
       name.empty() && hover &&
       (hover->touchable || hover->clickAction != world::ClickAction::Touch))
    {
        name = "pointer";
    }
    const SDL_SystemCursor wanted = systemCursor(name);
    if(cursorShown_ == wanted)
    {
        return;
    }
    show(wanted);
    cursorShown_ = wanted;
}

void App::drawUi()
{
    if(developer_)
    {
        ImGui::DockSpaceOverViewport(0, nullptr, ImGuiDockNodeFlags_PassthruCentralNode);
    }

    updateCursor();

    // viewerconfig: its answers, and the home scene it names (unless one
    // was given) once it's here.
    viewerConfig_->update(std::chrono::steady_clock::now(), lobby_);
    if(!homeSceneGiven_ && viewerConfig_->homeSceneVersion() != homeSceneVersion_)
    {
        homeSceneVersion_ = viewerConfig_->homeSceneVersion();
        homeScenePath_ =
            viewerConfig_->homeScene().empty() ? builtInHomeScene_ : viewerConfig_->homeScene();
        loadHomeScene();
        pageIsLogin_ = false; // the login panel placed anew
        boardsMoved_ = true;  // and the boards
    }
    placeBoards();
    updateScriptDialogs();
    updateProfilePage();
    updateCamera();
    updateMinimap();
    if(boards_ && homeShown())
    {
        boards_->setHeadset(headset_ && headset_->running());
        boards_->update();
        // A link clicked: the system's web browser (the viewer has none).
        if(const auto link = boards_->takeLink())
        {
            log::info("opening {} in the web browser", *link);
            if(!SDL_OpenURL(link->c_str()))
            {
                log::warn("the web browser couldn't be opened: {}", SDL_GetError());
            }
        }
    }

    // Logging in: the login screen's (the ImGui panel's without one).
    loginFlow_->observe(session_.get());
    if(!loginScreen_)
    {
        handleLoginAction(loginPanel_->draw(session_.get()));
    }
    else if(loginScreenShown())
    {
        if(updater_)
        {
            loginScreen_->setUpdate(updater_->status());
        }
        loginScreen_->setHeadset(headset_ && headset_->running());
        handleLoginAction(loginScreen_->update(session_.get()));
        if(const auto link = loginScreen_->takeLink())
        {
            log::info("opening {} in the web browser", *link);
            if(!SDL_OpenURL(link->c_str()))
            {
                log::warn("the web browser couldn't be opened: {}", SDL_GetError());
            }
        }
        if(loginScreen_->takeUpdate() && updater_)
        {
            log::info("updates: closing, for the launcher to install it");
            updateAsked_ = true;
            running_ = false;
        }
        if(loginScreen_->takeQuit())
        {
            log::info("quitting, from the login screen");
            running_ = false;
        }
    }
    // Our profile picture, for the account on the login screen.
    if(const auto* login = session_ ? session_->login() : nullptr)
    {
        accountPicture_->update(login->agentId, session_->capability("AgentProfile").value_or(""),
                                [this](const Uuid& image)
                                {
                                    profilePicture_ = image;
                                    if(const auto account = loginFlow_->account())
                                    {
                                        savedLogins_->setImage(*account, image);
                                    }
                                });
    }
    if(developer_)
    {
        drawDeveloperWindows();
        if(loginScreen_)
        {
            handleLoginAction(loginPanel_->drawSessionWindow(session_.get()));
        }
    }
}

void App::drawDeveloperWindows()
{
    if(ImGui::Begin("Stats"))
    {
        const ImGuiIO& io = ImGui::GetIO();
        ImGui::Text("%.1f FPS (%.2f ms)", static_cast<double>(io.Framerate),
                    static_cast<double>(1000.0f / io.Framerate));
        ImGui::Text("GPU driver: %s", renderer_->driverName());
        ImGui::Text("Worker threads: %u (%zu jobs queued)", jobs_->threadCount(),
                    jobs_->pendingCount());
        ImGui::Checkbox("FPS overlay", &showFps_);
        ImGui::Checkbox("Material test scene", &showTestScene_);
        ImGui::Checkbox("PBR terrain shader", &pbrTerrain_);
        ImGui::Checkbox("ImGui demo window", &showDemoWindow_);
        ImGui::Checkbox("Worn mesh inspector", &showWornMesh_);
        // What the pointer is on, and why a click would (or wouldn't) touch it.
        if(const auto& hover = pointer_.hover(); hover && world_)
        {
            if(const world::Object* o = world_->object(hover->key.region, hover->key.localId))
            {
                const world::Object& root = ObjectView::linkRoot(*o, *world_);
                ImGui::Text("Pointer: %s face %d%s", o->id.toString().c_str(), hover->face,
                            hover->hud ? " (HUD)" : "");
                ImGui::Text("  flags %#x, root %s flags %#x: %s, click action %u", o->updateFlags,
                            root.id.toString().c_str(), root.updateFlags,
                            hover->touchable ? "touchable" : "not touchable",
                            static_cast<unsigned>(hover->clickAction));
            }
        }
        else
        {
            ImGui::Text("Pointer: nothing");
        }
        const glm::vec3 target = camera_.target();
        ImGui::Text("Camera target %.1f, %.1f, %.1f", static_cast<double>(target.x),
                    static_cast<double>(target.y), static_cast<double>(target.z));
        if(world_)
        {
            ImGui::Text("Terrain regions: %zu (%zu texture sets ready)", world_->terrain().size(),
                        terrainTextures_.readyCount());
        }
        // Counting thousands of textures and meshes isn't free: twice a
        // second is plenty for reading.
        if(const uint64_t ticks = SDL_GetTicksNS(); ticks - uiStatsTicks_ > 500'000'000ull)
        {
            uiStatsTicks_ = ticks;
            uiTextureStats_ = textures_->stats();
            uiMeshStats_ = meshes_->stats();
        }
        const auto& t = uiTextureStats_;
        ImGui::Text("Textures: %zu resident, %zu loading, %zu downloading, %zu queued, %zu failed",
                    t.resident, t.loading, t.downloading, t.queued, t.failed);
        ImGui::Text("Downloaded: %.1f MB", static_cast<double>(t.bytesDownloaded) / 1e6);
        if(world_)
        {
            const auto o = objects_->stats();
            ImGui::Text("Objects: %zu known, %zu prims drawn (%zu faces), %zu not drawable yet",
                        world_->objects().size(), o.drawn, o.faces, o.skipped);
            ImGui::Text("Prim meshes: %zu cached, %zu generating", o.meshes, o.pending);
            ImGui::Text("Particles: %zu from %zu sources", o.particles, o.particleSources);
            {
                const auto* login = session_ ? session_->login() : nullptr;
                const AvatarComplexity::Info* mine =
                    login ? complexity_->find(login->agentId) : nullptr;
                const auto seen = renderInfo_->seen();
                ImGui::Text("Avatars: %zu jelly dolls of %zu; our complexity %u%s",
                            complexity_->jellyDolls().size(), complexity_->all().size(),
                            mine ? mine->complexity : 0u,
                            seen ? std::format(" ({} of {} around see us over their limit)",
                                               seen->overLimit, seen->reporting)
                                       .c_str()
                                 : "");
            }
            ImGui::Text("Impostors: %zu, %u pictures taken this frame", impostors_.all().size(),
                        renderer_->impostorsCaptured());
            const auto c = worldThread_->cacheStats();
            ImGui::Text("Object cache: %llu hits, %llu misses",
                        static_cast<unsigned long long>(c.hits),
                        static_cast<unsigned long long>(c.misses));
            const auto& m = uiMeshStats_;
            ImGui::Text("Mesh assets: %zu known, %zu levels ready, %zu downloading, %zu decoding, "
                        "%zu failed (%.1f MB); %zu mesh objects drawn",
                        m.meshes, m.lodsReady, m.downloading, m.decoding, m.failed,
                        static_cast<double>(m.bytesDownloaded) / 1e6, o.meshObjects);
        }
        ImGui::TextDisabled("Right-drag: look, wheel: zoom, middle-drag: pan");
        ImGui::TextDisabled("Alt-drag: focus and zoom (Ctrl: orbit, Ctrl+Shift: pan)");
        ImGui::TextDisabled("WASD/arrows: walk and turn (Shift: sideways), E/Q, PgUp/PgDn: "
                            "up/down, Home: fly");
    }
    ImGui::End();

    if(showFps_)
    {
        drawFpsOverlay();
    }
    textureBrowser_->draw();
    drawTeleportWindow();
    drawEnvironmentWindow();
    if(showWornMesh_)
    {
        drawWornMeshWindow();
    }
    if(showDemoWindow_)
    {
        ImGui::ShowDemoWindow(&showDemoWindow_);
    }
}

} // namespace viewer
