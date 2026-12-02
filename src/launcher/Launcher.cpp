#include "Launcher.hpp"

#include "CrashReport.hpp"
#include "LauncherAssets.hpp"
#include "Programs.hpp"
#include "Updater.hpp"
#include "ViewerConfig.hpp"
#include "ViewerSettings.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/core/Log.hpp"
#include "viewer/gui/Gui.hpp"
#include "viewer/llsd/Serialization.hpp"
#include "viewer/net/HttpClient.hpp"

#include <RmlUi/Core.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>

namespace viewer
{

namespace
{

namespace fs = std::filesystem;

// The page's size, in its pixels (and the window's, at the display's scale).
constexpr glm::ivec2 kPageSize{560, 440};

// viewerconfig's newest release, when it comes (from the client's thread).
struct LatestRelease
{
    std::mutex mutex;
    bool answered = false;
    std::optional<ViewerRelease> release;
};

// A crash report's upload, when it's answered (from the client's thread).
struct CrashUpload
{
    std::mutex mutex;
    bool answered = false;
    bool ok = false;
    std::string id;      // viewerconfig's for it, to quote
    std::string problem; // why not
};

class Launcher
{
public:
    Launcher(const Settings& settings, std::vector<std::string> arguments,
             std::optional<int64_t> crashedRun)
        : settings_(settings), arguments_(std::move(arguments)), crashedRun_(crashedRun)
    {
    }

    ~Launcher()
    {
        // The page and the interface before the device they draw with.
        surface_.reset();
        gui_.reset();
        updater_.reset();
        http_.reset();
        if(cursor_)
        {
            SDL_DestroyCursor(cursor_);
        }
        if(device_)
        {
            if(window_)
            {
                SDL_ReleaseWindowFromGPUDevice(device_, window_);
            }
            SDL_DestroyGPUDevice(device_);
        }
        if(window_)
        {
            SDL_DestroyWindow(window_);
        }
        if(initialized_)
        {
            SDL_Quit();
        }
    }

    bool open();
    LaunchChoice run();

private:
    template <typename T>
    void put(const char* variable, T& field, T value)
    {
        if(field != value)
        {
            field = std::move(value);
            model_.DirtyVariable(variable);
        }
    }

    void lookForUpdates();
    void refresh();
    // Crash reports: the newest's question, or none.
    void askAboutCrash();
    void sendCrash();
    void showCrash();
    void handle(const SDL_Event& event);
    void draw();
    // Where the page is in the window: in the middle, at the display's
    // scale or smaller to fit (pixels: x, y, width, height).
    glm::vec4 pageRect() const;
    glm::vec2 toPage(float x, float y) const;

    const Settings& settings_;
    std::vector<std::string> arguments_;
    bool initialized_ = false;
    SDL_Window* window_ = nullptr;
    SDL_GPUDevice* device_ = nullptr;
    SDL_Cursor* cursor_ = nullptr;
    std::string cursorName_;
    std::unique_ptr<gui::Gui> gui_;
    std::unique_ptr<gui::Surface> surface_;
    Rml::DataModelHandle model_;
    std::unique_ptr<net::HttpClient> http_;
    std::unique_ptr<Updater> updater_;
    std::shared_ptr<LatestRelease> latest_ = std::make_shared<LatestRelease>();
    std::string baseUrl_; // viewerconfig's, ending in '/'; empty when it's off
    std::vector<crash::Report> crashes_; // waiting, newest first
    std::shared_ptr<CrashUpload> upload_;
    bool viewerThere_ = false;
    bool installAsked_ = false; // Update clicked: installed once it's downloaded
    std::optional<LaunchChoice> choice_;

    // The page's values (data-model="launcher").
    Rml::String appName_{branding::kName};
    Rml::String version_{VIEWER_VERSION};
    // none (this copy doesn't update itself), looking, uptodate, failed,
    // available, downloading, ready.
    Rml::String stage_ = "looking";
    Rml::String newVersion_;
    Rml::String notes_;
    int progress_ = 0;
    bool required_ = false;
    bool canLaunch_ = true;
    Rml::String problem_;
    std::optional<int64_t> crashedRun_;
    // The crash report asked about: none (""), ask, sending, sent, failed;
    // done (Don't send: Close).
    Rml::String crashStage_;
    Rml::String crashReason_;
    Rml::String crashId_;
    Rml::String crashProblem_;
    bool canSend_ = false;
};

bool Launcher::open()
{
    if(!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
    {
        log::error("SDL_Init failed: {}", SDL_GetError());
        return false;
    }
    initialized_ = true;
    window_ = SDL_CreateWindow(branding::kName, kPageSize.x, kPageSize.y,
                               SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if(!window_)
    {
        log::error("SDL_CreateWindow failed: {}", SDL_GetError());
        return false;
    }
#if !defined(SDL_PLATFORM_WINDOWS)
    // On Windows SDL uses the program's own icon.
    if(SDL_Surface* icon = SDL_LoadPNG_IO(SDL_IOFromConstMem(launcher_embedded::kIconPng,
                                                             sizeof(launcher_embedded::kIconPng)),
                                          true))
    {
        SDL_SetWindowIcon(window_, icon);
        SDL_DestroySurface(icon);
    }
#endif
    // The interface's shaders are SPIR-V: Vulkan.
    device_ = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
    if(!device_ || !SDL_ClaimWindowForGPUDevice(device_, window_))
    {
        log::error("the GPU device couldn't be made: {}", SDL_GetError());
        return false;
    }
    SDL_SetGPUSwapchainParameters(device_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                  SDL_GPU_PRESENTMODE_VSYNC);

    using namespace setting;
    gui::Gui::Options options;
    const fs::path uiDirectory = settings_.get(kUiDirectory);
    const char* base = SDL_GetBasePath();
    options.documents =
        uiDirectory.empty() ? fs::path(base ? base : "") / "assets" / "ui" : uiDirectory;
    options.windowFormat = SDL_GetGPUSwapchainTextureFormat(device_, window_);
    gui_ = gui::Gui::create(device_, options);
    if(!gui_)
    {
        return false;
    }
    gui_->setTheme(settings_.get(kTheme));
    surface_ = gui_->createSurface("launcher", kPageSize);
    if(!surface_)
    {
        return false;
    }
    Rml::DataModelConstructor model = surface_->context()->CreateDataModel("launcher");
    if(!model)
    {
        return false;
    }
    model.Bind("appName", &appName_);
    model.Bind("version", &version_);
    model.Bind("stage", &stage_);
    model.Bind("newVersion", &newVersion_);
    model.Bind("notes", &notes_);
    model.Bind("progress", &progress_);
    model.Bind("required", &required_);
    model.Bind("canLaunch", &canLaunch_);
    model.Bind("problem", &problem_);
    model.Bind("crashStage", &crashStage_);
    model.Bind("crashReason", &crashReason_);
    model.Bind("crashId", &crashId_);
    model.Bind("crashProblem", &crashProblem_);
    model.Bind("canSend", &canSend_);
    const auto event = [&](const char* name, auto action)
    {
        model.BindEventCallback(
            name, [this, action](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
            { action(*this); });
    };
    event("update",
          [](Launcher& l)
          {
              if(l.updater_)
              {
                  l.installAsked_ = true;
                  l.put("problem", l.problem_, Rml::String());
                  l.updater_->download();
              }
          });
    event("install",
          [](Launcher& l)
          {
              if(l.updater_)
              {
                  l.installAsked_ = true;
              }
          });
    event("retry",
          [](Launcher& l)
          {
              if(l.updater_)
              {
                  l.updater_->lookAgain();
              }
          });
    event("desktop",
          [](Launcher& l)
          {
              if(l.canLaunch_ && l.crashStage_.empty())
              {
                  l.choice_ = LaunchChoice::Desktop;
              }
          });
    event("vr",
          [](Launcher& l)
          {
              if(l.canLaunch_ && l.crashStage_.empty())
              {
                  l.choice_ = LaunchChoice::Vr;
              }
          });
    event("sendcrash", [](Launcher& l) { l.sendCrash(); });
    event("showcrash", [](Launcher& l) { l.showCrash(); });
    event("skipcrash",
          [](Launcher& l)
          {
              // Not wanted: gone, unsent.
              if(!l.crashes_.empty() && l.crashStage_ != "sending")
              {
                  crash::discard(l.crashes_.front());
                  l.crashes_.erase(l.crashes_.begin());
                  l.askAboutCrash();
              }
          });
    event("close", [](Launcher& l) { l.choice_ = LaunchChoice::Quit; });
    model_ = model.GetModelHandle();
    if(!surface_->load("launcher.rml"))
    {
        return false;
    }

    viewerThere_ = fs::exists(siblingProgram(branding::kExecutable));
    if(!viewerThere_)
    {
        put("problem", problem_, Rml::String("The viewer isn't beside the launcher: reinstall it."));
    }
    lookForUpdates();
    // Only the crash just now's (pending() throws away the oldest too).
    crashes_ = crash::pending();
    std::erase_if(crashes_, [&](const crash::Report& r)
                  { return !crashedRun_ || r.started < *crashedRun_; });
    askAboutCrash();
    return true;
}

void Launcher::lookForUpdates()
{
    using namespace setting;
    std::string baseUrl = settings_.get(kViewerConfig);
    if(baseUrl == "off")
    {
        return;
    }
    const std::string userAgent =
        std::format("{}/{} ({})", branding::kUserAgent, VIEWER_VERSION, platformName());
    http_ = net::createHttpClient({.userAgent = userAgent});
    baseUrl_ = baseUrl.ends_with('/') ? baseUrl : baseUrl + '/';
    canSend_ = http_ != nullptr;
    updater_ = Updater::create(*http_, {.baseUrl = baseUrl,
                                        .userAgent = userAgent,
                                        .restartArguments = arguments_,
                                        .keepLooking = false});
    if(!updater_)
    {
        return;
    }
    // Is the newest release required?
    if(!baseUrl.ends_with('/'))
    {
        baseUrl += '/';
    }
    net::HttpRequest request;
    request.url = baseUrl + "config";
    request.headers.add("Accept", "application/json");
    http_->send(std::move(request),
                [latest = latest_](net::HttpResponse&& response)
                {
                    std::optional<ViewerRelease> release;
                    if(response.ok())
                    {
                        if(auto config = parseClientConfig(response.bodyText()))
                        {
                            release = config->latest;
                        }
                        else
                        {
                            log::warn("viewerconfig: {}", config.error());
                        }
                    }
                    const std::scoped_lock lock(latest->mutex);
                    latest->answered = true;
                    latest->release = std::move(release);
                });
}

void Launcher::askAboutCrash()
{
    if(crashes_.empty())
    {
        put("crashStage", crashStage_, Rml::String(crashedRun_ ? "done" : ""));
        return;
    }
    const crash::Report& report = crashes_.front();
    put("crashStage", crashStage_, Rml::String("ask"));
    put("crashReason", crashReason_, Rml::String(report.reason.empty() ? "unknown" : report.reason));
    put("crashProblem", crashProblem_, Rml::String());
}

void Launcher::sendCrash()
{
    if(crashes_.empty() || !http_ || crashStage_ == "sending")
    {
        return;
    }
    const crash::Report& report = crashes_.front();
    const std::string body = crash::uploadBody(report.text, crash::logFor(report));
    net::HttpRequest request;
    request.method = net::HttpMethod::Post;
    request.url = baseUrl_ + "crash-reports";
    request.headers.add("Content-Type", "application/json");
    request.headers.add("Accept", "application/json");
    // Logs shrink to a tenth or so.
    if(std::vector<uint8_t> packed = crash::gzip(body); !packed.empty())
    {
        request.headers.add("Content-Encoding", "gzip");
        request.body = std::move(packed);
    }
    else
    {
        request.body.assign(body.begin(), body.end());
    }
    request.timeout = std::chrono::seconds(120);
    upload_ = std::make_shared<CrashUpload>();
    http_->send(std::move(request),
                [upload = upload_](net::HttpResponse&& response)
                {
                    std::string id;
                    std::string problem;
                    if(response.ok())
                    {
                        if(auto root = llsd::fromJson(response.bodyText()); root && root->isMap())
                        {
                            id = (*root)["id"].asString();
                        }
                    }
                    else if(response.error != net::HttpError::None)
                    {
                        problem = std::format("{} ({})", net::errorName(response.error),
                                              response.errorMessage);
                    }
                    else
                    {
                        problem = std::format("the server answered {}", response.status);
                    }
                    const std::scoped_lock lock(upload->mutex);
                    upload->answered = true;
                    upload->ok = response.ok();
                    upload->id = std::move(id);
                    upload->problem = std::move(problem);
                });
    put("crashStage", crashStage_, Rml::String("sending"));
}

void Launcher::showCrash()
{
    if(crashes_.empty())
    {
        return;
    }
    // What's sent, as it's sent (the log's redacted), beside the report.
    const crash::Report& report = crashes_.front();
    {
        std::ofstream out(report.folder / "log-as-sent.txt", std::ios::binary | std::ios::trunc);
        out << crash::logFor(report);
    }
    const std::u8string folder = report.folder.generic_u8string();
    // file:///C:/Users/... on Windows, file:///home/... elsewhere.
    const std::string url = std::string(folder.starts_with(u8"/") ? "file://" : "file:///") +
                            std::string(folder.begin(), folder.end());
    if(!SDL_OpenURL(url.c_str()))
    {
        log::warn("crash report: {} couldn't be opened: {}", url, SDL_GetError());
    }
}

void Launcher::refresh()
{
    if(upload_)
    {
        bool answered = false;
        bool ok = false;
        std::string id;
        std::string problem;
        {
            const std::scoped_lock lock(upload_->mutex);
            answered = upload_->answered;
            ok = upload_->ok;
            id = upload_->id;
            problem = upload_->problem;
        }
        if(answered)
        {
            upload_.reset();
            if(ok)
            {
                // Sent: gone from here.
                crash::discard(crashes_.front());
                crashes_.erase(crashes_.begin());
                put("crashId", crashId_, Rml::String(id));
                put("crashStage", crashStage_, Rml::String("sent"));
            }
            else
            {
                log::warn("crash report: not sent: {}", problem);
                put("crashProblem", crashProblem_, Rml::String(problem));
                put("crashStage", crashStage_, Rml::String("failed"));
            }
        }
    }
    if(!updater_)
    {
        put("stage", stage_, Rml::String("none"));
        put("canLaunch", canLaunch_, viewerThere_);
        return;
    }
    using Stage = Updater::Status::Stage;
    const Updater::Status status = updater_->status();
    static constexpr const char* kStages[] = {"looking",   "uptodate",    "failed",
                                              "available", "downloading", "ready"};
    put("stage", stage_, Rml::String(kStages[static_cast<size_t>(status.stage)]));
    put("newVersion", newVersion_, Rml::String(status.version));
    put("progress", progress_, status.progress);

    std::optional<ViewerRelease> latest;
    {
        const std::scoped_lock lock(latest_->mutex);
        latest = latest_->release;
    }
    const bool newer = status.stage == Stage::Available || status.stage == Stage::Downloading ||
                       status.stage == Stage::Ready;
    put("required", required_,
        newer && latest && latest->required && compareVersions(VIEWER_VERSION, latest->version) < 0);
    put("notes", notes_,
        Rml::String(newer && latest && latest->version == status.version ? latest->notes : ""));
    // Not while one's coming (leaving would stop it), nor without a
    // required one.
    put("canLaunch", canLaunch_,
        viewerThere_ && !required_ && status.stage != Stage::Downloading &&
            !(installAsked_ && status.stage == Stage::Ready));

    // Downloaded after Update was clicked: installed now.
    if(installAsked_ && status.stage == Stage::Ready)
    {
        installAsked_ = false;
        if(updater_->install())
        {
            choice_ = LaunchChoice::Installing;
        }
        else
        {
            put("problem", problem_,
                Rml::String("It can't be installed while the viewer is running. Close it, then "
                            "click Install."));
        }
    }
    if(status.stage == Stage::Failed)
    {
        installAsked_ = false;
    }
}

glm::vec4 Launcher::pageRect() const
{
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_, &width, &height);
    const glm::vec2 window(static_cast<float>(width), static_cast<float>(height));
    const glm::vec2 size(kPageSize);
    const float scale =
        std::min({SDL_GetWindowDisplayScale(window_), window.x / size.x, window.y / size.y});
    const glm::vec2 fitted = glm::floor(size * scale);
    const glm::vec2 topLeft = glm::floor((window - fitted) * 0.5f);
    return glm::vec4(topLeft, fitted);
}

glm::vec2 Launcher::toPage(float x, float y) const
{
    // The events' points to the window's pixels, then to the page's.
    const glm::vec4 rect = pageRect();
    const glm::vec2 pixel = glm::vec2(x, y) * SDL_GetWindowPixelDensity(window_);
    return (pixel - glm::vec2(rect.x, rect.y)) * glm::vec2(kPageSize) /
           glm::max(glm::vec2(rect.z, rect.w), glm::vec2(1.0f));
}

void Launcher::handle(const SDL_Event& event)
{
    switch(event.type)
    {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        choice_ = LaunchChoice::Quit;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        surface_->pointerMove(toPage(event.motion.x, event.motion.y));
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        surface_->pointerLeave();
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    {
        const int button = event.button.button == SDL_BUTTON_LEFT    ? 0
                           : event.button.button == SDL_BUTTON_RIGHT ? 1
                           : event.button.button == SDL_BUTTON_MIDDLE ? 2
                                                                      : -1;
        if(button >= 0)
        {
            surface_->pointerMove(toPage(event.button.x, event.button.y));
            surface_->pointerButton(button, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
        }
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        surface_->scroll(glm::vec2(event.wheel.x, -event.wheel.y));
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        surface_->key(event.key.key, event.key.mod, event.type == SDL_EVENT_KEY_DOWN);
        break;
    default:
        break;
    }
}

void Launcher::draw()
{
    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device_);
    if(!commands)
    {
        return;
    }
    SDL_GPUTexture* target = nullptr;
    Uint32 width = 0;
    Uint32 height = 0;
    if(!SDL_WaitAndAcquireGPUSwapchainTexture(commands, window_, &target, &width, &height) ||
       !target)
    {
        SDL_SubmitGPUCommandBuffer(commands); // minimised: nothing to draw into
        return;
    }
    surface_->render(commands);
    // Around the page (when the window's another shape): the frame's blue.
    SDL_GPUColorTargetInfo color{};
    color.texture = target;
    color.clear_color = {0.227f, 0.298f, 0.557f, 1.0f};
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(commands, &color, 1, nullptr));
    gui_->drawOver(commands, target, {width, height}, *surface_, pageRect());
    SDL_SubmitGPUCommandBuffer(commands);
}

LaunchChoice Launcher::run()
{
    while(!choice_)
    {
        // At most a frame's wait: the page animates, and the update's
        // status changes by itself.
        SDL_Event event;
        if(SDL_WaitEventTimeout(&event, 16))
        {
            do
            {
                handle(event);
            } while(SDL_PollEvent(&event));
        }
        refresh();
        if(const std::string cursor = surface_->cursor(); cursor != cursorName_)
        {
            cursorName_ = cursor;
            if(cursor_)
            {
                SDL_DestroyCursor(cursor_);
            }
            cursor_ = SDL_CreateSystemCursor(cursor == "pointer" ? SDL_SYSTEM_CURSOR_POINTER
                                                                 : SDL_SYSTEM_CURSOR_DEFAULT);
            SDL_SetCursor(cursor_);
        }
        surface_->update();
        draw();
    }
    return *choice_;
}

} // namespace

std::optional<LaunchChoice> runLauncher(const Settings& settings,
                                        const std::vector<std::string>& arguments,
                                        std::optional<int64_t> crashedRun)
{
    Launcher launcher(settings, arguments, crashedRun);
    if(!launcher.open())
    {
        return std::nullopt;
    }
    return launcher.run();
}

} // namespace viewer
