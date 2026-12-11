#include "viewer/xr/Headset.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/core/Log.hpp"

// OpenXR's own types first: SDL_openxr.h then uses them.
#include <openxr/openxr.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_openxr.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <initializer_list>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace viewer::xr
{

namespace
{

// An OpenXR structure, zeroed, of its type.
template <typename T>
T make(XrStructureType type)
{
    T value{};
    value.type = type;
    return value;
}

// OpenXR's axes (+X right, +Y up, -Z forward) to ours (+X forward, +Y
// left, +Z up): a rotation, so orientations turn the same way.
glm::vec3 toViewer(const XrVector3f& v)
{
    return {-v.z, -v.x, v.y};
}

glm::quat toViewer(const XrQuaternionf& q)
{
    return glm::quat(q.w, -q.z, -q.x, q.y);
}

const char* stateName(XrSessionState state)
{
    switch(state)
    {
    case XR_SESSION_STATE_IDLE:
        return "idle";
    case XR_SESSION_STATE_READY:
        return "ready";
    case XR_SESSION_STATE_SYNCHRONIZED:
        return "synchronized";
    case XR_SESSION_STATE_VISIBLE:
        return "visible";
    case XR_SESSION_STATE_FOCUSED:
        return "focused";
    case XR_SESSION_STATE_STOPPING:
        return "stopping";
    case XR_SESSION_STATE_LOSS_PENDING:
        return "loss pending";
    case XR_SESSION_STATE_EXITING:
        return "exiting";
    default:
        return "unknown";
    }
}

// Higher than anyone's eyes are (above it, a headset isn't being worn).
constexpr float kTallestEyes = 2.3f;
// Farther than anyone reaches from their eyes: a controller set down, not
// held.
constexpr float kLongestReach = 1.2f;

} // namespace

struct Headset::Impl
{
    XrInstance instance = XR_NULL_HANDLE;
    XrSystemId system = XR_NULL_SYSTEM_ID;
    SDL_GPUDevice* device = nullptr;
    XrSession session = XR_NULL_HANDLE;
    XrSpace local = XR_NULL_HANDLE; // the room, around where the head started
    XrSpace view = XR_NULL_HANDLE;  // the head
    XrSpace stage = XR_NULL_HANDLE; // the play area, its floor at 0 (if the runtime has one)
    XrSessionState state = XR_SESSION_STATE_UNKNOWN;
    bool running = false;
    bool ended = false;

    // The OpenXR functions used, from the runtime.
    PFN_xrGetInstanceProcAddr getProcAddr = nullptr;
    PFN_xrGetInstanceProperties getInstanceProperties = nullptr;
    PFN_xrGetSystemProperties getSystemProperties = nullptr;
    PFN_xrEnumerateViewConfigurationViews enumerateViewConfigurationViews = nullptr;
    PFN_xrCreateReferenceSpace createReferenceSpace = nullptr;
    PFN_xrDestroySpace destroySpace = nullptr;
    PFN_xrDestroySession destroySession = nullptr;
    PFN_xrPollEvent pollEvent = nullptr;
    PFN_xrBeginSession beginSession = nullptr;
    PFN_xrEndSession endSession = nullptr;
    PFN_xrWaitFrame waitFrame = nullptr;
    PFN_xrBeginFrame beginFrame = nullptr;
    PFN_xrEndFrame endFrame = nullptr;
    PFN_xrLocateViews locateViews = nullptr;
    PFN_xrLocateSpace locateSpace = nullptr;
    PFN_xrAcquireSwapchainImage acquireSwapchainImage = nullptr;
    PFN_xrWaitSwapchainImage waitSwapchainImage = nullptr;
    PFN_xrReleaseSwapchainImage releaseSwapchainImage = nullptr;
    PFN_xrStringToPath stringToPath = nullptr;
    PFN_xrCreateActionSet createActionSet = nullptr;
    PFN_xrCreateAction createAction = nullptr;
    PFN_xrSuggestInteractionProfileBindings suggestBindings = nullptr;
    PFN_xrAttachSessionActionSets attachActionSets = nullptr;
    PFN_xrCreateActionSpace createActionSpace = nullptr;
    PFN_xrSyncActions syncActions = nullptr;
    PFN_xrGetActionStateFloat getFloat = nullptr;
    PFN_xrGetActionStateVector2f getVector2 = nullptr;
    PFN_xrGetActionStateBoolean getBoolean = nullptr;
    PFN_xrGetCurrentInteractionProfile getCurrentInteractionProfile = nullptr;
    PFN_xrPathToString pathToString = nullptr;

    // The extensions asked for beyond SDL's own (the ones the runtime has,
    // of those we use), and their functions once the instance is made.
    std::vector<const char*> extensions;
    bool msftControllerModel = false;
    bool fbRenderModel = false;
    PFN_xrGetControllerModelKeyMSFT getControllerModelKey = nullptr;
    PFN_xrLoadControllerModelMSFT loadControllerModel = nullptr;
    PFN_xrEnumerateRenderModelPathsFB enumerateRenderModelPaths = nullptr;
    PFN_xrGetRenderModelPropertiesFB getRenderModelProperties = nullptr;
    PFN_xrLoadRenderModelFB loadRenderModel = nullptr;
    bool handTracking = false;
    bool handTrackingSource = false; // (says whether it's from a controller)
    bool handMotionRange = false;
    PFN_xrCreateHandTrackerEXT createHandTracker = nullptr;
    PFN_xrDestroyHandTrackerEXT destroyHandTracker = nullptr;
    PFN_xrLocateHandJointsEXT locateHandJoints = nullptr;
    bool extensionsChosen = false;
    bool renderModelPathsListed = false; // (FB: listed before properties are asked)
    void chooseExtensions();
    std::vector<uint8_t> msftModel(size_t hand);
    std::vector<uint8_t> fbModel(size_t hand);

    // The controllers (one action each, for both hands: left, right).
    XrActionSet actions = XR_NULL_HANDLE;
    std::array<XrPath, 2> handPaths{};
    XrAction gripPose = XR_NULL_HANDLE;
    XrAction aimPose = XR_NULL_HANDLE;
    XrAction trigger = XR_NULL_HANDLE;
    XrAction squeeze = XR_NULL_HANDLE;
    XrAction stick = XR_NULL_HANDLE;
    XrAction stickClick = XR_NULL_HANDLE;
    XrAction primary = XR_NULL_HANDLE;
    XrAction secondary = XR_NULL_HANDLE;
    std::array<XrSpace, 2> gripSpaces{};
    std::array<XrSpace, 2> aimSpaces{};
    bool createActions();
    void readHands(HeadsetFrame& frame);

    // The fingers (XR_EXT_hand_tracking).
    std::array<XrHandTrackerEXT, 2> handTrackers{};
    std::array<bool, 2> fingersTracked{}; // as last logged
    void createHandTrackers();
    void readFingers(size_t h, HeadsetFrame::Hand& hand);

    // Diagnostics: the controllers the runtime says each hand holds, logged
    // when they change, and the grip and aim poses logged when a trigger is
    // pulled (to compare runtimes' grip poses).
    void logInteractionProfiles();
    std::string pathName(XrPath path) const;
    std::array<std::string, 2> profiles;
    uint64_t profilesChanged = 0;
    std::array<bool, 2> triggerHeld{};

    struct Swapchain
    {
        XrSwapchain handle = XR_NULL_HANDLE;
        SDL_GPUTexture** images = nullptr;
        bool acquired = false; // an image of it, this frame
    };
    std::array<Swapchain, 2> swapchains{};
    uint32_t width = 0;
    uint32_t height = 0;
    SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_INVALID;

    // The frame under way: waited for (xrWaitFrame), begun (xrBeginFrame),
    // its images acquired.
    bool waited = false;
    bool begun = false;
    bool rendering = false;
    XrTime displayTime = 0;
    std::array<XrView, 2> views{};

    // Ending frames (xrEndFrame, where the runtime waits for the GPU to be
    // done with the eyes) on a thread of its own, so the next frame's scene
    // is built meanwhile; the next xrBeginFrame waits for it (finishEnd).
    struct Ending
    {
        std::array<XrCompositionLayerProjectionView, 2> views{};
        XrCompositionLayerProjection layer{};
        const XrCompositionLayerBaseHeader* layers[1] = {};
        XrFrameEndInfo info{};
    };
    Ending ending;
    std::thread ender;
    std::mutex endMutex;
    std::condition_variable endChanged;
    bool endPending = false; // `ending` waits for the thread, or is being ended
    bool stopEnder = false;
    void endLoop();
    void finishEnd()
    {
        std::unique_lock lock(endMutex);
        endChanged.wait(lock, [&] { return !endPending; });
    }
    // xrBeginFrame for the frame waited for (once the last one has ended).
    void begin();

    // How much wider than the display each eye is drawn, per side, as a
    // fraction of its view (prepare).
    float overscan = 0.0f;

    // The origin: where the head was, and its heading (radians, around +Z).
    bool recenterPending = true;
    glm::vec3 origin{0.0f};
    float originYaw = 0.0f;

    float leash = Headset::kDefaultLeash; // (setLeash)

    // The eyes' highest above the floor so far (standing up straight).
    float eyeHeight = 0.0f;
    // The farthest a controller has been from the head so far.
    float reach = 0.0f;

    bool load();
    bool createSwapchains();
    void releaseImages();
    Pose relative(const glm::vec3& position, const glm::quat& orientation) const
    {
        const glm::quat unturn = glm::angleAxis(-originYaw, glm::vec3(0.0f, 0.0f, 1.0f));
        return {unturn * (position - origin), unturn * orientation};
    }

    ~Impl()
    {
        if(ender.joinable())
        {
            {
                std::lock_guard lock(endMutex);
                stopEnder = true;
            }
            endChanged.notify_all();
            ender.join();
        }
        if(device)
        {
            SDL_WaitForGPUIdle(device);
        }
        for(Swapchain& s : swapchains)
        {
            if(s.handle)
            {
                SDL_DestroyGPUXRSwapchain(device, s.handle, s.images);
            }
        }
        for(XrSpace space :
            {gripSpaces[0], gripSpaces[1], aimSpaces[0], aimSpaces[1], view, local, stage})
        {
            if(space && destroySpace)
            {
                destroySpace(space);
            }
        }
        for(XrHandTrackerEXT tracker : handTrackers)
        {
            if(tracker)
            {
                destroyHandTracker(tracker);
            }
        }
        if(session && destroySession)
        {
            destroySession(session);
        }
        // The instance goes with the GPU device (SDL made it).
        if(!extensions.empty())
        {
            SDL_OpenXR_UnloadLibrary(); // (chooseExtensions loaded it)
        }
    }
};

Headset::Headset() : impl_(std::make_unique<Impl>()) {}

Headset::~Headset() = default;

std::unique_ptr<Headset> Headset::prepare(float overscan)
{
    std::unique_ptr<Headset> headset(new Headset());
    headset->impl_->overscan = std::clamp(overscan, 0.0f, 0.5f);
    return headset;
}

void Headset::addDeviceProperties(SDL_PropertiesID props)
{
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_ENABLE_BOOLEAN, true);
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_INSTANCE_POINTER, &impl_->instance);
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_SYSTEM_ID_POINTER, &impl_->system);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_APPLICATION_NAME_STRING, branding::kName);
    SDL_SetNumberProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_APPLICATION_VERSION_NUMBER, 1);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_ENGINE_NAME_STRING, branding::kName);
    impl_->chooseExtensions();
    if(!impl_->extensions.empty())
    {
        SDL_SetNumberProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_EXTENSION_COUNT_NUMBER,
                              static_cast<Sint64>(impl_->extensions.size()));
        SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_EXTENSION_NAMES_POINTER,
                               impl_->extensions.data());
    }
}

void Headset::Impl::chooseExtensions()
{
    if(std::exchange(extensionsChosen, true))
    {
        return; // (asked once)
    }
    // The runtime's extensions, asked before the instance is made (through
    // the loader SDL opens: kept open till we're done).
    if(!SDL_OpenXR_LoadLibrary())
    {
        return;
    }
    const auto proc =
        reinterpret_cast<PFN_xrGetInstanceProcAddr>(SDL_OpenXR_GetXrGetInstanceProcAddr());
    PFN_xrEnumerateInstanceExtensionProperties enumerate = nullptr;
    if(!proc || XR_FAILED(proc(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties",
                               reinterpret_cast<PFN_xrVoidFunction*>(&enumerate))))
    {
        SDL_OpenXR_UnloadLibrary();
        return;
    }
    uint32_t count = 0;
    std::vector<XrExtensionProperties> offered;
    if(XR_SUCCEEDED(enumerate(nullptr, 0, &count, nullptr)) && count > 0)
    {
        offered.resize(count, make<XrExtensionProperties>(XR_TYPE_EXTENSION_PROPERTIES));
        if(XR_FAILED(enumerate(nullptr, count, &count, offered.data())))
        {
            offered.clear();
        }
    }
    const auto has = [&](const char* name)
    {
        return std::ranges::any_of(offered, [&](const XrExtensionProperties& e)
                                   { return std::string_view(e.extensionName) == name; });
    };
    if(has(XR_MSFT_CONTROLLER_MODEL_EXTENSION_NAME))
    {
        extensions.push_back(XR_MSFT_CONTROLLER_MODEL_EXTENSION_NAME);
        msftControllerModel = true;
    }
    else if(has(XR_FB_RENDER_MODEL_EXTENSION_NAME))
    {
        extensions.push_back(XR_FB_RENDER_MODEL_EXTENSION_NAME);
        fbRenderModel = true;
    }
    // The wearer's fingers.
    if(has(XR_EXT_HAND_TRACKING_EXTENSION_NAME))
    {
        extensions.push_back(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
        handTracking = true;
        if(has(XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME))
        {
            extensions.push_back(XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME);
            handTrackingSource = true;
        }
        if(has(XR_EXT_HAND_JOINTS_MOTION_RANGE_EXTENSION_NAME))
        {
            extensions.push_back(XR_EXT_HAND_JOINTS_MOTION_RANGE_EXTENSION_NAME);
            handMotionRange = true;
        }
    }
    if(extensions.empty())
    {
        SDL_OpenXR_UnloadLibrary();
        return;
    }
    for(const char* name : extensions)
    {
        log::info("OpenXR: asking for {}", name);
    }
}

bool Headset::Impl::load()
{
    getProcAddr =
        reinterpret_cast<PFN_xrGetInstanceProcAddr>(SDL_OpenXR_GetXrGetInstanceProcAddr());
    if(!getProcAddr)
    {
        log::error("OpenXR: no xrGetInstanceProcAddr: {}", SDL_GetError());
        return false;
    }
    bool ok = true;
    auto get = [&](const char* name, auto& function)
    {
        if(XR_FAILED(getProcAddr(instance, name, reinterpret_cast<PFN_xrVoidFunction*>(&function))))
        {
            log::error("OpenXR: the runtime has no {}", name);
            ok = false;
        }
    };
    get("xrGetInstanceProperties", getInstanceProperties);
    get("xrGetSystemProperties", getSystemProperties);
    get("xrEnumerateViewConfigurationViews", enumerateViewConfigurationViews);
    get("xrCreateReferenceSpace", createReferenceSpace);
    get("xrDestroySpace", destroySpace);
    get("xrDestroySession", destroySession);
    get("xrPollEvent", pollEvent);
    get("xrBeginSession", beginSession);
    get("xrEndSession", endSession);
    get("xrWaitFrame", waitFrame);
    get("xrBeginFrame", beginFrame);
    get("xrEndFrame", endFrame);
    get("xrLocateViews", locateViews);
    get("xrLocateSpace", locateSpace);
    get("xrAcquireSwapchainImage", acquireSwapchainImage);
    get("xrWaitSwapchainImage", waitSwapchainImage);
    get("xrReleaseSwapchainImage", releaseSwapchainImage);
    get("xrStringToPath", stringToPath);
    get("xrCreateActionSet", createActionSet);
    get("xrCreateAction", createAction);
    get("xrSuggestInteractionProfileBindings", suggestBindings);
    get("xrAttachSessionActionSets", attachActionSets);
    get("xrCreateActionSpace", createActionSpace);
    get("xrSyncActions", syncActions);
    get("xrGetActionStateFloat", getFloat);
    get("xrGetActionStateVector2f", getVector2);
    get("xrGetActionStateBoolean", getBoolean);
    get("xrGetCurrentInteractionProfile", getCurrentInteractionProfile);
    get("xrPathToString", pathToString);
    // The controllers' models (none: not drawn as the runtime has them).
    auto optional = [&](const char* name, auto& function)
    {
        if(XR_FAILED(getProcAddr(instance, name, reinterpret_cast<PFN_xrVoidFunction*>(&function))))
        {
            function = nullptr;
        }
    };
    if(msftControllerModel)
    {
        optional("xrGetControllerModelKeyMSFT", getControllerModelKey);
        optional("xrLoadControllerModelMSFT", loadControllerModel);
        msftControllerModel = getControllerModelKey && loadControllerModel;
    }
    if(fbRenderModel)
    {
        optional("xrEnumerateRenderModelPathsFB", enumerateRenderModelPaths);
        optional("xrGetRenderModelPropertiesFB", getRenderModelProperties);
        optional("xrLoadRenderModelFB", loadRenderModel);
        fbRenderModel = enumerateRenderModelPaths && getRenderModelProperties && loadRenderModel;
    }
    if(handTracking)
    {
        optional("xrCreateHandTrackerEXT", createHandTracker);
        optional("xrDestroyHandTrackerEXT", destroyHandTracker);
        optional("xrLocateHandJointsEXT", locateHandJoints);
        handTracking = createHandTracker && destroyHandTracker && locateHandJoints;
    }
    return ok;
}

bool Headset::Impl::createSwapchains()
{
    uint32_t count = 0;
    if(XR_FAILED(enumerateViewConfigurationViews(
           instance, system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &count, nullptr)) ||
       count < 2)
    {
        log::error("OpenXR: the headset has no stereo views");
        return false;
    }
    std::vector<XrViewConfigurationView> configs(
        count, make<XrViewConfigurationView>(XR_TYPE_VIEW_CONFIGURATION_VIEW));
    if(XR_FAILED(enumerateViewConfigurationViews(instance, system,
                                                 XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, count,
                                                 &count, configs.data())))
    {
        return false;
    }
    // Both eyes at one size (the renderer draws a frame's views alike): the
    // larger of what's recommended, bigger by the overscan (as many pixels
    // to the degree).
    width = std::max(configs[0].recommendedImageRectWidth, configs[1].recommendedImageRectWidth);
    height = std::max(configs[0].recommendedImageRectHeight, configs[1].recommendedImageRectHeight);
    const float grow = 1.0f + 2.0f * overscan;
    width = static_cast<uint32_t>(std::lround(static_cast<float>(width) * grow));
    height = static_cast<uint32_t>(std::lround(static_cast<float>(height) * grow));

    // 8-bit sRGB if there is one (the hardware encodes what we write), in
    // the runtime's order of preference; otherwise its first.
    int formatCount = 0;
    SDL_GPUTextureFormat* formats = SDL_GetGPUXRSwapchainFormats(device, session, &formatCount);
    if(!formats || formatCount == 0)
    {
        log::error("OpenXR: no swapchain formats: {}", SDL_GetError());
        SDL_free(formats);
        return false;
    }
    format = formats[0];
    for(int i = 0; i < formatCount; i++)
    {
        if(formats[i] == SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB ||
           formats[i] == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB)
        {
            format = formats[i];
            break;
        }
    }
    SDL_free(formats);

    for(Swapchain& s : swapchains)
    {
        XrSwapchainCreateInfo info = make<XrSwapchainCreateInfo>(XR_TYPE_SWAPCHAIN_CREATE_INFO);
        info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
        info.sampleCount = 1;
        info.width = width;
        info.height = height;
        info.faceCount = 1;
        info.arraySize = 1;
        info.mipCount = 1;
        if(XR_FAILED(
               SDL_CreateGPUXRSwapchain(device, session, &info, format, &s.handle, &s.images)))
        {
            log::error("OpenXR: creating a swapchain failed: {}", SDL_GetError());
            s.handle = XR_NULL_HANDLE;
            return false;
        }
    }
    log::info("OpenXR: {}x{} per eye, format {}", width, height, static_cast<int>(format));
    return true;
}

bool Headset::start(SDL_GPUDevice* device)
{
    Impl& m = *impl_;
    m.device = device;
    if(!m.instance || !m.load())
    {
        return false;
    }
    XrInstanceProperties instanceProperties =
        make<XrInstanceProperties>(XR_TYPE_INSTANCE_PROPERTIES);
    if(XR_SUCCEEDED(m.getInstanceProperties(m.instance, &instanceProperties)))
    {
        log::info("OpenXR runtime: {} {}.{}.{}", instanceProperties.runtimeName,
                  XR_VERSION_MAJOR(instanceProperties.runtimeVersion),
                  XR_VERSION_MINOR(instanceProperties.runtimeVersion),
                  XR_VERSION_PATCH(instanceProperties.runtimeVersion));
    }
    XrSystemProperties systemProperties = make<XrSystemProperties>(XR_TYPE_SYSTEM_PROPERTIES);
    XrSystemHandTrackingPropertiesEXT fingers = make<XrSystemHandTrackingPropertiesEXT>(
        XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT);
    if(m.handTracking)
    {
        systemProperties.next = &fingers;
    }
    if(XR_SUCCEEDED(m.getSystemProperties(m.instance, m.system, &systemProperties)))
    {
        log::info("OpenXR headset: {}", systemProperties.systemName);
    }
    m.handTracking = m.handTracking && fingers.supportsHandTracking;

    XrSessionCreateInfo sessionInfo = make<XrSessionCreateInfo>(XR_TYPE_SESSION_CREATE_INFO);
    const XrResult created = SDL_CreateGPUXRSession(device, &sessionInfo, &m.session);
    if(XR_FAILED(created))
    {
        log::error("OpenXR: creating the session failed ({}): {}", static_cast<int>(created),
                   SDL_GetError());
        m.session = XR_NULL_HANDLE;
        return false;
    }
    XrReferenceSpaceCreateInfo spaceInfo =
        make<XrReferenceSpaceCreateInfo>(XR_TYPE_REFERENCE_SPACE_CREATE_INFO);
    spaceInfo.poseInReferenceSpace.orientation.w = 1.0f;
    spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    if(XR_FAILED(m.createReferenceSpace(m.session, &spaceInfo, &m.local)))
    {
        log::error("OpenXR: no local space");
        return false;
    }
    spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    if(XR_FAILED(m.createReferenceSpace(m.session, &spaceInfo, &m.view)))
    {
        log::error("OpenXR: no view space");
        return false;
    }
    // The floor, for how tall the wearer is (none: their height unknown).
    spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
    if(XR_FAILED(m.createReferenceSpace(m.session, &spaceInfo, &m.stage)))
    {
        m.stage = XR_NULL_HANDLE;
        log::info("OpenXR: no stage space; the wearer's height unknown");
    }
    if(!m.createSwapchains())
    {
        return false;
    }
    if(!m.createActions())
    {
        log::warn("OpenXR: no controller input");
    }
    m.createHandTrackers();
    m.ender = std::thread([&m] { m.endLoop(); });
    return true;
}

void Headset::Impl::endLoop()
{
    std::unique_lock lock(endMutex);
    while(true)
    {
        endChanged.wait(lock, [&] { return endPending || stopEnder; });
        if(!endPending)
        {
            return; // stopping, nothing left to end
        }
        lock.unlock();
        endFrame(session, &ending.info);
        lock.lock();
        endPending = false;
        endChanged.notify_all();
    }
}

void Headset::Impl::begin()
{
    if(begun)
    {
        return;
    }
    finishEnd();
    XrFrameBeginInfo beginInfo = make<XrFrameBeginInfo>(XR_TYPE_FRAME_BEGIN_INFO);
    beginFrame(session, &beginInfo); // a discarded frame before is no matter
    begun = true;
}

void Headset::poll()
{
    Impl& m = *impl_;
    if(!m.session)
    {
        return;
    }
    XrEventDataBuffer event = make<XrEventDataBuffer>(XR_TYPE_EVENT_DATA_BUFFER);
    while(m.pollEvent(m.instance, &event) == XR_SUCCESS)
    {
        if(event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
        {
            const auto& changed = reinterpret_cast<const XrEventDataSessionStateChanged&>(event);
            m.state = changed.state;
            log::info("OpenXR: session {}", stateName(m.state));
            switch(m.state)
            {
            case XR_SESSION_STATE_READY:
            {
                XrSessionBeginInfo begin = make<XrSessionBeginInfo>(XR_TYPE_SESSION_BEGIN_INFO);
                begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                m.running = XR_SUCCEEDED(m.beginSession(m.session, &begin));
                m.recenterPending = true;
                break;
            }
            case XR_SESSION_STATE_FOCUSED:
                // Put on (or back on): the origin where the head is now, not
                // where the headset lay before.
                m.recenterPending = true;
                break;
            case XR_SESSION_STATE_STOPPING:
                m.finishEnd();
                m.endSession(m.session);
                m.running = false;
                break;
            case XR_SESSION_STATE_EXITING:
            case XR_SESSION_STATE_LOSS_PENDING:
                m.running = false;
                m.ended = true;
                break;
            default:
                break;
            }
        }
        else if(event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
        {
            m.running = false;
            m.ended = true;
        }
        else if(event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING)
        {
            m.recenterPending = true; // the runtime recentered: so do we
        }
        else if(event.type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED)
        {
            m.logInteractionProfiles();
        }
        event = make<XrEventDataBuffer>(XR_TYPE_EVENT_DATA_BUFFER);
    }
}

bool Headset::running() const
{
    return impl_->running;
}

bool Headset::ended() const
{
    return impl_->ended;
}

void Headset::recenter()
{
    impl_->recenterPending = true;
}

void Headset::setLeash(float meters)
{
    impl_->leash = std::max(meters, 0.05f);
}

void Headset::moveOrigin(glm::vec2 by)
{
    // Turned from the poses' axes to the room's.
    Impl& m = *impl_;
    const float c = std::cos(m.originYaw);
    const float s = std::sin(m.originYaw);
    m.origin += glm::vec3(c * by.x - s * by.y, s * by.x + c * by.y, 0.0f);
}

void Headset::Impl::releaseImages()
{
    for(Swapchain& s : swapchains)
    {
        if(s.acquired)
        {
            XrSwapchainImageReleaseInfo release =
                make<XrSwapchainImageReleaseInfo>(XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO);
            releaseSwapchainImage(s.handle, &release);
            s.acquired = false;
        }
    }
}

std::optional<HeadsetFrame> Headset::beginFrame()
{
    Impl& m = *impl_;
    if(!m.running || m.waited)
    {
        return std::nullopt;
    }
    // (While the last frame may still be ending, on the other thread.)
    XrFrameWaitInfo waitInfo = make<XrFrameWaitInfo>(XR_TYPE_FRAME_WAIT_INFO);
    XrFrameState frameState = make<XrFrameState>(XR_TYPE_FRAME_STATE);
    if(XR_FAILED(m.waitFrame(m.session, &waitInfo, &frameState)))
    {
        return std::nullopt;
    }
    m.waited = true;
    m.begun = false;
    m.rendering = false;
    m.displayTime = frameState.predictedDisplayTime;

    HeadsetFrame frame;
    frame.width = m.width;
    frame.height = m.height;
    frame.format = m.format;
    if(!frameState.shouldRender)
    {
        return frame;
    }

    // Where the eyes and head will be when the frame is shown.
    XrViewLocateInfo locate = make<XrViewLocateInfo>(XR_TYPE_VIEW_LOCATE_INFO);
    locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    locate.displayTime = m.displayTime;
    locate.space = m.local;
    XrViewState viewState = make<XrViewState>(XR_TYPE_VIEW_STATE);
    uint32_t viewCount = 0;
    for(XrView& v : m.views)
    {
        v = make<XrView>(XR_TYPE_VIEW);
    }
    if(XR_FAILED(m.locateViews(m.session, &locate, &viewState, 2, &viewCount, m.views.data())) ||
       viewCount < 2 || !(viewState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT))
    {
        return frame;
    }
    XrSpaceLocation head = make<XrSpaceLocation>(XR_TYPE_SPACE_LOCATION);
    if(XR_FAILED(m.locateSpace(m.view, m.local, m.displayTime, &head)) ||
       !(head.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT))
    {
        return frame;
    }
    const glm::vec3 headPosition = toViewer(head.pose.position);
    const glm::quat headOrientation = toViewer(head.pose.orientation);
    if(m.recenterPending)
    {
        const glm::vec3 forward = headOrientation * glm::vec3(1.0f, 0.0f, 0.0f);
        m.origin = headPosition;
        m.originYaw = std::atan2(forward.y, forward.x);
        m.recenterPending = false;
    }
    // A leash: the head can lean so far from the origin; past that (walking
    // round the room), the origin follows it.
    {
        const glm::vec3 from = headPosition - m.origin;
        const float away = glm::length(glm::vec2(from));
        if(away > m.leash)
        {
            m.origin += glm::vec3(glm::vec2(from) * (1.0f - m.leash / away), 0.0f);
        }
    }
    frame.head = m.relative(headPosition, headOrientation);
    // The wearer's eye height: the highest the head has been (an
    // implausible height, as of a headset on a shelf, not counted).
    if(m.stage)
    {
        XrSpaceLocation above = make<XrSpaceLocation>(XR_TYPE_SPACE_LOCATION);
        if(XR_SUCCEEDED(m.locateSpace(m.view, m.stage, m.displayTime, &above)) &&
           (above.locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT))
        {
            const float height = toViewer(above.pose.position).z;
            if(height < kTallestEyes)
            {
                m.eyeHeight = std::max(m.eyeHeight, height);
                frame.eyeHeightNow = height;
            }
        }
        if(m.eyeHeight > 0.0f)
        {
            frame.eyeHeight = m.eyeHeight;
        }
    }
    for(size_t e = 0; e < 2; e++)
    {
        XrView& v = m.views[e];
        frame.eyes[e].pose = m.relative(toViewer(v.pose.position), toViewer(v.pose.orientation));
        // Wider by the overscan on every side (in tangents, as the image's
        // pixels are): what the view is drawn and handed back with, so the
        // runtime has more than the display shows when it reprojects a late
        // frame for a head that has turned.
        glm::vec4 t(std::tan(v.fov.angleLeft), std::tan(v.fov.angleRight),
                    std::tan(v.fov.angleDown), std::tan(v.fov.angleUp));
        const float across = (t.y - t.x) * m.overscan;
        const float up = (t.w - t.z) * m.overscan;
        t += glm::vec4(-across, across, -up, up);
        v.fov = {std::atan(t.x), std::atan(t.y), std::atan(t.w), std::atan(t.z)};
        frame.eyes[e].tangents = t;
    }

    m.readHands(frame);
    for(const HeadsetFrame::Hand& hand : frame.hands)
    {
        if(hand.tracked)
        {
            const float away = glm::length(hand.grip.position - frame.head.position);
            if(away < kLongestReach)
            {
                m.reach = std::max(m.reach, away);
            }
        }
    }
    if(m.reach > 0.0f)
    {
        frame.reach = m.reach;
    }
    frame.render = true;
    return frame;
}

bool Headset::Impl::createActions()
{
    XrActionSetCreateInfo setInfo = make<XrActionSetCreateInfo>(XR_TYPE_ACTION_SET_CREATE_INFO);
    std::snprintf(setInfo.actionSetName, sizeof(setInfo.actionSetName), "viewer");
    std::snprintf(setInfo.localizedActionSetName, sizeof(setInfo.localizedActionSetName), "%s",
                  branding::kName);
    if(XR_FAILED(createActionSet(instance, &setInfo, &actions)))
    {
        return false;
    }
    auto path = [&](const char* text)
    {
        XrPath p = XR_NULL_PATH;
        stringToPath(instance, text, &p);
        return p;
    };
    handPaths = {path("/user/hand/left"), path("/user/hand/right")};
    bool ok = true;
    auto action = [&](XrAction& out, const char* name, const char* label, XrActionType type)
    {
        XrActionCreateInfo info = make<XrActionCreateInfo>(XR_TYPE_ACTION_CREATE_INFO);
        std::snprintf(info.actionName, sizeof(info.actionName), "%s", name);
        std::snprintf(info.localizedActionName, sizeof(info.localizedActionName), "%s", label);
        info.actionType = type;
        info.countSubactionPaths = 2;
        info.subactionPaths = handPaths.data();
        ok = ok && XR_SUCCEEDED(createAction(actions, &info, &out));
    };
    action(gripPose, "grip_pose", "Hand", XR_ACTION_TYPE_POSE_INPUT);
    action(aimPose, "aim_pose", "Pointer", XR_ACTION_TYPE_POSE_INPUT);
    action(trigger, "trigger", "Touch", XR_ACTION_TYPE_FLOAT_INPUT);
    action(squeeze, "squeeze", "Grab", XR_ACTION_TYPE_FLOAT_INPUT);
    action(stick, "stick", "Move and turn", XR_ACTION_TYPE_VECTOR2F_INPUT);
    action(stickClick, "stick_click", "Stick click", XR_ACTION_TYPE_BOOLEAN_INPUT);
    action(primary, "primary", "Primary button", XR_ACTION_TYPE_BOOLEAN_INPUT);
    action(secondary, "secondary", "Secondary button", XR_ACTION_TYPE_BOOLEAN_INPUT);
    if(!ok)
    {
        return false;
    }

    // Suggested bindings for the controllers people have; the runtime maps
    // others to one of these.
    struct Binding
    {
        XrAction action;
        const char* path; // after /user/hand/{left,right}/input/
    };
    auto suggest = [&](const char* profile, std::initializer_list<Binding> both,
                       std::initializer_list<Binding> leftOnly = {},
                       std::initializer_list<Binding> rightOnly = {})
    {
        std::vector<XrActionSuggestedBinding> list;
        auto add = [&](const char* hand, const Binding& b)
        {
            char text[256];
            std::snprintf(text, sizeof(text), "/user/hand/%s/input/%s", hand, b.path);
            list.push_back({b.action, path(text)});
        };
        for(const Binding& b : both)
        {
            add("left", b);
            add("right", b);
        }
        for(const Binding& b : leftOnly)
        {
            add("left", b);
        }
        for(const Binding& b : rightOnly)
        {
            add("right", b);
        }
        XrInteractionProfileSuggestedBinding suggested = make<XrInteractionProfileSuggestedBinding>(
            XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING);
        suggested.interactionProfile = path(profile);
        suggested.countSuggestedBindings = static_cast<uint32_t>(list.size());
        suggested.suggestedBindings = list.data();
        if(XR_FAILED(suggestBindings(instance, &suggested)))
        {
            log::warn("OpenXR: bindings for {} refused", profile);
        }
    };
    suggest("/interaction_profiles/valve/index_controller", {{gripPose, "grip/pose"},
                                                             {aimPose, "aim/pose"},
                                                             {trigger, "trigger/value"},
                                                             {squeeze, "squeeze/value"},
                                                             {stick, "thumbstick"},
                                                             {stickClick, "thumbstick/click"},
                                                             {primary, "a/click"},
                                                             {secondary, "b/click"}});
    suggest("/interaction_profiles/htc/vive_controller", {{gripPose, "grip/pose"},
                                                          {aimPose, "aim/pose"},
                                                          {trigger, "trigger/value"},
                                                          {squeeze, "squeeze/click"},
                                                          {stick, "trackpad"},
                                                          {stickClick, "trackpad/click"},
                                                          {secondary, "menu/click"}});
    suggest("/interaction_profiles/oculus/touch_controller",
            {{gripPose, "grip/pose"},
             {aimPose, "aim/pose"},
             {trigger, "trigger/value"},
             {squeeze, "squeeze/value"},
             {stick, "thumbstick"},
             {stickClick, "thumbstick/click"}},
            {{primary, "x/click"}, {secondary, "y/click"}},
            {{primary, "a/click"}, {secondary, "b/click"}});
    suggest("/interaction_profiles/khr/simple_controller", {{gripPose, "grip/pose"},
                                                            {aimPose, "aim/pose"},
                                                            {trigger, "select/click"},
                                                            {secondary, "menu/click"}});

    XrSessionActionSetsAttachInfo attach =
        make<XrSessionActionSetsAttachInfo>(XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO);
    attach.countActionSets = 1;
    attach.actionSets = &actions;
    if(XR_FAILED(attachActionSets(session, &attach)))
    {
        return false;
    }
    for(size_t h = 0; h < 2; h++)
    {
        XrActionSpaceCreateInfo info =
            make<XrActionSpaceCreateInfo>(XR_TYPE_ACTION_SPACE_CREATE_INFO);
        info.subactionPath = handPaths[h];
        info.poseInActionSpace.orientation.w = 1.0f;
        info.action = gripPose;
        createActionSpace(session, &info, &gripSpaces[h]);
        info.action = aimPose;
        createActionSpace(session, &info, &aimSpaces[h]);
    }
    return true;
}

std::string Headset::Impl::pathName(XrPath path) const
{
    if(path == XR_NULL_PATH)
    {
        return "(none)";
    }
    char text[XR_MAX_PATH_LENGTH] = {};
    uint32_t length = 0;
    if(XR_FAILED(pathToString(instance, path, sizeof(text), &length, text)))
    {
        return "(unknown)";
    }
    return text;
}

void Headset::Impl::logInteractionProfiles()
{
    if(!actions)
    {
        return;
    }
    static constexpr const char* kHands[2] = {"left", "right"};
    for(size_t h = 0; h < 2; h++)
    {
        XrInteractionProfileState profile =
            make<XrInteractionProfileState>(XR_TYPE_INTERACTION_PROFILE_STATE);
        std::string name;
        if(XR_SUCCEEDED(getCurrentInteractionProfile(session, handPaths[h], &profile)))
        {
            log::info("OpenXR: {} hand controller profile {}", kHands[h],
                      pathName(profile.interactionProfile));
            if(profile.interactionProfile != XR_NULL_PATH)
            {
                name = pathName(profile.interactionProfile);
            }
        }
        if(name != profiles[h])
        {
            profiles[h] = std::move(name);
            profilesChanged++;
        }
    }
}

std::vector<uint8_t> Headset::Impl::msftModel(size_t hand)
{
    XrControllerModelKeyStateMSFT key =
        make<XrControllerModelKeyStateMSFT>(XR_TYPE_CONTROLLER_MODEL_KEY_STATE_MSFT);
    if(XR_FAILED(getControllerModelKey(session, handPaths[hand], &key)) ||
       key.modelKey == XR_NULL_CONTROLLER_MODEL_KEY_MSFT)
    {
        return {};
    }
    uint32_t size = 0;
    if(XR_FAILED(loadControllerModel(session, key.modelKey, 0, &size, nullptr)) || size == 0)
    {
        return {};
    }
    std::vector<uint8_t> file(size);
    if(XR_FAILED(loadControllerModel(session, key.modelKey, size, &size, file.data())))
    {
        return {};
    }
    file.resize(size);
    return file;
}

std::vector<uint8_t> Headset::Impl::fbModel(size_t hand)
{
    if(!renderModelPathsListed)
    {
        // Listed once before any's properties are asked (as it requires).
        uint32_t count = 0;
        if(XR_FAILED(enumerateRenderModelPaths(session, 0, &count, nullptr)))
        {
            return {};
        }
        std::vector<XrRenderModelPathInfoFB> paths(
            count, make<XrRenderModelPathInfoFB>(XR_TYPE_RENDER_MODEL_PATH_INFO_FB));
        if(count > 0 && XR_FAILED(enumerateRenderModelPaths(session, count, &count, paths.data())))
        {
            return {};
        }
        renderModelPathsListed = true;
    }
    XrPath path = XR_NULL_PATH;
    if(XR_FAILED(stringToPath(
           instance, hand == 0 ? "/model_fb/controller/left" : "/model_fb/controller/right",
           &path)))
    {
        return {};
    }
    XrRenderModelCapabilitiesRequestFB wants =
        make<XrRenderModelCapabilitiesRequestFB>(XR_TYPE_RENDER_MODEL_CAPABILITIES_REQUEST_FB);
    wants.flags = XR_RENDER_MODEL_SUPPORTS_GLTF_2_0_SUBSET_2_BIT_FB;
    XrRenderModelPropertiesFB properties =
        make<XrRenderModelPropertiesFB>(XR_TYPE_RENDER_MODEL_PROPERTIES_FB);
    properties.next = &wants;
    if(getRenderModelProperties(session, path, &properties) != XR_SUCCESS ||
       properties.modelKey == XR_NULL_RENDER_MODEL_KEY_FB)
    {
        return {}; // (XR_RENDER_MODEL_UNAVAILABLE_FB: not yet)
    }
    XrRenderModelLoadInfoFB load = make<XrRenderModelLoadInfoFB>(XR_TYPE_RENDER_MODEL_LOAD_INFO_FB);
    load.modelKey = properties.modelKey;
    XrRenderModelBufferFB buffer = make<XrRenderModelBufferFB>(XR_TYPE_RENDER_MODEL_BUFFER_FB);
    if(XR_FAILED(loadRenderModel(session, &load, &buffer)) || buffer.bufferCountOutput == 0)
    {
        return {};
    }
    std::vector<uint8_t> file(buffer.bufferCountOutput);
    buffer.bufferCapacityInput = static_cast<uint32_t>(file.size());
    buffer.buffer = file.data();
    if(XR_FAILED(loadRenderModel(session, &load, &buffer)))
    {
        return {};
    }
    file.resize(buffer.bufferCountOutput);
    return file;
}

std::string Headset::controllerProfile(int hand) const
{
    return hand == 0 || hand == 1 ? impl_->profiles[static_cast<size_t>(hand)] : std::string();
}

uint64_t Headset::controllersChanged() const
{
    return impl_->profilesChanged;
}

bool Headset::givesControllerModels() const
{
    return impl_->msftControllerModel || impl_->fbRenderModel;
}

std::vector<uint8_t> Headset::controllerModel(int hand)
{
    Impl& m = *impl_;
    if(!m.session || (hand != 0 && hand != 1))
    {
        return {};
    }
    const size_t h = static_cast<size_t>(hand);
    return m.msftControllerModel ? m.msftModel(h)
           : m.fbRenderModel     ? m.fbModel(h)
                                 : std::vector<uint8_t>();
}

void Headset::Impl::readHands(HeadsetFrame& frame)
{
    if(!actions)
    {
        return;
    }
    XrActiveActionSet active{actions, XR_NULL_PATH};
    XrActionsSyncInfo sync = make<XrActionsSyncInfo>(XR_TYPE_ACTIONS_SYNC_INFO);
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    if(syncActions(session, &sync) != XR_SUCCESS)
    {
        return; // not focused: no input
    }
    for(size_t h = 0; h < 2; h++)
    {
        HeadsetFrame::Hand& hand = frame.hands[h];
        XrActionStateGetInfo get = make<XrActionStateGetInfo>(XR_TYPE_ACTION_STATE_GET_INFO);
        get.subactionPath = handPaths[h];
        auto value = [&](XrAction a)
        {
            get.action = a;
            XrActionStateFloat got = make<XrActionStateFloat>(XR_TYPE_ACTION_STATE_FLOAT);
            return XR_SUCCEEDED(getFloat(session, &get, &got)) && got.isActive ? got.currentState
                                                                               : 0.0f;
        };
        auto pressed = [&](XrAction a)
        {
            get.action = a;
            XrActionStateBoolean got = make<XrActionStateBoolean>(XR_TYPE_ACTION_STATE_BOOLEAN);
            return XR_SUCCEEDED(getBoolean(session, &get, &got)) && got.isActive &&
                   got.currentState;
        };
        hand.trigger = value(trigger);
        hand.squeeze = value(squeeze);
        get.action = stick;
        XrActionStateVector2f stickState =
            make<XrActionStateVector2f>(XR_TYPE_ACTION_STATE_VECTOR2F);
        if(XR_SUCCEEDED(getVector2(session, &get, &stickState)) && stickState.isActive)
        {
            hand.stick = glm::vec2(stickState.currentState.x, stickState.currentState.y);
        }
        hand.stickClick = pressed(stickClick);
        hand.primary = pressed(primary);
        hand.secondary = pressed(secondary);

        auto locate = [&](XrSpace space, Pose& out)
        {
            XrSpaceLocation where = make<XrSpaceLocation>(XR_TYPE_SPACE_LOCATION);
            constexpr XrSpaceLocationFlags kValid =
                XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
            if(!space || XR_FAILED(locateSpace(space, local, displayTime, &where)) ||
               (where.locationFlags & kValid) != kValid)
            {
                return false;
            }
            out = relative(toViewer(where.pose.position), toViewer(where.pose.orientation));
            return true;
        };
        hand.tracked = locate(gripSpaces[h], hand.grip);
        const bool aimTracked = locate(aimSpaces[h], hand.aim);
        if(!aimTracked)
        {
            hand.aim = hand.grip;
        }

        // A sample of the poses each time the trigger is pulled: the grip's
        // and aim's axes in our frame (+X forward, +Y left, +Z up, turned to
        // where the viewer was recentered), to compare runtimes.
        const bool held = hand.trigger > 0.9f || (triggerHeld[h] && hand.trigger > 0.5f);
        if(held && !triggerHeld[h] && hand.tracked)
        {
            auto describe = [](const Pose& p)
            {
                const glm::vec3 x = p.orientation * glm::vec3(1, 0, 0);
                const glm::vec3 y = p.orientation * glm::vec3(0, 1, 0);
                const glm::vec3 z = p.orientation * glm::vec3(0, 0, 1);
                char text[256];
                std::snprintf(text, sizeof(text),
                              "pos (%.3f %.3f %.3f) X (%.2f %.2f %.2f) Y (%.2f %.2f %.2f) "
                              "Z (%.2f %.2f %.2f) quat wxyz (%.3f %.3f %.3f %.3f)",
                              p.position.x, p.position.y, p.position.z, x.x, x.y, x.z, y.x,
                              y.y, y.z, z.x, z.y, z.z, p.orientation.w, p.orientation.x,
                              p.orientation.y, p.orientation.z);
                return std::string(text);
            };
            const char* name = h == 0 ? "left" : "right";
            log::info("OpenXR: {} grip {}", name, describe(hand.grip));
            log::info("OpenXR: {} aim {}{}; grip squeezed {:.2f}", name, describe(hand.aim),
                      aimTracked ? "" : " (untracked: the grip's)", hand.squeeze);
        }
        triggerHeld[h] = held;
        readFingers(h, hand);
    }
}

void Headset::Impl::createHandTrackers()
{
    if(!handTracking)
    {
        return;
    }
    for(size_t h = 0; h < 2; h++)
    {
        XrHandTrackerCreateInfoEXT info =
            make<XrHandTrackerCreateInfoEXT>(XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT);
        info.hand = h == 0 ? XR_HAND_LEFT_EXT : XR_HAND_RIGHT_EXT;
        info.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
        // Of the hands themselves or of the controllers in them.
        std::array<XrHandTrackingDataSourceEXT, 2> sources{
            XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT,
            XR_HAND_TRACKING_DATA_SOURCE_CONTROLLER_EXT};
        XrHandTrackingDataSourceInfoEXT from =
            make<XrHandTrackingDataSourceInfoEXT>(XR_TYPE_HAND_TRACKING_DATA_SOURCE_INFO_EXT);
        from.requestedDataSourceCount = static_cast<uint32_t>(sources.size());
        from.requestedDataSources = sources.data();
        if(handTrackingSource)
        {
            info.next = &from;
        }
        if(XR_FAILED(createHandTracker(session, &info, &handTrackers[h])))
        {
            handTrackers[h] = XR_NULL_HANDLE;
            log::warn("OpenXR: no finger tracking of the {} hand", h == 0 ? "left" : "right");
        }
    }
}

void Headset::Impl::readFingers(size_t h, HeadsetFrame::Hand& hand)
{
    hand.fingers.reset();
    if(handTrackers[h])
    {
        std::array<XrHandJointLocationEXT, XR_HAND_JOINT_COUNT_EXT> joints{};
        XrHandJointLocationsEXT locations =
            make<XrHandJointLocationsEXT>(XR_TYPE_HAND_JOINT_LOCATIONS_EXT);
        locations.jointCount = static_cast<uint32_t>(joints.size());
        locations.jointLocations = joints.data();
        XrHandTrackingDataSourceStateEXT source =
            make<XrHandTrackingDataSourceStateEXT>(XR_TYPE_HAND_TRACKING_DATA_SOURCE_STATE_EXT);
        if(handTrackingSource)
        {
            locations.next = &source;
        }
        XrHandJointsLocateInfoEXT locate =
            make<XrHandJointsLocateInfoEXT>(XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT);
        locate.baseSpace = local;
        locate.time = displayTime;
        // As the fingers would be with nothing in the hand (the avatar's
        // holds no controller): a fist closes all the way.
        XrHandJointsMotionRangeInfoEXT range =
            make<XrHandJointsMotionRangeInfoEXT>(XR_TYPE_HAND_JOINTS_MOTION_RANGE_INFO_EXT);
        range.handJointsMotionRange = XR_HAND_JOINTS_MOTION_RANGE_UNOBSTRUCTED_EXT;
        if(handMotionRange)
        {
            locate.next = &range;
        }
        // Controllers that don't feel the fingers: what the runtime makes up
        // for them isn't tracking.
        const bool guessed = profiles[h] == "/interaction_profiles/htc/vive_controller" ||
                             profiles[h] == "/interaction_profiles/khr/simple_controller";
        if(XR_SUCCEEDED(locateHandJoints(handTrackers[h], &locate, &locations)) &&
           locations.isActive)
        {
            const bool seen = handTrackingSource && source.isActive &&
                              source.dataSource == XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT;
            const auto turned = [&](size_t joint)
            { return glm::normalize(toViewer(joints[joint].pose.orientation)); };
            const auto valid = [&](size_t joint)
            {
                return (joints[joint].locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) != 0;
            };
            // Each finger's first bone beyond the palm (a joint's turned as
            // the bone beyond it is).
            constexpr std::array<size_t, 5> kFirst{
                XR_HAND_JOINT_THUMB_METACARPAL_EXT, XR_HAND_JOINT_INDEX_PROXIMAL_EXT,
                XR_HAND_JOINT_MIDDLE_PROXIMAL_EXT, XR_HAND_JOINT_RING_PROXIMAL_EXT,
                XR_HAND_JOINT_LITTLE_PROXIMAL_EXT};
            bool all = (seen || !guessed) && valid(XR_HAND_JOINT_PALM_EXT);
            for(size_t f = 0; f < kFirst.size() && all; f++)
            {
                all = valid(kFirst[f]) && valid(kFirst[f] + 1) && valid(kFirst[f] + 2);
            }
            if(all)
            {
                const glm::quat fromPalm = glm::inverse(turned(XR_HAND_JOINT_PALM_EXT));
                auto& fingers = hand.fingers.emplace();
                for(size_t f = 0; f < kFirst.size(); f++)
                {
                    for(size_t b = 0; b < 3; b++)
                    {
                        fingers[f][b] = fromPalm * turned(kFirst[f] + b);
                    }
                }
            }
        }
    }
    if(hand.fingers.has_value() != fingersTracked[h])
    {
        fingersTracked[h] = hand.fingers.has_value();
        log::info("OpenXR: {} fingers {}", h == 0 ? "left" : "right",
                  fingersTracked[h] ? "tracked" : "not tracked");
    }
}

bool Headset::acquireImages(HeadsetFrame& frame)
{
    Impl& m = *impl_;
    if(!m.waited || !frame.render)
    {
        frame.render = false;
        return false;
    }
    m.begin();
    for(size_t e = 0; e < 2; e++)
    {
        Impl::Swapchain& s = m.swapchains[e];
        XrSwapchainImageAcquireInfo acquire =
            make<XrSwapchainImageAcquireInfo>(XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO);
        uint32_t index = 0;
        XrSwapchainImageWaitInfo wait =
            make<XrSwapchainImageWaitInfo>(XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO);
        wait.timeout = XR_INFINITE_DURATION;
        if(XR_FAILED(m.acquireSwapchainImage(s.handle, &acquire, &index)))
        {
            m.releaseImages();
            frame.render = false;
            return false;
        }
        s.acquired = true;
        if(XR_FAILED(m.waitSwapchainImage(s.handle, &wait)))
        {
            m.releaseImages();
            frame.render = false;
            return false;
        }
        frame.targets[e] = s.images[index];
    }
    m.rendering = true;
    return true;
}

void Headset::endFrame()
{
    Impl& m = *impl_;
    if(!m.waited)
    {
        return;
    }
    m.begin(); // a frame not drawn is still begun and ended
    m.releaseImages();
    Impl::Ending& e = m.ending; // the thread is done with the last one (begin)
    e.info = make<XrFrameEndInfo>(XR_TYPE_FRAME_END_INFO);
    e.info.displayTime = m.displayTime;
    e.info.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    if(m.rendering)
    {
        for(size_t v = 0; v < 2; v++)
        {
            e.views[v] =
                make<XrCompositionLayerProjectionView>(XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW);
            e.views[v].pose = m.views[v].pose;
            e.views[v].fov = m.views[v].fov;
            e.views[v].subImage.swapchain = m.swapchains[v].handle;
            e.views[v].subImage.imageRect.extent = {static_cast<int32_t>(m.width),
                                                    static_cast<int32_t>(m.height)};
        }
        e.layer = make<XrCompositionLayerProjection>(XR_TYPE_COMPOSITION_LAYER_PROJECTION);
        e.layer.space = m.local;
        e.layer.viewCount = 2;
        e.layer.views = e.views.data();
        e.layers[0] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&e.layer);
        e.info.layerCount = 1;
        e.info.layers = e.layers;
    }
    {
        std::lock_guard lock(m.endMutex);
        m.endPending = true;
    }
    m.endChanged.notify_all();
    m.waited = false;
    m.begun = false;
    m.rendering = false;
}

} // namespace viewer::xr
