#pragma once

// What OSC programs ask of us, in VRChat's addresses (so what's made for
// VRChat works here too), kept as the state they've set: /input/... axes
// and buttons (moving, turning, jumping, running, voice, the menu) and
// /chatbox/... (saying something in nearby chat, or putting it in the chat
// field to send; the typing indicator). The app reads it once a frame.
//
// Axes take -1..1; buttons are held while 1. Either may come as an int, a
// float or true/false. VRChat's held-item inputs (Grab, Use, Drop,
// MoveHold, SpinHold) and its PanicButton have nothing here to do and are
// ignored.

#include "viewer/net/Osc.hpp"

#include <glm/vec2.hpp>

#include <optional>
#include <string>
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
    // /chatbox/typing, if it changed since last asked.
    std::optional<bool> takeTyping() { return std::exchange(typing_, std::nullopt); }

private:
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
};

} // namespace viewer
