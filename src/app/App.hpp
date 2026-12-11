#pragma once

#include "AccountPicture.hpp"
#include "AgentController.hpp"
#include "AnimationManager.hpp"
#include "AvatarComplexity.hpp"
#include "AvatarNames.hpp"
#include "AvatarProfiles.hpp"
#include "AvatarRenderInfo.hpp"
#include "AvatarView.hpp"
#include "CameraController.hpp"
#include "CameraPage.hpp"
#include "ChatLogs.hpp"
#include "ControllerModels.hpp"
#include "CurrentOutfit.hpp"
#include "EnvironmentManager.hpp"
#include "FrameProfile.hpp"
#include "Gestures.hpp"
#include "HudFollow.hpp"
#include "HudLayout.hpp"
#include "ImpostorPlanner.hpp"
#include "InstantMessages.hpp"
#include "LegacyMaterialManager.hpp"
#include "LobbyBoards.hpp"
#include "LocalChat.hpp"
#include "LoginPanel.hpp"
#include "LoginScreen.hpp"
#include "MainMenu.hpp"
#include "MaterialManager.hpp"
#include "MediaManager.hpp"
#include "MicrophoneList.hpp"
#include "MinimapPage.hpp"
#include "MusicStream.hpp"
#include "ObjectContents.hpp"
#include "ObjectMedia.hpp"
#include "ObjectProperties.hpp"
#include "ObjectView.hpp"
#include "Offers.hpp"
#include "OscInput.hpp"
#include "OutfitAttachments.hpp"
#include "ParcelSounds.hpp"
#include "People.hpp"
#include "PeopleView.hpp"
#include "PhotoUpload.hpp"
#include "PointerController.hpp"
#include "ProfilePage.hpp"
#include "Purchases.hpp"
#include "RegionMap.hpp"
#include "Rlv.hpp"
#include "SceneAssets.hpp"
#include "ScriptDialogPage.hpp"
#include "ScriptDialogs.hpp"
#include "Search.hpp"
#include "Settings.hpp"
#include "SnapshotCamera.hpp"
#include "SoundAssets.hpp"
#include "SoundManager.hpp"
#include "TerrainTextures.hpp"
#include "TerrainView.hpp"
#include "TextLinks.hpp"
#include "TextureBrowser.hpp"
#include "TextureManager.hpp"
#include "TreeView.hpp"
#include "Updater.hpp"
#include "ViewerConfig.hpp"
#include "ViewerEffects.hpp"
#include "ViewerSettings.hpp"
#include "VoiceCalls.hpp"
#include "VoiceIndicators.hpp"
#include "VrControls.hpp"
#include "VrPointerSmoothing.hpp"
#include "VrTurning.hpp"
#include "VrVignette.hpp"

#include "viewer/assets/TextureCache.hpp"
#include "viewer/avatar/Hands.hpp"
#include "viewer/core/DiskCache.hpp"
#include "viewer/core/JobSystem.hpp"
#include "viewer/core/ProcessLock.hpp"
#include "viewer/image/J2kDecoder.hpp"
#include "viewer/net/HttpClient.hpp"
#include "viewer/net/Osc.hpp"
#include "viewer/render/Renderer.hpp"
#include "viewer/session/Session.hpp"
#include "viewer/ui/ImGuiLayer.hpp"
#include "viewer/voice/VoiceClient.hpp"
#include "viewer/world/HomeScene.hpp"
#include "viewer/world/World.hpp"
#include "viewer/world/WorldThread.hpp"
#include "viewer/xr/Headset.hpp"

#include <SDL3/SDL_video.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace viewer
{

namespace protocol::msg
{
struct ImprovedInstantMessage;
struct ScriptQuestion;
} // namespace protocol::msg

#if defined(VIEWER_TEST_OPTIONS)
// For testing and measuring: only in Debug builds, or with CMake's
// VIEWER_TEST_OPTIONS on (src/app/CMakeLists.txt).
struct TestOptions
{
    std::filesystem::path loginFile;            // log in at startup (see Credentials.hpp)
    std::filesystem::path importDirectory;      // texture browser import on startup
    bool mainMenu = false;                      // --main-menu: open it at the start
    std::string mainMenuTab;                    // on this tab (--main-menu TAB)
    std::filesystem::path screenshotPath;       // save a screenshot, then quit
    float screenshotDelay = 3.0f;               // seconds after startup
    std::optional<std::array<float, 6>> camera; // x y z distance yaw pitch
    std::string teleport;                       // teleport here 5 s after logging in ("home" too)
    std::optional<float> walk; // walk this way (degrees from east) once in (after --teleport)
    // Point at this spot (fractions of the window, from the top left)
    // instead of the mouse, and click there this many seconds in.
    std::optional<std::array<float, 2>> pointer;
    std::optional<float> clickAt;
    // For finding why an avatar looks wrong: log it this many seconds in.
    std::string dumpAvatar;
    float dumpAt = 45.0f;
    bool frontView = false; // --front-view: the camera close in front of our avatar
    Uuid pointAt;           // or at this object (its center)
    // Say this in local chat this many seconds in (typing for 3 seconds
    // before).
    std::string say;
    float sayAt = 20.0f;
    // --stereo-benchmark [SIZE]: draw both eyes of a headset view, SIZE
    // pixels square each (2160), and log what it costs.
    uint32_t stereoSize = 0;
    // --search KIND:TEXT: looked for in Explore's search once in the world.
    std::string search;
    // --map-destination Region/X/Y/Z: as if a script showed it (llMapDestination).
    std::string mapDestination;
    // --snapshot-camera [photo|stream|selfie]: the snapshot camera out from the
    // start (and a photo taken and saved with it, or the window its).
    bool snapshotCamera = false;
    bool snapshotPhoto = false;
    bool snapshotStream = false;
    bool snapshotSelfie = false; // turned to face us
    // --without shadows,lights,probes,glow,exposure,clusters,particles,water:
    // leave passes out, to measure what they cost.
    std::vector<std::string> without;
};
#endif

// What the command line says for this run. Everything else is a setting
// (ViewerSettings.hpp), set for a run with --setting NAME VALUE.
struct AppOptions
{
    std::string loginUri;   // --grid: empty = Second Life main grid
    bool gridGiven = false; // also over a login file's
    std::string start;      // --start: last, home, Region[/x/y/z] (over login.start)
    // Whether to show the world in a headset (OpenXR).
    enum class Vr
    {
        Auto,    // if SteamVR has one
        Force,   // --force-vr: try any OpenXR runtime's, starting it
        Desktop, // --force-desktop: on the screen only
    };
    Vr vr = Vr::Auto;
    std::vector<std::string> arguments; // as given, to restart with after an update
#if defined(VIEWER_TEST_OPTIONS)
    TestOptions test;
#endif
};

// Parses command-line arguments, --setting's into `settings` (for this run,
// not saved); returns nullopt (after printing usage) on error.
std::optional<AppOptions> parseArguments(std::span<char*> args, Settings& settings);

// Top-level owner of everything in the process. There are no singletons: every
// subsystem is a member here (or of something owned here) and is handed
// explicitly to whatever needs it.
//
// Lifetimes are split in two:
//   - App-lifetime: window, renderer, UI, job system, asset cache, HTTP
//     client, and later audio. These survive logging out and back in.
//   - Session-lifetime: login data and capabilities now; the UDP circuit,
//     event queue and world state later. Held as std::unique_ptr<Session>;
//     logging out destroys it, logging in builds a fresh one. Nothing
//     App-lifetime may hold pointers into a Session.
class App
{
public:
    // `settings`: kept (and saved) while the app runs; most of what it
    // starts with is read from them.
    static std::unique_ptr<App> create(const AppOptions& options,
                                       std::unique_ptr<Settings> settings);
    ~App() = default;

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    int run();
    // Update was clicked: the launcher's to do, once the viewer's gone (main()).
    bool updateAsked() const { return updateAsked_; }

private:
    App() = default;

    void drawUi();
    // Puts settings that changed (their names) into effect; those read only
    // at the start wait for the next.
    void applySettings(const std::vector<std::string>& names);
    // The antialiasing method and strength settings, into the renderer.
    void applyAntialiasing();
    void drawFpsOverlay();
    void handleLoginAction(LoginAction action);
    // Wears the Current Outfit Folder's attachments the region didn't
    // bring back (OutfitAttachments).
    void updateOutfit();
    void loadTerrainBlendRamp();
    void loadCloudTexture();
    void updateSession();
    void logOutBeforeExit();
    // Fills the frame's scene (cleared first).
    void buildScene(render::Scene& scene);
    // The same, `home`: from the home scene (in world_'s place).
    void buildSceneOf(render::Scene& scene, bool home);
    // The headset's eyes (eyeCameras_) and head (into `camera`), placed
    // from `camera`.
    void placeEyes(render::Camera& camera, const xr::HeadsetFrame& frame);
    void endSession();
    // The agent arrived (login, teleport, region crossing): move the world
    // origin and the camera.
    void handleArrival(const session::Arrival& arrival);
    // Asks for the appearance of avatars that still have none (and so are
    // drawn with default shape parameters).
    void requestMissingAppearances();
    // Every 30 s: the process's resident memory and what the caches hold.
    void logMemory(uint64_t now);
    // Our avatar's position, in global meters; nothing until we see it.
    std::optional<glm::dvec3> agentGlobalPosition();
    void drawTeleportWindow();
    // developer.windows: the debugging windows (stats, the FPS overlay, the
    // texture browser, teleport, environment).
    void drawDeveloperWindows();
    bool developer_ = false;
    void drawEnvironmentWindow();
    void drawWornMeshWindow();
    std::string wornMeshText();
    // --dump-avatar: everything about one avatar's look, logged once (its
    // appearance's textures, animations, and each attachment's faces as
    // received and as drawn), to compare with the official viewer.
    void dumpAvatar(const world::Object& avatar);
    std::optional<world::ObjectKey> dumpTarget() const;

    struct SdlRuntime
    {
        bool initialized = false;
        ~SdlRuntime();
    };
    // Logs when it's destroyed: at its place in the shutdown order (after
    // the members declared below it), so a log that stops shows where
    // closing got stuck.
    struct ShutdownMark
    {
        const char* gone;
        ~ShutdownMark();
    };
    struct WindowDeleter
    {
        void operator()(SDL_Window* window) const { SDL_DestroyWindow(window); }
    };

    // Members are destroyed in reverse declaration order, which is the
    // shutdown order: session (cancels its HTTP requests) -> login panel ->
    // HTTP client -> browser (GPU textures) -> cache (waits for its jobs) ->
    // decoder -> job threads -> UI -> headset -> renderer -> window ->
    // SDL_Quit.
    SdlRuntime sdl_;
    ShutdownMark windowGone_{"the window is gone"};
    std::unique_ptr<SDL_Window, WindowDeleter> window_;
    // The mouse cursors made so far (the system's own), and the one shown
    // (updateCursor).
    struct CursorDeleter
    {
        void operator()(SDL_Cursor* cursor) const { SDL_DestroyCursor(cursor); }
    };
    std::array<std::unique_ptr<SDL_Cursor, CursorDeleter>, SDL_SYSTEM_CURSOR_COUNT> cursors_;
    std::optional<SDL_SystemCursor> cursorShown_;
    ShutdownMark rendererGone_{"the renderer and the headset are gone"};
    std::unique_ptr<render::Renderer> renderer_;
    // The headset, if any (its session goes before the GPU device). Its frame
    // under way, and each eye's camera this frame (buildScene).
    std::unique_ptr<xr::Headset> headset_;
    std::optional<xr::HeadsetFrame> headsetFrame_;
    std::array<render::Camera, 2> eyeCameras_{};
    glm::uvec2 headsetSize_{0}; // per eye, for the log
    // The headset's origin in the scene this frame (placeEyes), and what
    // follows from its tracking: the head's heading from the origin's
    // (degrees), the body's (turning once the head is far round, or to
    // where it looks when walking), the right stick's turning.
    struct Vr
    {
        bool placed = false;
        glm::vec3 base{0.0f};
        glm::quat heading{1.0f, 0.0f, 0.0f, 0.0f};
        float headYaw = 0.0f;
        std::optional<float> bodyYaw;
        bool walking = false;
        // How much the head goes with the animation (IkGoals'
        // headWithAnimation): eased toward all of it while the avatar
        // moves, none standing.
        float headWithAnimation = 0.0f;
        uint64_t headTicks = 0;
        // Each hand's grip and trigger, eased: how far its fingers are
        // closed (untracked).
        std::array<glm::vec2, 2> gripped{glm::vec2(0.0f), glm::vec2(0.0f)};
        VrTurning turning; // vr.turning, vr.snap_angle, vr.turn_speed
        uint64_t turnTicks = 0;
        VrVignette vignette; // vr.vignette; follows vr.turning
        uint64_t vignetteTicks = 0;
        bool recentering = false; // the right stick held down
        // The avatar's eye height over the wearer's: the headset's
        // movements (and the eyes' distance apart) scaled by it, so a
        // smaller avatar sees the world bigger and its arms reach as far
        // as the wearer's do, in proportion.
        float scale = 1.0f;
        float loggedScale = 1.0f;
        // The avatar's reach over the wearer's: the hands' distances from
        // the head scaled by it, so they're within the avatar's arms'
        // reach however `scale` is (a wearer sitting down measures short,
        // but their arms don't).
        float handScale = 1.0f;
        float loggedHandScale = 1.0f;
        glm::vec3 head{0.0f}; // the headset's, from its origin
        // Where the head turns about (the neck), from where it would be
        // looking straight ahead: what the body follows, so looking down
        // (the eyes swinging forward) doesn't move it.
        glm::vec3 neck{0.0f};
        // vr.steps: whether the body steps after the head (logged when
        // it changes).
        std::optional<bool> stepsLogged; // (logged when it changes)
        uint64_t centerTicks = 0;        // (centerWhileMoving)
    };
    Vr vr_;
    std::optional<float> vrEyeHeight_; // vr.eye_height (nothing: measured)
    // vr.overscan, as the headset was prepared with (a fraction a side).
    float vrOverscan_ = 0.0f;
    // vr.position: seated, the wearer's height isn't measured as they go
    // (vrEyeHeight_, or unscaled).
    bool vrSeated_ = false;
    // The wearer's eyes above the floor this frame (the headset's
    // eyeHeightNow): what "Measure height" keeps.
    std::optional<float> vrEyeHeightNow_;
    // vr.view_offset_x/y/z: the eyes' cameras moved from the avatar's
    // eyes, in the head's frame (m, unscaled).
    glm::vec3 vrViewOffset_{0.0f};
    float vrLookDownShift_ = 0.12f; // vr.look_down_shift
    // vr.steps: the body under the headset, stepping after it (in the
    // viewer: the simulator's position stays), if it does now; and how far
    // the head can go from where it stands before the room follows it.
    std::optional<avatar::IkGoals::Steps> vrSteps() const;
    static constexpr float kVrStepsLeash = 1.5f;
    // While the avatar moves (walking, flying), the head eased back over
    // where it is (the headset's origin brought to the head): the body and
    // the view back over its physics, the way it goes, hidden in the moving.
    void centerWhileMoving(const xr::HeadsetFrame& frame);
    // The headset's position less the eyes' swing about the neck (a
    // wearer's turned head, from straight ahead): the neck's.
    static glm::vec3 vrNeck(const xr::Pose& head);
    // How much the headset's movements are scaled this frame (Vr::scale).
    float vrScale(const xr::HeadsetFrame& frame) const;
    // How much the hands' distances from the head are (Vr::handScale).
    float vrHandScale(const xr::HeadsetFrame& frame) const;
    // A pose from the headset's origin into the scene.
    xr::Pose vrToScene(const xr::Pose& pose) const
    {
        return {vr_.base + vr_.heading * (pose.position * vr_.scale),
                vr_.heading * pose.orientation};
    }
    // A controller's pose into the scene: from the head as vrToScene puts
    // it, its distance from it scaled by Vr::handScale.
    xr::Pose vrHandToScene(const xr::Pose& pose) const
    {
        return {vr_.base + vr_.heading * (vr_.head * vr_.scale +
                                          (pose.position - vr_.head) * vr_.handScale),
                vr_.heading * pose.orientation};
    }
    // Where a controller puts our avatar's wrist (0 left, 1 right), in the
    // scene: the fingers along its laser.
    xr::Pose vrWrist(size_t hand) const;
    // Where a controller's laser starts: our avatar's index fingertip, as
    // last posed relative to its wrist, on the wrist vrWrist puts it
    // (nothing: no avatar, or no index finger bones).
    std::optional<glm::vec3> vrFingertip(size_t hand) const;
    // Our avatar's IK from the headset and controllers.
    void updateVrIk(const render::Scene& scene, const Uuid& self);
    // The settings (settings.llsd): before the main menu, whose Settings
    // tab shows them, so they outlive it.
    ShutdownMark interfaceGone_{"the interface is gone"};
    std::unique_ptr<Settings> settings_;
    std::unique_ptr<ui::ImGuiLayer> ui_;
    // The viewer's own interface (RmlUi), and its main menu (before it goes).
    std::unique_ptr<gui::Gui> gui_;
    std::unique_ptr<MainMenu> mainMenu_;
    // What scripts ask of us (dialogs, permissions, web pages), and the page
    // that shows the oldest: over the window's top right on the desktop
    // (third person), on a panel beside the view in first person and VR.
    ScriptDialogs scriptDialogs_;
    std::unique_ptr<ScriptDialogPage> dialogPage_;
    bool dialogPressed_ = false; // the mouse's button went down on it
    // The VR keyboard types a text box's reply (that notice's serial), not
    // local chat.
    std::optional<uint64_t> keyboardForDialog_;
    std::optional<uint64_t> keyboardForPurchase_; // its amount, typed (the serial)
    // Or into a chat conversation (ChatView::kNearby, or a session's id).
    std::optional<std::string> keyboardForChat_;
    // Or a setting's (its name), asked for on the Settings tab.
    std::optional<std::string> keyboardForSetting_;
    // The keyboard was opened for the page that has the keyboard (a text
    // field on it took it, in a headset): what's typed goes there.
    bool keyboardForMedia_ = false;
    uint64_t mediaEditingSeen_ = 0;
    // The pick id of the face whose page has the keyboard (outlined).
    uint64_t mediaFocusPick_ = 0;
    // Text input is on for that page (SDL's, while a page has the keyboard).
    bool mediaTextInput_ = false;
    void updateScriptDialogs();
    // A script's notice or an offer waits (the notice page shows).
    bool noticeWaiting() const;
    // Local chat as typed (the Chat tab, the VR keyboard): "/5 text" on
    // channel 5.
    void say(std::string_view typed);
    bool dialogOverWindow() const;
    glm::vec4 dialogRect() const;
    bool scriptDialogEvent(const SDL_Event& event);
    // A page's text field has the keyboard (its keys aren't the avatar's
    // or the camera's); one on a panel (first person: the window's keyboard
    // typed into it), and its events.
    bool typingOnPage() const;
    gui::Surface* panelTyping() const;
    bool panelTypingEvent(const SDL_Event& event);
    // The main menu: shown over the window (the desktop, third person) or
    // on a panel (first person, VR); its values each frame, its input from
    // the window's events (true: the event was its), and where it's drawn
    // over the window (pixels: x, y, width, height).
    void updateMainMenu();
    bool mainMenuEvent(const SDL_Event& event);
    bool mainMenuOverWindow() const;
    glm::vec4 mainMenuRect() const;
    bool mainMenuPressed_ = false; // the mouse button went down on it
    std::unique_ptr<AccountPicture> accountPicture_;
    Uuid profilePicture_; // ours, this login (null: none, or not known yet)
    // Residents' profiles (the session's), and the page showing someone
    // else's: over the window's left on the desktop (third person), on a
    // panel beside the view in first person and VR. Ours is the main
    // menu's Profile tab.
    std::unique_ptr<AvatarProfiles> profiles_;
    std::unique_ptr<ProfilePage> profilePage_;
    bool profilePressed_ = false; // the mouse's button went down on it
    // Shows `who`'s profile: ours on the main menu, anyone else's on its page.
    void openProfile(const Uuid& who);
    // A link clicked in what someone wrote (TextLinks): the web browser, a
    // teleport, a profile, a conversation or chat on a channel.
    void openLink(const std::string& url);
    // A resident's name for a link to them (TextLinks), as RLV allows; empty
    // until it's known.
    std::string agentLinkLabel(const Uuid& who, std::string_view verb);
    // A pick's Teleport (where: meters on the grid).
    // llMapDestination (ScriptTeleportRequest): Explore's map opened on
    // `region`'s place (meters in it), chosen, to teleport to if wanted.
    void showMapDestination(const std::string& object, const std::string& region,
                            const glm::dvec3& position);
    // (RLV: a pick, a landmark's kind; the map's, Location)
    void teleportToPick(const glm::dvec3& global, rlv::Teleport kind = rlv::Teleport::Landmark);
    void updateProfilePage();
    bool profileOverWindow() const;
    glm::vec4 profileRect() const;
    bool profilePageEvent(const SDL_Event& event);
    bool loginScreenShown() const;
    bool loginScreenEvent(const SDL_Event& event);
    bool pageIsLogin_ = false; // the VR page shows the login screen
    // The login lobby: logged out, we stand (bodiless) in the scene and walk
    // about on the ground; the login screen is a panel standing in front of
    // where we start.
    bool lobby_ = false;
    void updateLobby();
    // A headset's sticks in the lobby: the left walks where the head looks
    // (the right one turns as everywhere: run()).
    void walkLobby(const VrControls::Input& input, const glm::vec3& headForward);
    uint64_t lobbyTicks_ = 0;
    // The lobby's scene (none: the test scene on a plain floor), as a world
    // of its own, a region with this handle. Shown in the world's place
    // until we arrive (homeShown()); its markers place the start and the
    // panels.
    static constexpr uint64_t kHomeRegion = (uint64_t{256000} << 32) | uint64_t{256000};
    std::filesystem::path homeScenePath_;
    // The built-in one (viewerconfig's replaces it, unless paths.home_scene).
    std::filesystem::path builtInHomeScene_;
    bool homeSceneGiven_ = false;   // paths.home_scene
    uint64_t homeSceneVersion_ = 0; // viewerconfig's, loaded
    std::optional<world::HomeScene> home_;
    std::shared_ptr<const world::World> homeWorld_;
    void loadHomeScene();
    bool homeShown() const { return lobby_ && homeWorld_ && !originHandle_; }
    // Where the lobby starts (eye height) and which way it faces (degrees
    // from east); where the login panel stands and the point it faces.
    glm::vec3 lobbyStart() const;
    float lobbyYaw() const;
    std::pair<glm::vec3, glm::vec3> loginPanelPlace() const;
    // The viewer-asset service for every asset manager.
    void setViewerAssetUrl(const std::string& url);
    // A page over the window: `size` pixels fitted in the middle, at most
    // `fill` of the window each way, at the display's scale or smaller.
    glm::vec4 pageRect(glm::ivec2 size, float fill) const;
    // The mouse and typing, to a page over the window at `rect`; true if
    // it took the event. `pressed`: a button went down on it.
    bool pageEvent(gui::Surface& surface, const glm::vec4& rect, glm::ivec2 size, bool& pressed,
                   const SDL_Event& event);
    // The panel (first person, VR) shows `surface`.
    // The main menu's size on its panel: about 77 cm across, 70 cm away
    // (big enough to read and point at in a headset).
    static constexpr float kMenuMetersPerPixel = 0.0006f;
    void setPanelPage(gui::Surface& surface, glm::ivec2 size,
                      float metersPerPixel = kMenuMetersPerPixel);
    VrControls::Page pageOf(gui::Surface& surface, glm::ivec2 size, float metersPerPixel);
    // The lobby's boards as the VR controls' standing pages while the home
    // scene shows (again when it's read again: boardsMoved_).
    void placeBoards();
    // What a click on what the pointer's on would do, by it (a label).
    void addHoverLabel(render::Scene& scene) const;
    // First person: a dot at the view's middle, where clicks go.
    void addCenterDot(render::Scene& scene) const;
    // The mouse cursor: what the page under the mouse asks for, else a hand
    // over what a click does something to (ImGui's own over its windows).
    void updateCursor();
    bool boardsPlaced_ = false;
    bool boardsMoved_ = false;
    ShutdownMark jobsGone_{"the job threads are gone"};
    std::unique_ptr<JobSystem> jobs_;
    std::unique_ptr<image::J2kDecoder> j2kDecoder_;
    std::unique_ptr<DiskCache> diskCache_;                    // before everything using it
    std::unique_ptr<assets::TextureCache> textureCache_;      // texture browser panel
    std::unique_ptr<assets::TextureCache> worldTextureCache_; // textures of the world
    std::unique_ptr<TextureBrowser> textureBrowser_;
    ShutdownMark httpGone_{"HTTP is gone"};
    std::unique_ptr<net::HttpClient> http_;
    std::unique_ptr<Destinations> destinations_; // the main menu's (it goes after this)
    std::unique_ptr<RegionMap> regionMap_;
    std::unique_ptr<WorldMap> worldMap_; // Explore's
    Search directory_;                   // Explore's search
    Search peopleSearch_;                // People, Search's       // the main menu's map (likewise)
    // viewerconfig (news, grid status, the home scene, flags), and the
    // lobby's boards showing its news and status.
    std::unique_ptr<ViewerConfig> viewerConfig_;
    std::unique_ptr<LobbyBoards> boards_;
    // The login screen (RmlUi; the ImGui panel if it couldn't be made):
    // shown until we're in the world. (After http_: it asks it for the
    // terms of service, and cancels that when it goes.)
    std::unique_ptr<LoginScreen> loginScreen_;
    // Looks for updates (installing them is the launcher's); null: this build
    // doesn't update itself, or there's no launcher beside it.
    std::unique_ptr<Updater> updater_;
    bool updateAsked_ = false;
    GridPopulation population_;        // people in regions, for the main menu
    ParcelInfo parcel_;                // the parcel we're on, for the main menu
    ParcelSounds parcelSounds_;        // which sounds parcels keep in
    std::unique_ptr<TextureManager> textures_;
    std::unique_ptr<EnvironmentManager> environment_;
    std::unique_ptr<MeshManager> meshes_;
    std::unique_ptr<MaterialManager> materials_;
    std::unique_ptr<TerrainOverrides> terrainOverrides_;
    // The whole outfit worn (the Current Outfit Folder's attachments), and
    // when our avatar was first seen this session.
    // The inventory as fetched (per session: cleared when one ends) and the
    // AISv3 client filling it; before outfit_, whose requests it carries.
    std::unique_ptr<inventory::Model> inventory_;
    std::unique_ptr<inventory::Ais> ais_;
    std::unique_ptr<InventoryBrowser> inventoryBrowser_; // the main menu's
    std::unique_ptr<CurrentOutfit> currentOutfit_;       // the COF, as we attach and detach
    std::unique_ptr<OutfitAttachments> outfit_;
    std::optional<double> selfSeenAt_;
    std::unordered_set<Uuid> worn_; // its items worn, as last looked (twice a second)
    std::unordered_map<Uuid, std::vector<uint32_t>> wornObjects_; // their objects (local ids)
    std::vector<OutfitAttachments::Item> outfitAttachQueue_;      // an outfit's, to put on
    double wornAt_ = -1e9;
    std::unique_ptr<LegacyMaterialManager> legacyMaterials_;
    std::unique_ptr<AvatarNames> avatarNames_;     // display names, for name tags
    ObjectMotion motion_;                          // before the views that read it
    std::unique_ptr<AnimationManager> animations_; // with avatars_
    // Sounds: their assets, and what plays (nothing without audio output).
    ShutdownMark soundGone_{"sound and voice are gone"};
    std::unique_ptr<SoundAssets> soundAssets_;
    std::unique_ptr<SoundManager> sounds_;
    void updateSounds(const render::Scene& scene);
    // Interface sounds for what's changed since the last frame (pages
    // opened or closed, notices come, L$ come or gone, a teleport's start),
    // each kind as its setting (audio.ui_*) says.
    void updateUiSounds();
    // Our names (first name, username, display name), to notice them said.
    std::vector<std::string> ourNames() const;
    // A line said nearby or in a group chat: our name in it sounds.
    void noticeMention(const Uuid& from, std::string_view text);
    struct UiSoundState
    {
        bool menuOpen = false;
        bool profileOpen = false;
        size_t notices = 0;
        size_t calls = 0;      // invitations to answer
        double ringedAt = 0.0; // the alert for one last played
        std::optional<int32_t> balance;
        bool teleporting = false;
    };
    UiSoundState uiSoundState_;

    // An object's contents (click action Open; AppContents.cpp): asked
    // for, shown on the notice page, copied into a folder of ours.
    ObjectContents objectContents_;
    // Whether it has any (none: Open's a touch), and opening them.
    bool hasContents(const world::Object& prim) const;
    void openContents(const world::Object& prim);
    // Once a frame in the world: what's asked of the region, the folder made.
    void updateContents();

    // Voice calls (AppCalls.cpp): one to one, groups', ad-hoc chats'.
    VoiceCalls calls_;
    struct CallAnswer
    {
        uint64_t id = 0;
        int status = 0;
        std::string body;
    };
    std::shared_ptr<MessageQueue<CallAnswer>> callAnswers_ =
        std::make_shared<MessageQueue<CallAnswer>>();
    std::unique_ptr<net::HttpRequestGroup> callRequests_;
    // Once a frame in the world: the grid asked, the voice client kept in
    // step, what happened told.
    void updateCalls();
    // Calls someone (one to one), or a conversation's chat (its session).
    void callPerson(const Uuid& who, const std::string& name);
    void callSession(const Uuid& session);
    // Out of the world: no call, no invitations.
    void endCalls();
    double callNow() const { return static_cast<double>(SDL_GetTicksNS()) * 1e-9; }
    // Voice (after sounds_, whose output it plays through).
    std::unique_ptr<voice::VoiceClient> voice_;
    std::unique_ptr<MicrophoneList> microphones_; // for the Settings tab
    VoiceIndicators voiceIndicators_;
    // The microphone's own, at the bottom of the view.
    void addMicrophoneIndicator(render::Scene& scene);
    uint64_t voiceTicks_ = 0;
    bool pushToTalk_ = false;
    bool voiceFromAvatar_ = false;
    void updateVoice();
    // OSC (osc.*): its socket, open while it's on; (re)opened when its
    // settings change, and what's arrived taken once a frame.
    std::optional<net::osc::Socket> osc_;
    bool oscHeard_ = false;   // logged the first message since it opened
    bool oscRefused_ = false; // logged the first datagram that wasn't OSC
    // What the programs hold (VRChat's /input and /chatbox), applied once
    // a frame; and what of it we've told the simulator or the voice client.
    OscInput oscInput_;
    VrTurning oscTurning_; // LookHorizontal in a headset, as the stick
    uint64_t oscTicks_ = 0;
    bool oscRunning_ = false;
    bool oscTyping_ = false;
    bool oscTalking_ = false; // Voice held, with push to talk
    // Chatbox lines to say: the latest waiting, the last said, and when.
    std::optional<std::string> oscChatWaiting_;
    std::string oscChatSaid_;
    double oscChatAt_ = -1e9;
    void openOsc();
    void updateOsc();
    void applyOscInput(double now, float seconds);
    void oscChatbox(const OscInput::Chat& chat, double now);
    void oscTyping(bool on);
    // Lets go of what the programs held (OSC closed).
    void releaseOsc();
    // The joints programs pose (/avatar/bone/...) and the eyes they track
    // (/tracking/eye/...), added to our IK goals.
    void addOscBones(avatar::IkGoals& goals) const;
    // Eye tracking: while it comes (each part until 10 seconds after it
    // last did). Where the eyes look (world axes), for our look-at; the
    // eyelids, as morphs.
    uint64_t oscGazeCount_ = 0;
    double oscGazeAt_ = -1e9;
    bool oscGazeActive_ = false;
    uint64_t oscLidsCount_ = 0;
    double oscLidsAt_ = -1e9;
    std::optional<float> oscLidsShown_;
    std::optional<glm::vec3> oscGazeDirection(const world::Object& me) const;
    void setOscLids(std::optional<float> closed);
    // Sends to the programs (nothing while OSC is closed).
    void oscSend(std::string address, std::vector<net::osc::Argument> arguments);
    // A value we answer for (/avatar/position ...), sent; false if it's not
    // known now.
    bool oscAnswer(const std::string& address);
    // Our position, rotation and region, sent as they change (at most 10
    // times a second), and asked-for values answered.
    void oscReport(double now);
    struct OscReported
    {
        std::optional<glm::dvec3> global;
        std::optional<glm::quat> rotation;
        std::string region;
        double at = -1e9;
    };
    OscReported oscReported_;

    // Our active gestures (the login's), played by OSC's
    // /avatar/gesture/<name>.
    std::unique_ptr<Gestures> gestures_;
    bool gesturesLoaded_ = false;
    std::unordered_set<std::string> oscGesturesHeld_; // let go when OSC closes
    std::unordered_set<Uuid> gestureNamesAsked_;
    void updateGestures();
    GestureActions gestureActions();
    // V, on the desktop.
    void voiceKeyEvent(const SDL_Event& event, bool consumed);
    void setMicrophone(bool on);
    // Voice's state for the main menu and the radial menu.
    std::string voiceText() const;
    // Media: the parcel's music stream (and whether it starts by itself on
    // coming onto a parcel: off once stopped, on again once played, as the
    // official viewer's), and prims' media (MOAP: listed, not shown yet).
    ShutdownMark musicGone_{"the music stream is gone"};
    std::unique_ptr<MusicStream> music_;
    bool musicAutoPlay_ = true;
    std::string musicWanted_;                             // the parcel's URL we last decided on
    std::optional<std::pair<uint64_t, int>> musicParcel_; // its region and parcel
    std::unique_ptr<ObjectMedia> objectMedia_;
    // Prims' media played (a media host started when needed), and the lock
    // on the folder that host uses (one per running viewer).
    ShutdownMark mediaGone_{"the media host is gone"};
    std::unique_ptr<MediaManager> media_;
    std::unique_ptr<ProcessLock> mediaLock_;
    int mediaSlot_ = 0;
    // The lobby's media (the home scene's), as ObjectMedia keeps prims'.
    struct HomeMedia
    {
        uint32_t localId = 0;
        MediaFaceKey key;
        MediaEntry entry;
    };
    std::vector<HomeMedia> homeMedia_;
    std::vector<MediaSource> mediaSources_; // (kept for its capacity)
    // Keys and text for the page with the keyboard (Escape lets it go);
    // true if it took the event.
    bool mediaKeyEvent(const SDL_Event& event);
    // The wheel over a page: the page's (scrolled), not the camera's.
    bool mediaWheelEvent(const SDL_Event& event);
    // `home`: the lobby is what's drawn (its world is world_ then).
    void updateMedia(bool home);
    uint64_t lastSoundTicks_ = 0;
    std::unique_ptr<AvatarView> avatars_; // nullptr if the default avatar couldn't be loaded
    std::unique_ptr<ObjectView> objects_;
    // Avatars' complexity and who's a jelly doll; what regions hear of it
    // and say back.
    std::unique_ptr<AvatarComplexity> complexity_;
    std::unique_ptr<AvatarRenderInfo> renderInfo_;
    uint64_t jellyRevision_ = ~0ull; // what avatars_ was last given
    // Adds up avatars' complexity (now and then) and gives AvatarView the
    // jelly dolls; tells regions and hears back.
    void updateComplexity();
    // Decides who's a jelly doll again (limits, choices or friends changed).
    void decideJellyDolls();
    // Impostors: which avatars are pictures on cards this frame (into
    // avatars_ and the scene).
    ImpostorPlanner impostors_;
    uint32_t impostorMaxFull_ = 16;   // graphics.avatar_max_full
    float impostorVrDistance_ = 8.0f; // graphics.impostor_vr_distance
    void updateImpostors(render::Scene& scene);
    // What the mouse points at, and touching it.
    PointerController pointer_;
    // Names and touch text of what the pointer rests on.
    ObjectProperties objectProperties_;
    // Paying and buying objects (Purchases): the one under way; groups'
    // names (who group-owned objects' money goes to); our active group
    // (what we buy as); the last outcome put in local chat.
    Purchases purchases_;

    // The snapshot camera (AppCamera.cpp): where it is and its photos
    // (SnapshotCamera), its page (on it in VR, over the window's bottom
    // right on the desktop), uploads, and what it costs to upload.
    SnapshotCamera snapshot_;
    std::unique_ptr<CameraPage> cameraPage_;
    // The minimap (MinimapPage), its own map's tiles, and whether it's
    // shown this frame (in the world, turned on, RLV letting it).
    std::unique_ptr<MinimapPage> minimapPage_;
    std::unique_ptr<WorldMap> minimapMap_;
    bool minimapShown_ = false;
    void updateMinimap();
    glm::vec4 minimapRect() const;
    std::unique_ptr<PhotoUpload> photoUpload_;
    bool cameraPressed_ = false; // the mouse's button went down on its page
    int32_t uploadPrice_ = 10;   // EconomyData's PriceUpload
    bool economyAsked_ = false;  // this session
    bool cameraAtStart_ = false; // --snapshot-camera, until it's out
    bool photoAtStart_ = false;  // --snapshot-camera photo, until it's saved
    bool streamAtStart_ = false; // --snapshot-camera stream
    bool selfieAtStart_ = false; // --snapshot-camera selfie
    std::string searchAtStart_;  // --search, until it's asked
    std::string mapDestinationAtStart_; // --map-destination, until it's shown
    // The photo's pixels (once they're back), kept to save or upload.
    std::optional<image::MipLevel> photoPixels_;
    double developingSince_ = 0.0;
    struct PhotoSave
    {
        std::mutex mutex;
        std::optional<std::pair<bool, std::string>> result;
    };
    std::shared_ptr<PhotoSave> photoSave_;
    // Each controller's pose (its grip's place, its aim's turn) as last
    // tracked, and the mouse's ray: what drags the camera; the pointer
    // dragging it, while one does.
    std::array<std::optional<SnapshotCamera::Pose>, 2> vrHandPoses_{};
    std::optional<SnapshotCamera::Pose> mousePose_; // the mouse's ray, pointing at pages
    std::array<bool, 2> vrHandTracked_{};           // each controller, this frame
    // vr.arms "animated": the arms as animated, the controllers shown (as
    // they always are in the lobby; their stand-in's mesh, made when first
    // needed).
    bool vrArmsAnimated() const { return settings_->get(setting::kVrArms) == "animated"; }
    std::optional<render::Mesh> controllerMesh_;
    // Each controller's grip, as last tracked (where its model's drawn).
    std::array<std::optional<SnapshotCamera::Pose>, 2> vrGripPoses_{};
    // Each hand's controller's real model: the runtime's (glTF), else
    // SteamVR's for its profile, read on the workers; the stand-in till
    // then, or if there's none.
    struct ControllerLook
    {
        std::vector<render::Mesh> meshes;
        std::vector<render::GpuTexture> textures;
        std::vector<render::GpuTexture> surfaces;   // (linear)
        std::vector<render::PbrMaterial> materials; // one per mesh
    };
    struct ControllerLoad
    {
        std::mutex mutex;
        bool done = false;
        std::optional<LoadedController> model;
    };
    struct HandController
    {
        std::string profile; // what it's for
        int runtimeTries = 0;
        double askedAt = -1.0e9;
        bool steamVrTried = false;
        std::shared_ptr<ControllerLoad> load;
        std::optional<ControllerLook> look;
    };
    std::array<HandController, 2> handControllers_;
    void updateControllerModel(size_t hand);
    void addControllers(render::Scene& scene);
    std::optional<int> cameraDrag_;
    bool cameraOpening_ = false;                             // to be taken out (placeCamera)
    std::optional<SnapshotCamera::Placement> cameraPlacing_; // to be put there (placeCamera)
    // Drawn over the controls' pages: its back (seen from its lens's
    // side), and on the desktop in third person, its page.
    std::vector<render::Panel> cameraPanels_;
    static constexpr uint64_t kCameraGrip = 0xCA3E7A0000000001ull;     // its title and view
    static constexpr uint64_t kCameraBackGrip = 0xCA3E7A0000000002ull; // its back
    static constexpr uint64_t kCameraShutterGrip = 0xCA3E7A0000000003ull;
    void setUpCamera();
    // Opens or puts it away (the radial menu's, a key's).
    void toggleCamera();
    SnapshotCamera::Anchors cameraAnchors(const render::Scene& scene) const;
    // In updateControls: its title grabbed or let go, then where it is
    // this frame (its page there, its view into the scene if it's due).
    void updateCameraGrab();
    void placeCamera(render::Scene& scene);
    // Once a frame: what its page asked, the photo coming back, saving,
    // uploading; what the page shows.
    void updateCamera();
    void cameraAction(const CameraPage::Action& action);
    bool cameraOverWindow() const;
    glm::vec4 cameraRect() const;
    bool cameraEvent(const SDL_Event& event);
    std::filesystem::path photoFolder() const;
    std::unordered_map<Uuid, std::string> groupNames_;
    Uuid activeGroupId_;
    uint64_t purchaseReported_ = 0;
    // Pays the prim (its money event, or its root's), or buys its link set
    // (as its root's for sale): asks what it takes, then the page shows it.
    void startPay(const world::Object& prim);
    void startBuy(const world::Object& prim);
    // Whether the prim (or its root) takes money (a money event), not worn.
    bool takesMoney(const world::Object& prim) const;
    // Its root's price, if it's known to be for sale.
    std::optional<int32_t> forSale(const world::Object& prim);
    // Each frame: time running out on one sent, its outcome in local chat.
    void updatePurchases();
    // What the page answered about one (ScriptDialogPage's).
    void purchaseAction(const ScriptDialogPage::Action& action);
    // Whom it's paid to, by name (empty while not known).
    std::string purchaseOwner();
    std::optional<world::ObjectKey> hoverKey_;
    uint64_t hoverSinceTicks_ = 0;
    const ObjectInfo* hoverInfo_ = nullptr;
    std::optional<std::array<float, 2>> pointerOverride_;
    Uuid pointAt_;
    bool loggedHoverInfo_ = false;
    std::optional<float> clickAt_;
    std::string dumpAvatar_; // --dump-avatar: a name ("self": ours), or an id
    float dumpAt_ = 45.0f;
    bool dumped_ = false;
    bool frontView_ = false;
    std::string say_; // --say, and when
    float sayAt_ = 0.0f;
    int said_ = 0;                     // 1: typing, 2: said
    bool occlusion_ = true;            // occlusion culling
    uint32_t stereoSize_ = 0;          // --stereo-benchmark: eye size, 0 off
    std::vector<std::string> without_; // --without: passes left out
    uint64_t stereoLoggedTicks_ = 0;   // its last timing log
    // The stats window's texture and mesh counts, refreshed now and then.
    TextureManager::Stats uiTextureStats_{};
    MeshManager::Stats uiMeshStats_{};
    uint64_t uiStatsTicks_ = 0;
    LocalChat localChat_;
    // Instant messages, group and ad-hoc chats (the Chat tab shows them).
    std::unique_ptr<InstantMessages> ims_;
    // Both kept on this computer, a folder per account (while logged in).
    ChatLogs chatLogs_;
    // Friends (from the login reply on) and who's around (People tab).
    Friends friends_;
    bool friendsLoaded_ = false;
    Nearby nearby_;
    // What the People tab asked for.
    // Resets an avatar's skeleton; ours is announced to viewers nearby.
    void resetSkeleton(const Uuid& avatar, bool animations);
    void peopleAction(const PeopleView::Action& action);
    // Says it in a conversation (ChatView::kNearby: local chat).
    void sayIn(const std::string& conversation, std::string_view typed);
    // An object's instant message: local chat, as said to us alone.
    void objectMessage(const InstantMessages::FromObject& m);
    // Logs chat heard (and opens the account's logs once logged in).
    void logChat();
    // Offers: what they're answered with, done (some wait for the
    // inventory's system folders to be known: since when, in seconds).
    std::unique_ptr<Offers> offers_;
    struct PendingAnswer
    {
        OfferAnswer answer;
        double since = 0.0;
    };
    std::vector<PendingAnswer> offerAnswers_;
    void updateOfferAnswers();
    // False if it waits for a folder.
    bool carryOut(const OfferAnswer& answer, double waited);
    // The folder of a folder type (-1: the root): the system folder once
    // the root's contents are known; after a while without them, the root
    // the login named. Nothing while waiting.
    std::optional<Uuid> systemFolder(int type, double waited);
    uint64_t clickedTicks_ = 0; // --click-at's press, released a moment later

    // RLV (rlv.enabled; AppRlv.cpp): the engine while it's on (null: off,
    // nothing restricted), and what it asks of the app.
    class RlvHost;
    std::unique_ptr<rlv::Host> rlvHost_; // an App::RlvHost
    std::unique_ptr<rlv::Engine> rlv_;
    void setRlv(bool on);
    // Logged out: what RLV knew of the session forgotten.
    void rlvEndSession();
    // Once a frame: garbage collection, what waited for the shared folders,
    // and restrictions that hold continuously (flying, the camera, the
    // Inventory tab), sitting's and standing's notices.
    void updateRlv();
    // Local chat heard (ChatFromSimulator): RLV's commands taken, what it
    // hides hidden; the rest to localChat_.
    void hearChat(const protocol::CircuitEvent& event);
    // An instant message RLV takes (answered, refused, accepted for us):
    // true if it's not for the rest of the app.
    bool rlvInstantMessage(const protocol::msg::ImprovedInstantMessage& im);
    // A permission request RLV answers by itself (@acceptpermission).
    bool rlvPermissions(uint64_t region, const protocol::msg::ScriptQuestion& question);
    // Says something in local chat (RLV may change it, send it elsewhere, or
    // not at all).
    void sayChat(std::string_view text, int32_t channel = 0, uint8_t type = 1);
    // A line from the viewer about RLV in local chat.
    void rlvTell(std::string_view text);
    // Whether RLV lets us do these (false: told why in chat).
    bool rlvTeleport(rlv::Teleport kind);
    bool rlvTouch(const PointerController::Hover& target);
    bool rlvSit(const world::Object& object);
    bool rlvStand();
    bool rlvInventoryAction(const MainMenu::InventoryAction& action);
    // An item's place in the inventory ("Folder/Sub/Item", as far as it's
    // fetched; its id if it isn't known), for the log.
    std::string inventoryPath(const Uuid& item) const;
    // What an outfit put on leaves on and doesn't put on (none: no RLV).
    CurrentOutfit::Holds rlvOutfitHolds();
    // An inventory offer answered: scripts told (@notify), and a folder
    // given as "#RLV/~name" put in #RLV as "~name" (once it's here: an
    // object's isn't until accepted, then found by name in the root).
    void rlvOfferAnswered(const Offer& offer, bool accepted);
    struct RlvGift
    {
        std::string given; // "#RLV/~name"
        Uuid folder;       // known (someone's), or found
        double since = 0.0;
        double lookedAt = -1e9;
    };
    std::vector<RlvGift> rlvGifts_;
    void updateRlvGifts(double now);
    // The fog of @camdraw* around us, into the scene (after its camera's
    // set); name tags and floating text beyond its first sphere taken out
    // (after they're added).
    void rlvSight(render::Scene& scene) const;
    void rlvHideFarLabels(render::Scene& scene) const;
    // @camtextures: the world's textures (not what avatars wear, nor their
    // bodies: those draws are marked worn) plain gray or a script's texture.
    void rlvBlankTextures(render::Scene& scene);
    // @setenv: what scripts set over the sky, their preset (an inventory
    // sky by name) and the Settings tab held off; @camavdist's silhouettes.
    // Each frame. And all of it undone (RLV off, logged out).
    void rlvEnvironment(double now);
    std::optional<Uuid> rlvFindSky(const std::string& name);
    void rlvRestoreSky();
    void rlvUndoEnvironment();
    void rlvSilhouettes();
    bool rlvSkyEdited_ = false;
    std::string rlvPresetShown_;
    double rlvPresetAskedAt_ = -1.0;
    bool rlvEnvironmentBlocked_ = false;
    bool rlvHadSilhouettes_ = false;
    bool rlvOnGround_ = false;
    size_t avatarDrawsFrom_ = 0; // where the avatars' bodies start in the scene's draws
    // Names in a line of chat, made up (@shownames); the names of the
    // regions we know of and of our parcel left out (@showloc).
    std::string rlvCensorNames(std::string text) const;
    std::string rlvCensorLocation(std::string text) const;
    // What we wear, for RLV (refreshed with worn_): each attachment's item,
    // root prim and point, and its prims; whether each could be taken off.
    std::vector<rlv::WornAttachment> rlvWorn_;
    std::unordered_map<Uuid, size_t> rlvPrims_; // prim -> rlvWorn_ index
    std::unordered_map<Uuid, bool> rlvLocked_;  // item -> locked last time
    // Taken off while locked: put back once gone a moment (when first
    // missed), or put on where it may not be: taken off again.
    std::unordered_map<Uuid, std::pair<rlv::WornAttachment, double>> rlvMissing_;
    std::unordered_map<Uuid, double> rlvReattached_; // item -> when last put back
    std::vector<rlv::WornWearable> rlvWearing_;
    std::optional<world::ObjectKey> rlvSelfKey_; // our avatar's, and since when
    double rlvSelfSince_ = 0.0;
    void rlvLookAtWorn(double now);
    // The #RLV folder: when it was last fetched (with what's under it;
    // negative: never), fetching now.
    Uuid rlvShared_;
    double rlvSharedAt_ = -1e9;
    bool rlvSharedFetching_ = false;
    bool rlvSharedWait_ = false; // something given into it: wait for the next fetch
    bool rlvSharedReady(double now);
    // The links in these folders resolved (their items fetched: a folder's
    // links at a time, once each); false while they're asked for.
    bool rlvLinksReady(std::span<const Uuid> folders);
    std::unordered_set<Uuid> rlvLinksFetching_;
    std::unordered_set<Uuid> rlvLinksFetched_;
    double rlvGarbageAt_ = 0.0;
    // Sitting and standing: what on, where we stood before (global), and
    // whether we could stand (for the notice).
    bool rlvWasSitting_ = false;
    Uuid rlvSatOn_;
    std::optional<glm::dvec3> rlvStoodAt_;
    std::optional<glm::dvec3> rlvSatFrom_;
    bool rlvCouldStand_ = true;
    std::optional<float> rlvDayTime_; // the sky's time a script set
    // Our groups (AgentGroupDataUpdate) and the active one's name.
    std::vector<std::pair<Uuid, std::string>> groups_;
    std::string activeGroupName_;
    bool agentDataAsked_ = false;

    // The VR controls (radial menu, keyboard): the controllers point at
    // them; on the desktop, in first person, the mouse does (the right
    // button holds the menu open; Tab, held, frees the cursor to point
    // with).
    VrControls controls_;
    // What the radial menu holds: written here, all of it.
    MenuItem radialMenu();
    // The pointers this frame (before the pointer's ray is aimed), and what
    // they're on.
    void updateControls(render::Scene& scene);
    std::array<VrControls::Pointed, VrControls::kPointers> controlsPointed_{};
    std::optional<PointerController::Ray> vrAim_; // the right controller's ray
    glm::quat vrAimOrientation_{1.0f, 0.0f, 0.0f, 0.0f}; // and its orientation (scene)
    std::array<bool, 2> vrTrigger_{};             // held (with some slack)
    bool vrSqueeze_ = false; // the right grip: held (with some slack); turns what's carried
    // The left menu button, held: with both controllers it's the
    // microphone's (and talking through it, with push to talk).
    bool vrVoiceButton_ = false;
    bool vrVoiceTalking_ = false;
    void voiceButtonChanged(bool held);
    // The controllers' aims steadied (vr.pointer_smoothing), in the
    // headset's space so walking and turning don't drag the rays behind.
    std::array<VrPointerSmoothing, 2> vrAimSmoothing_{};
    uint64_t vrAimTicks_ = 0;
    bool cursorFree() const; // first person, the cursor let go of to point with
    // First person on the screen (not in a headset), the cursor not let go
    // of: the mouse captured, its motion turning the view. In a headset
    // the cursor stays free, to find on the desktop.
    bool mouseCaptured() const;
    bool vrScaling_ = true;  // the radial menu's "Avatar scale"
    // The primary action (a controller's trigger, a click): on what the
    // pointer's on, its click action: sit if that's what it does, else
    // touch; held a moment on something that isn't touched, sit on it.
    // The radial menu offers both (menuTarget_), the click's first.
    void primaryPress();
    void primaryRelease();
    void sitOn(const PointerController::Hover& hover);
    bool sitting() const; // on an object
    // On the ground (the region's ground sit: its animation plays on us).
    bool sittingOnGround() const;
    // Whether a click on `hover` sits (its click action is sit, and we can).
    bool clickSits(const PointerController::Hover& hover) const;
    // What the pointer was on as the radial menu opened, and what its
    // script calls touching and sitting (llSetTouchText, llSetSitText):
    // the menu offers both, what a click on it does first.
    struct MenuTarget
    {
        PointerController::Hover hover;
        std::string touchName;
        std::string sitName;
    };
    std::optional<MenuTarget> menuTarget_;
    void radialMenuOpening();
    struct SitHold
    {
        world::ObjectKey key;
        uint64_t sinceTicks = 0;
    };
    std::optional<SitHold> sitHold_;
    bool mouselookPressed_ = false; // the left button went to scripts (mouselook)
    // The pointer's ray this frame (none over the UI or while dragging).
    std::optional<PointerController::Ray> pointerRay(const render::Scene& scene) const;
    // The regions' water and the water beyond them, with the day's water
    // settings, into the scene.
    void addWater(render::Scene& scene, float seconds);
    // Our avatar's viewer-made motion (avatar::IkGoals). Desktop: the head
    // looks where the pointer is; while pressing on something, the left
    // hand reaches for it (the arm the official viewer points with). (VR
    // will give the headset's and controllers' poses instead.)
    void updateIk(const render::Scene& scene, const std::optional<PointerController::Ray>& ray);
    void releasePointer();
    // First person (the official viewer's mouselook) on or off: the camera
    // at our eyes, our head hidden, the mouse captured.
    void setFirstPerson(bool on);
    // Others' look-at and point-at, as their heads and arms move.
    void updateOthersIk(const Uuid& self, float seconds);
    // A look-at or point-at's target in the scene (nothing if what it's at
    // isn't known here).
    std::optional<glm::vec3> attentionPoint(const ViewerEffects::Target& target, bool look);
    // Our look-at and point-at to viewers nearby (ViewerEffects).
    void sendAttention(const Uuid& self, bool looking, double seconds,
                       const glm::vec3& cameraForward);
    struct Ik
    {
        std::optional<glm::vec3> reachPoint; // what was pressed on (scene coordinates)
        bool reaching = false;
        // What was pressed, and how far from the camera: dragging off it,
        // the hand follows the pointer's ray at that distance.
        std::optional<world::ObjectKey> pressed;
        float pressDistance = 0.0f;
        glm::vec3 rayOrigin{0.0f};
        ViewerEffects effects; // told to viewers nearby, and theirs
        // Others' look-at and point-at, eased as ours.
        struct Other
        {
            glm::vec3 lookPoint{0.0f};
            float lookWeight = 0.0f;
            glm::vec3 pointPoint{0.0f};
            float pointWeight = 0.0f;
        };
        std::unordered_map<Uuid, Other> others;
        // Targets' keys by id (looked up once, checked after).
        std::unordered_map<Uuid, world::ObjectKey> targetKeys;
        glm::vec3 lookPoint{0.0f};
        float lookWeight = 0.0f;
        float handWeight = 0.0f;
        uint64_t lastTicks = 0;
    } ik_;
    void pressPointer();
    // An Alt click at window position (x, y): the camera focuses on what's
    // there (the prim under the pointer, or the ground), as the official
    // viewer's (lltoolfocus.cpp).
    void altFocus(float x, float y);
    // The camera behind our avatar, looking where it faces (on arriving, and
    // walking off from an Alt focus).
    void cameraBehindAgent();
    // The cursor held while the camera is dragged with the mouse, and where
    // the drag began (put back there after).
    void syncDragCapture();
    bool dragCaptured_ = false;
    glm::vec2 dragFrom_{0.0f};
    std::unique_ptr<TreeView> trees_;
    TerrainTextures terrainTextures_;
    // Remembered accounts, the logging in (apart from the UI), its panel.
    std::unique_ptr<SavedLogins> savedLogins_;
    std::unique_ptr<LoginFlow> loginFlow_;
    std::unique_ptr<LoginPanel> loginPanel_;
    std::unique_ptr<SceneAssets> sceneAssets_;
    ShutdownMark sessionGone_{"the session and the world thread are gone"};
    std::unique_ptr<session::Session> session_;
    // Session-lifetime, created and destroyed together with session_. The
    // world thread owns the world; world_ is the snapshot this frame reads.
    std::unique_ptr<world::WorldThread> worldThread_;
    std::shared_ptr<const world::World> world_;
    TerrainView terrainView_;
    std::vector<session::RegionMessage> regionMessages_;
    std::vector<session::RegionEvent> regionEvents_;
    std::vector<world::WorldRequest> worldRequests_;
    std::vector<std::pair<uint32_t, uint8_t>> objectRequests_;
    std::optional<uint64_t> originHandle_; // world coordinates are relative to this region
    uint64_t seenArrivals_ = 0;
    std::optional<world::ObjectKey> agentKey_; // our avatar's object, when last found
    uint64_t agentSearchRevision_ = ~0ull;     // objects revision we last searched
    std::optional<glm::dvec3> lastAgentGlobal_;
    // Avatars without an appearance: when to ask for it (next).
    std::unordered_map<Uuid, std::chrono::steady_clock::time_point> appearanceDue_;
    std::chrono::steady_clock::time_point nextAppearanceCheck_{};
    AgentController agent_;
    // The keys (keys.*) and the controllers' layout (vr.handedness, the
    // free inputs: vr.button_a and the rest).
    KeyBindings keyBindings_;
    ControllerBindings controllerBindings_;
    // The free inputs' actions this frame (updateVrButtons), and doing
    // what they're pressed for.
    ControllerBindings::Actions vrButtons_;
    void updateVrButtons(const xr::HeadsetFrame& frame);
    // The pointer that clicks the world: the main hand's in a headset, the
    // mouse's (1) on the desktop.
    size_t mainPointer() const
    {
        return headset_ && headset_->running() ? controllerBindings_.mainHand() : 1;
    }
    // A key the Settings tab took (capture): its letting go isn't anyone's.
    std::optional<SDL_Scancode> capturedKey_;
    // Stands up (sitting on something or the ground), or sits on the ground.
    void standOrSit();
    std::string pendingTeleport_;      // --teleport, once we're in
    std::optional<float> walkHeading_; // --walk
    uint64_t arrivedTicks_ = 0;
    // Where an arrival put the camera behind the avatar (global m): once
    // the avatar is seen, the camera moved on by where it really is (a
    // teleport's landing point is often a few meters from where it said).
    std::optional<glm::dvec3> arrivalGlobal_;
    uint64_t lastMemoryLog_ = 0;
    std::array<char, 256> teleportInput_{};

    CameraController camera_;
    bool running_ = true;
    bool showDemoWindow_ = false;
    bool showWornMesh_ = false;
    bool showTestScene_ = false;
    bool pbrTerrain_ = false;
    bool wantFirstPerson_ = false;
    bool fixedCamera_ = false; // --camera given: don't move it to the agent
    std::filesystem::path screenshotPath_;
    float screenshotDelay_ = 0.0f;
    bool screenshotRequested_ = false;
    uint64_t startTicks_ = 0;
    uint64_t lastFrameTicks_ = 0;
    // Recent frame times (milliseconds, oldest first) for the FPS overlay.
    std::vector<float> frameTimes_;
    FrameProfile profile_;
    render::Scene scene_; // this frame's, kept for its lists' capacity
    bool showFps_ = true;
    bool shadows_ = true;
    // HUD attachments in a headset (AppHud.cpp; render::Hud, HudLayout,
    // vr.hud_*): each HUD on a panel of its own, showing its part of a
    // virtual screen, where its attachment (HudLayout) says; dragged by its
    // title bar, shown while the main menu's open. On the desktop, all over
    // the screen (unless the developer settings try the headset's on it:
    // hudAsInVr_).
    HudAttachment hudDefault_ = HudAttachment::Always; // vr.hud_default
    HudLayout hudLayout_;
    std::string hudLayoutFile_; // the file hudLayout_ is open on (empty: none)
    // Temporary attachments' places: never kept (they won't be seen again).
    std::unordered_map<Uuid, HudPlace> hudTemporary_;
    bool hudAsInVr_ = false;
    // The virtual screen HUDs lay out on off the window (pixels), and the
    // panel in front's distance ahead and height (m).
    glm::ivec2 hudScreen_{1920, 1080};
    float hudDistance_ = 1.2f;
    float hudHeight_ = 0.6f;
    // HUDs snapped to the main menu's sides: turned in toward the eyes this
    // much (radians, vr.hud_menu_fold), about its edges.
    float hudMenuFold_ = 0.0f;
    HudFollow hudFollow_;
    // This frame's: whether the title bars show (the main menu's open), and
    // the HUDs shown, each on its own surface (the first surface is the
    // desktop's).
    bool hudBars_ = false;
    std::unordered_map<Uuid, uint16_t> hudSurfaceIndex_;
    struct HudShown
    {
        Uuid id;                            // its root's
        Uuid key;                           // hudKey()
        const world::Object* root = nullptr; // this frame's only
        bool temporary = false;             // a temporary attachment
        HudPlace place;
        std::string name;
        // Its root's point in the scene (HUD space's frame there) and
        // meters a unit of HUD space is; nothing while it's off the screen.
        std::optional<glm::mat4> frame;
        float scale = 1.0f;
        // Its part of the screen: its middle from its root's point, and its
        // size (units of HUD space).
        glm::vec2 offset{0.0f};
        glm::vec2 extent{0.0f};
        // Its title bar (panelFacing's frame), and its size in pixels.
        glm::mat4 bar{1.0f};
        glm::vec2 barSize{0.0f};
    };
    std::vector<HudShown> hudShown_;
    // Last frame's (as their title bars were then: what presses are on;
    // their roots aren't kept).
    std::vector<HudShown> hudLastShown_;
    // The HUD (by its root) this frame's pick ray meets on its panel: the
    // ray is aimed at last frame's surfaces, and a HUD's surface number can
    // change from frame to frame (they're numbered as first seen).
    std::optional<Uuid> pickHud_;
    // When each HUD (by its root) was last pointed at (it or its title
    // bar; seconds): its title bar shows until a while after.
    std::unordered_map<Uuid, double> hudPointedAt_;
    // Where a dragged HUD snaps to if it's let go now: what to (and that
    // one's frame), where its middle goes (HUD space's frame) and meters a
    // unit of HUD space is there; what to call it.
    struct HudSnap
    {
        HudAttachment attachment = HudAttachment::AvatarSpace;
        glm::mat4 anchor{1.0f};
        glm::mat4 slot{1.0f};
        float scale = 1.0f;
        const char* name = "";
        // An edge of the main menu: which, and where its middle is along it.
        HudEdge edge = HudEdge::None;
        float along = 0.0f;
    };
    // A HUD being dragged by its title bar: by which pointer, where on it
    // (in its frame, unscaled meters) and how far along the ray; where it
    // is now (as shown when picked up: its place, its part of the screen);
    // where it'd snap to.
    struct HudDrag
    {
        Uuid root;
        Uuid key; // hudKey()
        bool temporary = false;
        int pointer = 0;
        glm::vec3 grab{0.0f};
        float distance = 1.0f;
        float scale = 1.0f;
        glm::mat4 frame{1.0f};
        HudPlace place;
        glm::vec2 offset{0.0f};
        glm::vec2 extent{0.0f};
        std::optional<HudSnap> snap;
    };
    std::optional<HudDrag> hudDrag_;
    // What HUDs are attached to (HudAttachment), in the scene, this frame
    // (HUD space's frames: faced from -X, +Y left, +Z up): the panel in
    // front (its middle) and meters a unit of HUD space is there; the main
    // menu (its middle, and its size; nothing: closed) and meters a unit is
    // on it; the avatar's center (not turning); the wrists and the hands
    // (left, right: the controllers', else the avatar's; nothing: not
    // there), and meters a unit is on them.
    glm::mat4 hudFront_{1.0f};
    float hudFrontScale_ = 1.0f;
    std::optional<glm::mat4> hudMenu_;
    glm::vec2 hudMenuSize_{0.0f};
    float hudMenuScale_ = 1.0f;
    glm::mat4 hudAvatar_{1.0f};
    std::array<std::optional<glm::mat4>, 2> hudWrists_{};
    std::array<std::optional<glm::mat4>, 2> hudHands_{};
    float hudHandScale_ = 1.0f;
    // Meters a unit of HUD space is on what `attachment` is, at size 1.
    float hudBaseScale(HudAttachment attachment) const;
    // What a HUD placed with `attachment` is relative to (nothing: not
    // there this frame).
    std::optional<glm::mat4> hudAnchor(HudAttachment attachment) const;
    // Where the dragged HUD would snap to if let go now (nothing: where
    // it is), by its pointer's ray.
    std::optional<HudSnap> hudSnapOf(const HudDrag& drag) const;
    // While a HUD's dragged: where it can snap to, and where it will.
    void showHudSnaps(render::Scene& scene) const;
    // HUDs are shown somewhere other than over the window (a headset's).
    bool hudOffWindow() const;
    // How a HUD (by its root) is shown (its place, or the default); placed
    // (nothing: back to the default), kept unless it's temporary.
    // By hudKey().
    HudPlace hudPlaceOf(const Uuid& key) const;
    // Where new HUDs go (nothing kept for it, or reset), and not hidden: a
    // full-screen one is over the eyes only then.
    bool hudUnplaced(const Uuid& key) const;
    void setHudPlace(const Uuid& key, bool temporary, std::optional<HudPlace> place);
    // What a HUD's place is kept by: the inventory item it's worn from (an
    // attachment's own id changes each time it's rezzed: every login);
    // a temporary attachment's own id (it has no item, and its place
    // lasts the session only).
    static Uuid hudKey(const world::Object& root);
    // Our HUD attachments (their roots), this frame; and whether one's a
    // temporary attachment (llAttachToAvatarTemp: not in our inventory, so
    // its place isn't kept).
    std::vector<const world::Object*> ownHuds() const;
    static bool hudIsTemporary(const world::Object& root);
    // Which surface a HUD (by its root) goes on now, or nothing (not shown).
    std::optional<uint16_t> hudSurfaceOf(const world::Object& root);
    // hudLayout_ on our account's file once we're logged in; closed out.
    // And this frame's HUDs forgotten.
    void beginHuds();
    // Where they show this frame (render::Hud's surfaces and panels), and
    // their title bars.
    void placeHud(render::Scene& scene);
    // Title bars pressed (their keys; else dragging begins), and drags
    // followed and let go (after the VR controls' update).
    void updateHudDrag(double now);
    double hudDragAt_ = 0.0;
    float bandwidth_ = session::kDefaultBandwidthKbps; // kbps, for each new session
    ShutdownMark destroying_{"destroying the app"}; // last: the first to go
};

} // namespace viewer
