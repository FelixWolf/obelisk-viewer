#pragma once

// What OSC programs ask of us, kept as the state they've set; the app
// reads it once a frame.
//
// In VRChat's addresses (so what's made for VRChat works here too):
// /input/... axes and buttons (moving, turning, jumping, running, voice,
// the menu) and /chatbox/... (saying something in nearby chat, or putting
// it in the chat field to send; the typing indicator). Axes take -1..1;
// buttons are held while 1. Either may come as an int, a float or
// true/false. VRChat's held-item inputs (Grab, Use, Drop, MoveHold,
// SpinHold) and its PanicButton have nothing here to do and are ignored.
//
// Ours: /obelisk/chat (channel, text) says it on that channel as it is;
// /obelisk/typing (1 or 0). /avatar/gesture/<name> 1 plays an active
// gesture by its name, 0 lets go of it (a gesture waiting for its key's
// release goes on). /avatar/bone/<name>/position (x, y, z), /rotation
// (x, y, z, w) and /ik (chain length, x, y, z[, x, y, z, w]) pose a joint
// (by its skeleton name, mHead...) in avatar space (meters from the
// avatar's root: +X forward, +Y left, +Z up) until nil (N) lets go of it.
// Vectors may come as arrays ([...]) or not.
//
// Eye tracking, in VRChat's addresses: /tracking/eye/CenterPitchYaw
// (pitch, yaw: degrees, down and right positive), CenterPitchYawDist (and
// the distance the eyes meet at, meters), CenterVec (x, y, z in the head's
// Unity axes: +X right, +Y up, +Z forward), CenterVecFull (its length the
// distance), LeftRightPitchYaw (left pitch, yaw, right pitch, yaw),
// LeftRightVec (left x, y, z, right x, y, z), and EyesClosedAmount (0 open
// to 1 closed; beyond, as far as it says, for mesh heads' lids). Each bumps a count, so the app can
// tell when they stop.
//
// A message with no arguments to an address we answer (the bones', a
// gesture's, /avatar/global, /avatar/position, /avatar/rotation,
// /avatar/region) asks for its value (takeRequests()).

#include "viewer/net/Osc.hpp"

#include <glm/gtc/quaternion.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace viewer
{

class OscInput
{
public:
    // Takes a message; false if it isn't one of the addresses above.
    bool handle(const net::osc::Message& message);
    // Lets go of everything held (OSC turned off, or its port changed).
    void clear();

    // Moving: x right, y forward, -1..1 (Vertical, Horizontal and the
    // Move buttons together).
    glm::vec2 move() const;
    // Turning: -1..1, right positive (LookHorizontal and LookLeft/Right).
    float turn() const;
    bool jump() const { return jump_; }
    bool run() const { return run_; }

    // Snap turns asked for (ComfortLeft/Right) since last asked: their
    // count, right positive.
    int takeSnapTurns() { return std::exchange(snapTurns_, 0); }
    // Whether Voice is held (1).
    bool voice() const { return voice_; }
    // Times Voice went from 0 to 1 since last asked.
    int takeVoicePresses() { return std::exchange(voicePresses_, 0); }
    // Times a QuickMenuToggle went from 0 to 1 since last asked.
    int takeMenuToggles() { return std::exchange(menuToggles_, 0); }

    // /chatbox/input: to say now (`send`), or to put in the chat field.
    struct Chat
    {
        std::string text;
        bool send = false;
        bool operator==(const Chat&) const = default;
    };
    std::vector<Chat> takeChat() { return std::exchange(chat_, {}); }
    // /chatbox/typing or /obelisk/typing, if set since last asked.
    std::optional<bool> takeTyping() { return std::exchange(typing_, std::nullopt); }

    // /obelisk/chat: to say on a channel.
    struct ChannelChat
    {
        int32_t channel = 0;
        std::string text;
        bool operator==(const ChannelChat&) const = default;
    };
    std::vector<ChannelChat> takeChannelChat() { return std::exchange(channelChat_, {}); }

    // /avatar/gesture/<name>: pressed (1) or let go (0), in order.
    struct GesturePress
    {
        std::string name;
        bool down = false;
        bool operator==(const GesturePress&) const = default;
    };
    std::vector<GesturePress> takeGestures() { return std::exchange(gestures_, {}); }

    // /avatar/bone/<name>/...: what's set of each joint, by name.
    struct Bone
    {
        std::optional<glm::vec3> position;
        std::optional<glm::quat> rotation;
        struct Ik
        {
            int length = 1;
            glm::vec3 position{0.0f};
            std::optional<glm::quat> rotation;
        };
        std::optional<Ik> ik;
        bool empty() const { return !position && !rotation && !ik; }
    };
    const std::map<std::string, Bone>& bones() const { return bones_; }

    // Eye tracking: each eye's direction in the head's space (as the
    // avatar's: +X forward, +Y left, +Z up), and where they meet if a
    // distance came; how closed the eyes are. Counts of the messages that
    // set them.
    struct Gaze
    {
        glm::vec3 left{1.0f, 0.0f, 0.0f};
        glm::vec3 right{1.0f, 0.0f, 0.0f};
        std::optional<float> distance;
    };
    const std::optional<Gaze>& gaze() const { return gaze_; }
    uint64_t gazeCount() const { return gazeCount_; }
    std::optional<float> eyesClosed() const { return eyesClosed_; }
    uint64_t eyesClosedCount() const { return eyesClosedCount_; }

    // Addresses asked for, in order.
    std::vector<std::string> takeRequests() { return std::exchange(requests_, {}); }

private:
    bool handleAvatar(std::string_view address, std::span<const net::osc::Argument> args);
    bool handleEyes(std::string_view address, std::span<const net::osc::Argument> args);

    float vertical_ = 0.0f;
    float horizontal_ = 0.0f;
    float lookHorizontal_ = 0.0f;
    bool moveForward_ = false;
    bool moveBackward_ = false;
    bool moveLeft_ = false;
    bool moveRight_ = false;
    bool lookLeft_ = false;
    bool lookRight_ = false;
    bool jump_ = false;
    bool run_ = false;
    bool comfortLeft_ = false;
    bool comfortRight_ = false;
    bool voice_ = false;
    bool menuLeft_ = false;
    bool menuRight_ = false;
    int snapTurns_ = 0;
    int voicePresses_ = 0;
    int menuToggles_ = 0;
    std::vector<Chat> chat_;
    std::optional<bool> typing_;
    std::vector<ChannelChat> channelChat_;
    std::vector<GesturePress> gestures_;
    std::map<std::string, Bone> bones_;
    std::vector<std::string> requests_;
    std::optional<Gaze> gaze_;
    uint64_t gazeCount_ = 0;
    std::optional<float> eyesClosed_;
    uint64_t eyesClosedCount_ = 0;
};

} // namespace viewer
