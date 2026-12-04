#pragma once

// The snapshot camera's page (assets/ui/camera.rml): its viewfinder (the
// camera's view live, image camera://live, or the photo just taken,
// camera://photo), the shutter and timer, and what it's set to
// (resolution, rate, field of view, orientation, where it is, whether the
// window shows it); a photo's save, upload (asked first: it costs) and
// put away. On the camera itself in VR (its screen), over the window's
// bottom right on the desktop. What's clicked is the app's (takeAction).

#include "viewer/gui/Gui.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace viewer
{

// What the page shows (the app's).
struct CameraShown
{
    uint32_t lines = 1080;
    bool portrait = false;
    uint32_t rate = 15;
    int fov = 60;
    uint32_t timer = 0;
    std::string placement = "held";
    bool desktopView = false;
    bool headset = false;
    std::optional<int> countdown; // whole seconds left on the timer
    // The photo: "" (none: live), "developing", "shown", "saving",
    // "uploading"; and what happened last.
    std::string photo;
    std::string status;
    bool saved = false;
    bool uploaded = false;
    // Uploading: asked (to confirm), its price, whether confirming counts
    // yet, the size it goes up at, and why it can't (empty: it can).
    bool uploadAsked = false;
    int32_t uploadPrice = 10;
    bool uploadArmed = false;
    glm::uvec2 uploadSize{0};
    std::string uploadProblem;
    bool operator==(const CameraShown&) const = default;
};

class CameraPage
{
public:
    static constexpr glm::ivec2 kSize{520, 780};
    static constexpr float kMetersPerPixel = 0.0005f; // about 26 cm across
    // Its top, the title and the viewfinder (pixels, as camera.rcss lays
    // them out): where it's grabbed, in VR and in the world.
    static constexpr float kGripHeight = 56.0f + 316.0f;

    // Null if the page can't be made.
    static std::unique_ptr<CameraPage> create(gui::Gui& gui);

    // Once a frame (while it's out), before render().
    void update(const CameraShown& shown);
    void render(SDL_GPUCommandBuffer* commands) { surface_->render(commands); }
    void reload() { surface_->reload(); }
    gui::Surface& surface() { return *surface_; }

    struct Action
    {
        enum class Kind : uint8_t
        {
            Shutter,
            Timer,       // a step (`step`: +1, -1)
            Resolution,  // a step
            Rate,        // a step
            Fov,         // a step
            Orientation, // the other
            Placement,   // `placement`
            Here,        // put where our view is (the desktop)
            DesktopView, // on or off
            Close,       // put away
            Save,
            Upload, // asked: to confirm
            ConfirmUpload,
            Back, // from confirming
            Discard,
        };
        Kind kind = Kind::Shutter;
        int step = 0;
        std::string placement;
    };
    std::optional<Action> takeAction() { return std::exchange(action_, std::nullopt); }

private:
    explicit CameraPage(gui::Gui& gui) : gui_(gui) {}
    bool setUp();
    void act(Action::Kind kind, int step = 0, std::string placement = {});

    gui::Gui& gui_;
    std::unique_ptr<gui::Surface> surface_;
    Rml::DataModelHandle model_;
    std::optional<CameraShown> shown_;
    std::optional<Action> action_;

    // The model's.
    Rml::String resolution_; // "1080p"
    bool portrait_ = false;
    int rate_ = 15;
    int fov_ = 60;
    Rml::String timer_; // "Off", "3 s"
    Rml::String placement_;
    bool desktopView_ = false;
    bool headset_ = false;
    int countdown_ = -1;
    Rml::String photo_;
    Rml::String status_;
    bool saved_ = false;
    bool uploaded_ = false;
    bool uploadAsked_ = false;
    Rml::String uploadLine_;
    bool uploadArmed_ = false;
    Rml::String uploadProblem_;
    // The viewfinder's size (dp), its picture's shape fitted in its box.
    int finderWidth_ = 0;
    int finderHeight_ = 0;
};

} // namespace viewer
