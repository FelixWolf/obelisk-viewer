#pragma once

// The snapshot camera: a camera of its own in the world, drawn as one more
// view (render::Scene::snapshot) a few times a second, for its viewfinder
// and (to stream) the window; and its photos.
//
// Where it is: held (in a hand in VR, the camera our view is on the
// desktop), standing in the world, or riding on our avatar or our head.
// Anchors (each frame's) say where the hand, avatar and head are; the
// camera is kept as a pose relative to the one it's on (in the world: as
// a global position, so region crossings don't move it).
//
// Photos: the shutter (after the timer, if one's set) has the next view
// drawn kept as a photo; once its pixels are back, it's shown, to save
// (on disk) or upload (to the grid, which costs: asked first), or put
// away. Times are seconds on any one clock.

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace viewer
{

class SnapshotCamera
{
public:
    enum class Placement : uint8_t
    {
        World,
        Avatar,
    };
    static std::optional<Placement> placementFrom(std::string_view key);
    static std::string_view placementKey(Placement placement);

    // Where something is, in the scene: looking along +X, +Z up (the
    // camera's lens; its screen faces -X).
    struct Pose
    {
        glm::vec3 position{0.0f};
        glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 forward() const { return rotation * glm::vec3(1.0f, 0.0f, 0.0f); }
        glm::vec3 up() const { return rotation * glm::vec3(0.0f, 0.0f, 1.0f); }
    };
    // What the camera can be on, this frame.
    struct Anchors
    {
        glm::dvec3 origin{0.0}; // the scene's origin, globally
        Pose avatar;            // our avatar (its feet's middle, facing where it does)
        Pose head;              // our view (the eyes, looking where they do)
        // The pointer dragging it (a controller, or the mouse's ray:
        // pointing along +X), while one does.
        std::optional<Pose> hand;
    };

    // The picture's size: `lines` (720 .. 4320) at 16:9, its long side
    // across (landscape) or up (portrait).
    static glm::uvec2 pictureSize(uint32_t lines, bool portrait);
    // Settings' values, read leniently (what's not one: the default).
    static uint32_t linesFrom(std::string_view key);
    static uint32_t rateFrom(std::string_view key);
    static uint32_t timerFrom(std::string_view key);
    // The rate a step up or down: 1, 5, 10, ... 30.
    static uint32_t stepRate(uint32_t rate, int steps);

    bool isOpen() const { return open_; }
    // Out in front of us, as VR cameras spawn (its screen to us, its lens
    // looking where we do).
    void open(const Anchors& anchors);
    void close();

    Placement placement() const { return placement_; }
    // On something else, staying where it is now.
    void setPlacement(Placement placement, const Anchors& anchors);
    // Where it is now, in the scene (its lens).
    Pose pose(const Anchors& anchors) const;
    // Put here (in the scene), on what it's on now.
    void place(const Pose& pose, const Anchors& anchors);
    // Held by a pointer while it's dragged (grabbed: `hand` is where the
    // pointer was then); its pose follows Anchors::hand from then on until
    // let go, when it's placed where it ended up.
    void grab(const Pose& hand, const Anchors& anchors);
    void letGo(const Anchors& anchors);
    bool dragging() const { return dragged_.has_value(); }

    // Whether this frame draws its view (its rate: frames a second), and
    // notes it has. Always true for a frame that takes a photo.
    bool due(double now, uint32_t rate);

    // The shutter: a photo now, or once the timer's run (`seconds`). A
    // second press while it runs stops it. Nothing while a photo's on its
    // way or shown.
    void shutter(double now, uint32_t timerSeconds);
    // Seconds left on the timer, if it's running.
    std::optional<double> countdown(double now) const;
    // The photo to take this frame (once): the timer's run out, or the
    // shutter was pressed without one.
    bool takePhoto(double now);

    // The photo: drawn, its pixels on their way back; then shown; then
    // possibly saved or uploaded (each once), then put away.
    enum class Photo : uint8_t
    {
        None,
        Developing, // drawn, its pixels not back yet
        Shown,      // to save, upload or put away
        Uploading,  // asked, and confirmed
        Saving,
    };
    Photo photo() const { return photo_; }
    void developed(); // its pixels are back: Shown
    // Upload asked for: confirm first (it costs). Confirm counts only a
    // moment after it's asked, as Pay's (so one press can't do both).
    static constexpr double kArmSeconds = 0.75;
    void askUpload(double now);
    bool uploadAsked() const { return uploadAskedAt_.has_value(); }
    bool uploadArmed(double now) const
    {
        return uploadAskedAt_ && now >= *uploadAskedAt_ + kArmSeconds;
    }
    void cancelUpload() { uploadAskedAt_.reset(); }
    // Confirmed (true: it's to be uploaded now, once).
    bool confirmUpload(double now);
    void uploaded(bool ok, std::string message);
    void startSave();
    void saved(bool ok, std::string message);
    bool wasSaved() const { return saved_; }
    bool wasUploaded() const { return uploaded_; }
    // What happened last (saved where, uploaded, or why not).
    const std::string& status() const { return status_; }
    // Put away (not while it's being saved or uploaded): the live view again.
    bool discard();

    // The window shows the camera's view instead of ours (to stream).
    bool desktopView() const { return desktopView_; }
    void setDesktopView(bool on) { desktopView_ = on; }

private:
    // Its pose relative to what it's on (Avatar), or globally
    // (World: position global, rotation the scene's).
    Pose relativeTo(const Pose& anchor, const Pose& pose) const;
    Pose usualPlace(const Anchors& anchors) const;

    bool open_ = false;
    bool placed_ = false; // a pose kept from before
    Placement placement_ = Placement::World;
    Pose local_;             // relative to the avatar (Avatar)
    glm::dvec3 global_{0.0}; // World
    glm::quat worldRotation_{1.0f, 0.0f, 0.0f, 0.0f};
    std::optional<Pose> dragged_; // relative to the dragging hand
    double nextFrame_ = 0.0;
    std::optional<double> timerEnds_;
    bool shootNow_ = false;
    Photo photo_ = Photo::None;
    std::optional<double> uploadAskedAt_;
    bool saved_ = false;
    bool uploaded_ = false;
    std::string status_;
    bool desktopView_ = false;
};

} // namespace viewer
