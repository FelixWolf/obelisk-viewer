// The snapshot camera in the app: its page (on the camera in VR, over the
// window on the desktop), where it is each frame (held, grabbed by its
// title, on the avatar or head, in the world), its view drawn into the
// scene when it's due, and its photos saved or uploaded.

#include "App.hpp"
#include "PanelGeometry.hpp"
#include "ViewerSettings.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/core/Log.hpp"
#include "viewer/image/Png.hpp"

#include <SDL3/SDL.h>

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace viewer
{

namespace
{

// A photo's pixels not back this long after it's drawn: it's lost.
constexpr double kDevelopSeconds = 5.0;
// On the desktop, its page isn't drawn nearer our eyes than this (put
// out where the view was, it'd fill it).
constexpr float kNearestPage = 0.5f;
// The camera this far from us is lost: it's brought back.
constexpr float kLostMeters = 1000.0f;
// The inventory's photo album (a folder type, llfoldertype.h).
constexpr int kSnapshotFolder = 15;

double nowSeconds()
{
    return static_cast<double>(SDL_GetTicksNS()) * 1e-9;
}

// A camera's turn from where it looks and its up.
glm::quat lookRotation(const glm::vec3& forward, const glm::vec3& up)
{
    const glm::vec3 f = glm::normalize(forward);
    glm::vec3 left = glm::cross(up, f);
    if(glm::length(left) < 1e-4f)
    {
        left = glm::cross(glm::vec3(0.0f, 0.0f, 1.0f), f);
        if(glm::length(left) < 1e-4f)
        {
            left = glm::vec3(0.0f, 1.0f, 0.0f);
        }
    }
    left = glm::normalize(left);
    const glm::vec3 u = glm::cross(f, left);
    return glm::quat_cast(glm::mat3(f, left, u));
}

// The local date and time now, for names: "2026-12-04" and "10-31-05"
// (or "10:31", `clock`).
struct Stamp
{
    std::string date;
    std::string time;
    std::string clock;
};
Stamp stampNow()
{
    SDL_Time ticks = 0;
    SDL_DateTime t{};
    if(!SDL_GetCurrentTime(&ticks) || !SDL_TimeToDateTime(ticks, &t, true))
    {
        return {"photo", "0", "0"};
    }
    return {std::format("{:04}-{:02}-{:02}", t.year, t.month, t.day),
            std::format("{:02}-{:02}-{:02}", t.hour, t.minute, t.second),
            std::format("{:02}:{:02}", t.hour, t.minute)};
}

} // namespace

void App::setUpCamera()
{
    if(!gui_)
    {
        return;
    }
    // camera://live: its view as last drawn; camera://photo: the photo.
    gui_->addImageScheme("camera",
                         [this](std::string_view rest) -> std::optional<gui::SchemeImage>
                         {
                             const bool photo = rest == "photo";
                             if(!photo && rest != "live")
                             {
                                 return std::nullopt;
                             }
                             gui::SchemeImage image;
                             image.size = glm::ivec2(16, 9);
                             image.image = [this, photo]
                             {
                                 gui::ExternalImage e;
                                 e.texture =
                                     photo ? renderer_->photoImage() : renderer_->snapshotImage();
                                 e.premultiplied = true; // opaque
                                 return e;
                             };
                             return image;
                         });
    cameraPage_ = CameraPage::create(*gui_);
    if(!cameraPage_)
    {
        log::warn("the camera page couldn't be made: no snapshot camera");
        return;
    }
    controls_.setCameraPage(
        pageOf(cameraPage_->surface(), CameraPage::kSize, CameraPage::kMetersPerPixel));
    if(http_ && jobs_)
    {
        photoUpload_ = std::make_unique<PhotoUpload>(*http_, *jobs_);
    }
}

void App::toggleCamera()
{
    if(!cameraPage_)
    {
        return;
    }
    if(snapshot_.isOpen() || cameraOpening_)
    {
        cameraOpening_ = false;
        if(sounds_)
        {
            sounds_->ui(SoundManager::UiSound::WindowClose);
        }
        snapshot_.close();
        controls_.showCamera(std::nullopt);
        controls_.setCameraGrips({});
        cameraDrag_.reset();
        return;
    }
    // Out in placeCamera, where the hands are known this frame.
    cameraOpening_ = true;
    if(sounds_)
    {
        sounds_->ui(SoundManager::UiSound::WindowOpen);
    }
}

SnapshotCamera::Anchors App::cameraAnchors(const render::Scene& scene) const
{
    SnapshotCamera::Anchors a;
    if(originHandle_)
    {
        a.origin = glm::dvec3(static_cast<double>(*originHandle_ >> 32),
                              static_cast<double>(*originHandle_ & 0xFFFFFFFFu), 0.0);
    }
    const render::Camera& view = scene.camera;
    a.head.position = view.position;
    a.head.rotation = lookRotation(view.target - view.position, view.up);
    // Our avatar: where it stands, turned as it is (level).
    a.avatar.position = view.position;
    a.avatar.rotation = glm::angleAxis(agent_.yaw(), glm::vec3(0.0f, 0.0f, 1.0f));
    if(world_ && avatars_ && agentKey_ && originHandle_)
    {
        if(const world::Object* me = world_->object(agentKey_->region, agentKey_->localId);
           me && avatars_->placed(*me, *world_, *originHandle_))
        {
            a.avatar.position = glm::vec3(avatars_->rootFrame(*me, *world_, *originHandle_)[3]);
        }
    }
    // What's dragging it: a controller, or the mouse's ray.
    const bool headset = vr_.placed && headsetFrame_ && headsetFrame_->render;
    if(cameraDrag_)
    {
        a.hand = headset ? vrHandPoses_[static_cast<size_t>(*cameraDrag_)] : mousePose_;
    }
    return a;
}

void App::updateCameraGrab()
{
    if(!snapshot_.isOpen())
    {
        cameraDrag_.reset();
        return;
    }
    // The shutter under its back pressed (a selfie).
    if(controls_.takeGripPress(kCameraShutterGrip))
    {
        snapshot_.shutter(nowSeconds(),
                          SnapshotCamera::timerFrom(settings_->get(setting::kCameraTimer)));
    }
    auto press = controls_.takeGripPress(kCameraGrip);
    if(!press)
    {
        press = controls_.takeGripPress(kCameraBackGrip);
    }
    if(press && !cameraDrag_)
    {
        cameraDrag_ = press->pointer;
        const SnapshotCamera::Anchors anchors = cameraAnchors(scene_);
        if(anchors.hand)
        {
            snapshot_.grab(*anchors.hand, anchors);
        }
        else
        {
            cameraDrag_.reset();
        }
    }
    if(cameraDrag_ && !controls_.holdsGrip(*cameraDrag_))
    {
        const SnapshotCamera::Anchors anchors = cameraAnchors(scene_);
        snapshot_.letGo(anchors);
        cameraDrag_.reset();
    }
}

void App::placeCamera(render::Scene& scene)
{
    scene.snapshot.reset();
    scene.snapshotFrustum.reset();
    cameraPanels_.clear();
    // Taken out, or put somewhere else, now the hands are known.
    if(cameraOpening_ && cameraPage_)
    {
        cameraOpening_ = false;
        const SnapshotCamera::Anchors anchors = cameraAnchors(scene);
        if(const auto placement =
               SnapshotCamera::placementFrom(settings_->get(setting::kCameraPlacement)))
        {
            snapshot_.setPlacement(*placement, anchors);
        }
        snapshot_.open(anchors);
        if(selfieAtStart_)
        {
            // Turned round, to look at us.
            SnapshotCamera::Pose turned = snapshot_.pose(anchors);
            turned.rotation =
                glm::angleAxis(glm::pi<float>(), glm::vec3(0.0f, 0.0f, 1.0f)) * turned.rotation;
            snapshot_.place(turned, anchors);
        }
        log::info("camera: out ({})", SnapshotCamera::placementKey(snapshot_.placement()));
    }
    if(cameraPlacing_ && snapshot_.isOpen())
    {
        snapshot_.setPlacement(*cameraPlacing_, cameraAnchors(scene));
    }
    cameraPlacing_.reset();
    if(!snapshot_.isOpen() || !cameraPage_)
    {
        controls_.showCamera(std::nullopt);
        controls_.setCameraGrips({});
        return;
    }
    const SnapshotCamera::Anchors anchors = cameraAnchors(scene);
    // Left far behind (a teleport elsewhere, or put out before the
    // world's origin was known): back in front of us.
    if(glm::distance(snapshot_.pose(anchors).position, anchors.head.position) > kLostMeters)
    {
        snapshot_.open(anchors);
    }
    SnapshotCamera::Pose pose = snapshot_.pose(anchors);
    // RLV's camera limits hold for it too: no further from our avatar
    // than the most distance, its field of view within theirs (the
    // view's own limits are kept on the desktop only).
    std::optional<float> leastFov;
    std::optional<float> mostFov;
    if(rlv_)
    {
        const rlv::CameraLimits limits = rlv_->camera();
        const glm::vec3 offset = pose.position - anchors.avatar.position;
        const float distance = glm::length(offset);
        if(limits.maxDistance && distance > std::max(*limits.maxDistance, 0.0f) && distance > 0.0f)
        {
            pose.position =
                anchors.avatar.position + offset * (std::max(*limits.maxDistance, 0.0f) / distance);
        }
        leastFov = limits.minFov;
        mostFov = limits.maxFov;
    }
    const bool headset = vr_.placed && headsetFrame_ && headsetFrame_->render;

    // Its page: its screen, facing back from its lens, in VR; on the
    // desktop, where it stands in the world (held, it's our view).
    auto frameOf = [](const SnapshotCamera::Pose& p)
    {
        const glm::vec3 f = p.forward();
        const glm::vec3 u = p.up();
        glm::mat4 m(1.0f);
        m[0] = glm::vec4(glm::normalize(glm::cross(f, u)), 0.0f);
        m[1] = glm::vec4(u, 0.0f);
        m[2] = glm::vec4(-f, 0.0f);
        m[3] = glm::vec4(p.position, 1.0f);
        return m;
    };
    const glm::vec3 forward = pose.forward();
    const glm::vec3 up = pose.up();
    const SnapshotCamera::Pose& pagePose = pose;
    const glm::mat4 frame = frameOf(pagePose);
    const glm::vec2 size(CameraPage::kSize);
    // In VR, its page is on it, always. On the desktop: none near our
    // eyes (put at our view: walk away to see it); where the mouse points
    // at pages (first person, the lobby) one to press and drag, as in VR;
    // else just seen.
    const bool seen =
        headset || glm::distance(pagePose.position, scene.camera.position) > kNearestPage;
    const bool pointable = headset || camera_.firstPerson() || lobby_;
    // Seen from its lens's side (a selfie): its back, its view live on it
    // (to frame by) and a shutter under that; all of it grabbed to move it.
    const bool behind =
        glm::dot(scene.camera.position - pagePose.position, pagePose.forward()) > 0.0f;
    const float mpp = CameraPage::kMetersPerPixel;
    std::vector<VrControls::Grip> grips;
    if(seen && !behind && pointable)
    {
        controls_.showCamera(frame);
        // Its title and viewfinder, to grab it by (its keys below stay keys).
        glm::mat4 strip = frame;
        strip[3] +=
            glm::vec4(pagePose.up() * (0.5f * size.y - 0.5f * CameraPage::kGripHeight) * mpp, 0.0f);
        grips.push_back(
            {kCameraGrip, strip, glm::vec2(size.x, CameraPage::kGripHeight), mpp, glm::vec2(8.0f)});
    }
    else
    {
        controls_.showCamera(std::nullopt);
    }
    if(seen && !behind && !pointable)
    {
        render::Panel body;
        body.frame = frame;
        body.size = size;
        body.metersPerPixel = mpp;
        body.image = cameraPage_->surface().texture();
        cameraPanels_.push_back(std::move(body)); // over the controls' pages (updateControls)
    }
    if(seen && behind)
    {
        // Facing out of the lens, not mirrored: as the photo will be.
        glm::mat4 back = frame;
        back[0] = -frame[0];
        back[2] = -frame[2];
        const bool tall = settings_->get(setting::kCameraOrientation) == "portrait";
        const float shape = tall ? 9.0f / 16.0f : 16.0f / 9.0f;
        constexpr float kGap = 12.0f;
        constexpr float kButton = 96.0f;
        glm::vec2 view(size.x, size.x / shape);
        if(view.y > size.y - kGap - kButton)
        {
            view = glm::vec2((size.y - kGap - kButton) * shape, size.y - kGap - kButton);
        }
        const float total = view.y + kGap + kButton;
        const glm::vec3 upward = pagePose.up();
        // The view (its middle above the page's by half the rest).
        render::Panel live;
        live.frame = back;
        live.frame[3] += glm::vec4(upward * (0.5f * (total - view.y)) * mpp, 0.0f);
        live.size = view;
        live.metersPerPixel = mpp;
        live.image = renderer_->snapshotImage();
        if(!live.image)
        {
            live.boxes.push_back({glm::vec2(0.0f), view, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f), 0.0f});
        }
        // Its edge, and a lens's red light in its corner.
        constexpr float kEdge = 6.0f;
        live.boxes.push_back({glm::vec2(-kEdge), glm::vec2(view.x + 2.0f * kEdge, kEdge),
                              glm::vec4(0.16f, 0.17f, 0.2f, 1.0f), 0.0f});
        live.boxes.push_back({glm::vec2(-kEdge, view.y), glm::vec2(view.x + 2.0f * kEdge, kEdge),
                              glm::vec4(0.16f, 0.17f, 0.2f, 1.0f), 0.0f});
        live.boxes.push_back({glm::vec2(-kEdge, 0.0f), glm::vec2(kEdge, view.y),
                              glm::vec4(0.16f, 0.17f, 0.2f, 1.0f), 0.0f});
        live.boxes.push_back({glm::vec2(view.x, 0.0f), glm::vec2(kEdge, view.y),
                              glm::vec4(0.16f, 0.17f, 0.2f, 1.0f), 0.0f});
        live.wedges.push_back({glm::vec2(22.0f, 22.0f), 0.0f, 8.0f, 0.0f, glm::two_pi<float>(),
                               glm::vec4(0.95f, 0.15f, 0.15f, 1.0f),
                               glm::vec4(0.95f, 0.15f, 0.15f, 1.0f)});
        grips.push_back({kCameraBackGrip, live.frame, view, mpp, glm::vec2(kEdge)});
        cameraPanels_.push_back(std::move(live));
        // The shutter, under it.
        render::Panel shutter;
        shutter.frame = back;
        shutter.frame[3] -= glm::vec4(upward * (0.5f * (total - kButton)) * mpp, 0.0f);
        shutter.size = glm::vec2(view.x, kButton);
        shutter.metersPerPixel = mpp;
        const double now = nowSeconds();
        std::string label = "Take photo";
        if(const auto left = snapshot_.countdown(now))
        {
            label = std::format("Stop timer ({})", static_cast<int>(std::ceil(*left)));
        }
        else if(snapshot_.photo() != SnapshotCamera::Photo::None)
        {
            label = "Photo taken: see its screen";
        }
        shutter.boxes.push_back(
            {glm::vec2(0.0f), shutter.size, glm::vec4(0.36f, 0.42f, 0.78f, 1.0f), 16.0f});
        shutter.texts.push_back({label, shutter.size * 0.5f, 36.0f, glm::vec4(1.0f), 0.0f, true});
        if(pointable)
        {
            grips.push_back(
                {kCameraShutterGrip, shutter.frame, shutter.size, mpp, glm::vec2(0.0f)});
        }
        cameraPanels_.push_back(std::move(shutter));
    }
    if(!pointable)
    {
        grips.clear();
    }
    if(!grips.empty() || !cameraDrag_)
    {
        controls_.setCameraGrips(std::move(grips));
    }
    // Its view, when it's due (or a photo's to be taken).
    const double now = nowSeconds();
    const bool photo = snapshot_.takePhoto(now);
    if(photo)
    {
        developingSince_ = now;
        if(sounds_)
        {
            sounds_->ui(SoundManager::UiSound::Snapshot); // the shutter (ours alone)
        }
        photoPixels_.reset();
    }
    const uint32_t rate = SnapshotCamera::rateFrom(settings_->get(setting::kCameraRate));
    if(!snapshot_.due(now, rate) && !photo)
    {
        return;
    }
    const bool portrait = settings_->get(setting::kCameraOrientation) == "portrait";
    const glm::uvec2 picture = SnapshotCamera::pictureSize(
        SnapshotCamera::linesFrom(settings_->get(setting::kCameraResolution)), portrait);
    const float aspect = static_cast<float>(picture.x) / static_cast<float>(picture.y);
    float across = glm::radians(
        static_cast<float>(std::clamp(settings_->get(setting::kCameraFov), 10.0, 120.0)));
    if(leastFov)
    {
        across = std::max(across, *leastFov);
    }
    if(mostFov)
    {
        across = std::min(across, *mostFov);
    }
    render::SnapshotView view;
    view.camera.position = pose.position;
    view.camera.target = pose.position + forward;
    view.camera.up = up;
    // Its field of view across its short side: up, or (portrait) across.
    view.camera.verticalFov =
        portrait ? 2.0f * std::atan(std::tan(across * 0.5f) / aspect) : across;
    view.camera.nearPlane = 0.05f;
    view.camera.farPlane = scene.camera.farPlane;
    view.width = picture.x;
    view.height = picture.y;
    view.photo = photo;
    scene.snapshotFrustum = render::Frustum::fromCamera(view.camera, aspect);
    scene.snapshot = std::move(view);
}

void App::updateCamera()
{
    if(!cameraPage_)
    {
        return;
    }
    // What uploading costs, once a session.
    if(session_ && session_->login() && session_->mainRegion() && !economyAsked_)
    {
        session_->requestEconomy();
        economyAsked_ = true;
    }
    if(cameraAtStart_ && !snapshot_.isOpen())
    {
        cameraAtStart_ = false;
        toggleCamera();
        snapshot_.setDesktopView(streamAtStart_);
    }
    while(const auto action = cameraPage_->takeAction())
    {
        cameraAction(*action);
    }
    // --snapshot-camera photo: one taken a few seconds in, then saved.
    if(photoAtStart_ && snapshot_.isOpen())
    {
        if(snapshot_.photo() == SnapshotCamera::Photo::None &&
           static_cast<double>(SDL_GetTicksNS() - startTicks_) * 1e-9 > 5.0)
        {
            snapshot_.shutter(nowSeconds(), 0);
        }
        else if(snapshot_.photo() == SnapshotCamera::Photo::Shown && !snapshot_.wasSaved())
        {
            cameraAction({CameraPage::Action::Kind::Save, 0, {}});
            photoAtStart_ = false;
        }
    }
    const double now = nowSeconds();

    // The photo coming back from the GPU.
    if(auto pixels = renderer_->takePhoto())
    {
        if(snapshot_.photo() == SnapshotCamera::Photo::Developing)
        {
            photoPixels_ = std::move(*pixels);
            snapshot_.developed();
        }
    }
    else if(snapshot_.photo() == SnapshotCamera::Photo::Developing &&
            now - developingSince_ > kDevelopSeconds)
    {
        log::warn("the photo didn't come back from the GPU");
        snapshot_.discard();
    }
    // Saved.
    if(photoSave_)
    {
        std::optional<std::pair<bool, std::string>> result;
        {
            const std::lock_guard lock(photoSave_->mutex);
            result = std::move(photoSave_->result);
        }
        if(result)
        {
            snapshot_.saved(result->first, result->second);
            photoSave_.reset();
        }
    }
    // Uploaded.
    if(photoUpload_)
    {
        if(auto result = photoUpload_->poll())
        {
            log::info("photo upload: {}", result->message);
            snapshot_.uploaded(result->ok, result->message);
            if(session_)
            {
                session_->requestBalance();
            }
            localChat_.handle(ChatSource::System, ChatType::Normal, 1, Uuid(), Uuid(), "Camera",
                              result->message, nullptr, LocalChat::Clock::now());
        }
    }
    if(!snapshot_.isOpen())
    {
        return;
    }

    // What the page shows.
    CameraShown shown;
    shown.lines = SnapshotCamera::linesFrom(settings_->get(setting::kCameraResolution));
    shown.portrait = settings_->get(setting::kCameraOrientation) == "portrait";
    shown.rate = SnapshotCamera::rateFrom(settings_->get(setting::kCameraRate));
    shown.fov = static_cast<int>(std::lround(settings_->get(setting::kCameraFov)));
    shown.timer = SnapshotCamera::timerFrom(settings_->get(setting::kCameraTimer));
    shown.placement = std::string(SnapshotCamera::placementKey(snapshot_.placement()));
    shown.desktopView = snapshot_.desktopView();
    shown.headset = vr_.placed && headsetFrame_ && headsetFrame_->render;
    if(const auto left = snapshot_.countdown(now))
    {
        shown.countdown = static_cast<int>(std::ceil(*left));
    }
    switch(snapshot_.photo())
    {
    case SnapshotCamera::Photo::None:
        break;
    case SnapshotCamera::Photo::Developing:
        shown.photo = "developing";
        break;
    case SnapshotCamera::Photo::Shown:
        shown.photo = "shown";
        break;
    case SnapshotCamera::Photo::Uploading:
        shown.photo = "uploading";
        break;
    case SnapshotCamera::Photo::Saving:
        shown.photo = "saving";
        break;
    }
    shown.status = snapshot_.status();
    shown.saved = snapshot_.wasSaved();
    shown.uploaded = snapshot_.wasUploaded();
    shown.uploadAsked = snapshot_.uploadAsked();
    shown.uploadArmed = snapshot_.uploadArmed(now);
    shown.uploadPrice = uploadPrice_;
    if(photoPixels_)
    {
        shown.uploadSize = PhotoUpload::sizeFor({photoPixels_->width, photoPixels_->height});
    }
    const std::optional<int32_t> balance = session_ ? session_->balance() : std::nullopt;
    if(!session_ || !session_->login())
    {
        shown.uploadProblem = "Log in to upload.";
    }
    else if(!session_->capability("NewFileAgentInventory"))
    {
        shown.uploadProblem = "This region doesn't take uploads.";
    }
    else if(balance && *balance < uploadPrice_)
    {
        shown.uploadProblem =
            std::format("Uploading costs L${}; you have L${}.", uploadPrice_, *balance);
    }
    else if(!photoUpload_ || photoUpload_->busy())
    {
        shown.uploadProblem = "Another photo is uploading.";
    }
    cameraPage_->update(shown);
}

void App::cameraAction(const CameraPage::Action& action)
{
    using Kind = CameraPage::Action::Kind;
    const double now = nowSeconds();
    auto stepChoice = [&](const SettingKey<std::string>& key, int step)
    {
        const SettingDefinition* d = settings_->definition(key.name);
        if(!d || d->choices.empty())
        {
            return;
        }
        const std::string current = settings_->get(key);
        auto at = std::ranges::find_if(d->choices,
                                       [&](const SettingChoice& c) { return c.value == current; });
        auto index = at == d->choices.end() ? 0 : static_cast<int>(at - d->choices.begin());
        index = std::clamp(index + step, 0, static_cast<int>(d->choices.size()) - 1);
        settings_->set(key, d->choices[static_cast<size_t>(index)].value);
    };
    switch(action.kind)
    {
    case Kind::Shutter:
        snapshot_.shutter(now, SnapshotCamera::timerFrom(settings_->get(setting::kCameraTimer)));
        break;
    case Kind::Timer:
        stepChoice(setting::kCameraTimer, action.step);
        break;
    case Kind::Resolution:
        stepChoice(setting::kCameraResolution, action.step);
        break;
    case Kind::Rate:
        stepChoice(setting::kCameraRate, action.step);
        break;
    case Kind::Fov:
        settings_->set(
            setting::kCameraFov,
            std::clamp(settings_->get(setting::kCameraFov) + 5.0 * action.step, 10.0, 120.0));
        break;
    case Kind::Orientation:
        settings_->set(setting::kCameraOrientation,
                       std::string(settings_->get(setting::kCameraOrientation) == "portrait"
                                       ? "landscape"
                                       : "portrait"));
        break;
    case Kind::Placement:
        if(const auto placement = SnapshotCamera::placementFrom(action.placement))
        {
            cameraPlacing_ = *placement; // (in placeCamera: the hands known)
            settings_->set(setting::kCameraPlacement, action.placement);
        }
        break;
    case Kind::Here:
        // Where we look from, looking where we do (the desktop's way to
        // aim it).
        if(snapshot_.isOpen())
        {
            const SnapshotCamera::Anchors anchors = cameraAnchors(scene_);
            snapshot_.place(anchors.head, anchors);
        }
        break;
    case Kind::DesktopView:
        snapshot_.setDesktopView(!snapshot_.desktopView());
        break;
    case Kind::Close:
        toggleCamera();
        break;
    case Kind::Save:
    {
        if(!photoPixels_ || snapshot_.wasSaved() ||
           snapshot_.photo() != SnapshotCamera::Photo::Shown || !jobs_)
        {
            break;
        }
        snapshot_.startSave();
        const std::filesystem::path folder = photoFolder();
        const Stamp when = stampNow();
        const std::filesystem::path file =
            folder / std::format("Obelisk {} {}.png", when.date, when.time);
        photoSave_ = std::make_shared<PhotoSave>();
        jobs_->submit(
            [save = photoSave_, pixels = *photoPixels_, folder, file]
            {
                std::error_code error;
                std::filesystem::create_directories(folder, error);
                const bool ok = image::writePng(file, pixels, false);
                const std::lock_guard lock(save->mutex);
                save->result =
                    ok ? std::pair(true, std::format("Saved to {}", file.string()))
                       : std::pair(false, std::format("Couldn't save to {}", folder.string()));
            });
        break;
    }
    case Kind::Upload:
        snapshot_.askUpload(now);
        break;
    case Kind::Back:
        snapshot_.cancelUpload();
        break;
    case Kind::ConfirmUpload:
    {
        // Checked again: logged in, the region takes it, we can pay.
        const auto url = session_ ? session_->capability("NewFileAgentInventory") : std::nullopt;
        const std::optional<int32_t> balance = session_ ? session_->balance() : std::nullopt;
        if(!url || !photoPixels_ || !photoUpload_ || photoUpload_->busy() ||
           (balance && *balance < uploadPrice_))
        {
            snapshot_.cancelUpload();
            break;
        }
        const std::optional<Uuid> folder = systemFolder(kSnapshotFolder, 1e9);
        if(!folder || !snapshot_.confirmUpload(now))
        {
            break;
        }
        PhotoUpload::Request request;
        request.capability = std::string(*url);
        request.folder = *folder;
        const Stamp when = stampNow();
        request.name = std::format("Photo {} {}", when.date, when.clock);
        request.description = std::format("Taken with {}", branding::kName);
        request.price = uploadPrice_;
        photoUpload_->start(*photoPixels_, std::move(request));
        break;
    }
    case Kind::Discard:
        if(snapshot_.discard())
        {
            photoPixels_.reset();
            renderer_->dropPhoto();
        }
        break;
    }
}

bool App::cameraOverWindow() const
{
    return cameraPage_ && snapshot_.isOpen() && !(headset_ && headset_->running());
}

glm::vec4 App::cameraRect() const
{
    // The window's bottom right: at the display's scale, or smaller to fit.
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_.get(), &width, &height);
    const glm::vec2 window(static_cast<float>(width), static_cast<float>(height));
    const glm::vec2 size(CameraPage::kSize);
    const float scale = std::min({SDL_GetWindowDisplayScale(window_.get()),
                                  window.x * 0.4f / size.x, window.y * 0.75f / size.y});
    const glm::vec2 fitted = glm::floor(size * scale);
    const float margin = std::floor(16.0f * scale);
    return glm::vec4(window.x - fitted.x - margin, window.y - fitted.y - margin, fitted);
}

bool App::cameraEvent(const SDL_Event& event)
{
    if(!cameraOverWindow())
    {
        cameraPressed_ = false;
        return false;
    }
    return pageEvent(cameraPage_->surface(), cameraRect(), CameraPage::kSize, cameraPressed_,
                     event);
}

std::filesystem::path App::photoFolder() const
{
    const std::string chosen = settings_->get(setting::kCameraFolder);
    if(!chosen.empty())
    {
        return std::filesystem::path(chosen);
    }
    if(const char* pictures = SDL_GetUserFolder(SDL_FOLDER_PICTURES))
    {
        return std::filesystem::path(pictures) / branding::kName;
    }
    if(const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME))
    {
        return std::filesystem::path(home) / branding::kName;
    }
    return std::filesystem::path(branding::kName);
}

} // namespace viewer
