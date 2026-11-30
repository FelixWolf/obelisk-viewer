#pragma once

// Gestures: an inventory asset of steps run in order (start or stop an
// animation, play a sound, say something, wait), as the official viewer's
// LLMultiGesture and LLGestureMgr. Ours are the active ones (the login's
// "gestures": their items and assets), found by name and played on
// request (OSC's /avatar/gesture/<name>).
//
// The asset is LLDataPackerAsciiBuffer text, a value a line: the version
// (2), the trigger key and its modifiers, the trigger and replacement
// text, the step count, then each step's type and fields.
//
// A playing gesture's animations count as playing once the simulator says
// they are (our avatar's AvatarAnimation list); it ends when its steps are
// done and they've all stopped. A wait for the key's release (gestures on a
// key) waits for release() (at most 10 minutes); a wait for animations, at
// most 30 seconds.

#include "viewer/core/MessageQueue.hpp"
#include "viewer/core/Uuid.hpp"
#include "viewer/net/HttpClient.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace viewer
{

struct GestureStep
{
    enum class Kind : uint8_t
    {
        Animation = 0,
        Sound = 1,
        Chat = 2,
        Wait = 3,
    };
    Kind kind = Kind::Animation;
    std::string text; // the animation's or sound's name, or what's said
    Uuid asset;       // the animation or sound
    uint32_t flags = 0;
    float seconds = 0.0f; // waits
    bool operator==(const GestureStep&) const = default;
};

inline constexpr uint32_t kGestureAnimationStop = 0x01;
inline constexpr uint32_t kGestureWaitTime = 0x01;
inline constexpr uint32_t kGestureWaitAnimations = 0x02;
inline constexpr uint32_t kGestureWaitKeyRelease = 0x04;

struct Gesture
{
    int key = 0;
    uint32_t mask = 0;
    std::string trigger;
    std::string replacement;
    std::vector<GestureStep> steps;
};

// Nothing if it isn't a gesture (or a version we don't know).
std::optional<Gesture> parseGesture(std::string_view text);

// What a gesture's steps do.
struct GestureActions
{
    std::function<void(const Uuid& animation, bool start)> animate;
    std::function<void(const Uuid& sound)> sound;
    std::function<void(const std::string& text)> say;
};

// A gesture playing (LLGestureMgr::stepGesture and runStep).
class GesturePlayer
{
public:
    // `byKey`: a key started it, so its key-release waits wait.
    GesturePlayer(Gesture gesture, bool byKey);

    // Runs what it can; `playing`: the animations the simulator says we
    // play. False once it's done.
    bool step(double now, const std::unordered_set<Uuid>& playing, const GestureActions& actions);
    // The key let go.
    void release() { released_ = true; }
    bool waitingForRelease() const { return waitingRelease_; }
    // Stops what it started (LLGestureMgr::stopGesture).
    void stop(const GestureActions& actions);

private:
    Gesture gesture_;
    bool byKey_ = false;
    size_t current_ = 0;
    std::unordered_set<Uuid> requested_; // asked to start, not seen yet
    std::unordered_set<Uuid> started_;   // seen playing
    bool waitingRelease_ = false;
    bool waitedRelease_ = false; // once a run
    bool released_ = false;
    bool waitingTime_ = false;
    bool waitingAnimations_ = false;
    double waitFrom_ = 0.0;
};

// A gesture's name as an address gives it: any case, "%20" or "_" for a
// space.
std::string gestureKey(std::string_view name);

class Gestures
{
public:
    explicit Gestures(net::HttpClient& http);
    ~Gestures();
    Gestures(const Gestures&) = delete;
    Gestures& operator=(const Gestures&) = delete;

    struct Active
    {
        Uuid item;
        Uuid asset;
        std::string name; // the item's (empty until known)
    };
    // Our active gestures (each login); playing ones stop.
    void setActive(std::vector<Active> active, const GestureActions& actions);
    const std::vector<Active>& active() const { return active_; }
    void setName(const Uuid& item, std::string name);
    // Empty while logged out.
    void setViewerAssetUrl(std::string url);

    // The gesture by that name (gestureKey's), pressed (played, if it
    // isn't) or let go. False if there's none by that name.
    bool press(std::string_view name);
    bool release(std::string_view name);
    bool playing(std::string_view name) const;

    // Loads, plays and steps gestures. `playing`: our animations as the
    // simulator has them.
    void update(double now, const std::unordered_set<Uuid>& playing, const GestureActions& actions);
    // Gestures whose playing changed (by the name they were asked for by),
    // and whether they play now.
    std::vector<std::pair<std::string, bool>> takeChanges() { return std::exchange(changes_, {}); }

    void clear(const GestureActions& actions);

private:
    struct Entry
    {
        Active active;
        std::optional<Gesture> gesture{};
        bool loading = false;
        bool failed = false;
        std::optional<GesturePlayer> player{};
        bool pressed = false; // waiting to start, until it's loaded
        std::string asked{};  // the name it was asked for by
    };
    Entry* find(std::string_view name);
    const Entry* find(std::string_view name) const;
    void load(Entry& e);

    struct Loaded
    {
        Uuid asset;
        net::HttpResponse response;
    };
    std::vector<Active> active_;
    std::vector<Entry> entries_;
    std::string viewerAssetUrl_;
    std::unique_ptr<net::HttpRequestGroup> requests_;
    std::shared_ptr<MessageQueue<Loaded>> loaded_ = std::make_shared<MessageQueue<Loaded>>();
    std::vector<std::pair<std::string, bool>> changes_;
};

} // namespace viewer
