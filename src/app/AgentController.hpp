#pragma once

// Moves our avatar by the keys (Bindings.hpp; by default the official
// viewer's: W/S and the up/down arrows walk forward and back, A/D and
// left/right turn, with Shift stepping sideways, E / Page Up and Q, C /
// Page Down go up and down, Home toggles flying). The simulator does the
// moving; we send it control flags and the direction the body faces
// (Session::setControls).

#include "Bindings.hpp"

#include "viewer/protocol/MessageTypes.hpp"

#include <SDL3/SDL_events.h>

#include <glm/glm.hpp>

#include <cstdint>

namespace viewer
{

class AgentController
{
public:
    void handleEvent(const SDL_Event& event);
    void setKeys(const KeyBindings& keys) { keys_ = keys; }
    // Reads held keys (unless `keyboardFree` is false) and turns the body.
    void update(float seconds, bool keyboardFree);

    // Where the body faces, degrees counter-clockwise from east.
    void setYaw(float degrees) { yaw_ = degrees; }
    float yaw() const { return yaw_; }
    // Keeps walking forward without keys (for testing crossings).
    void setAutoWalk(bool walk) { autoWalk_ = walk; }
    // First person: W/S (and up/down) walk, A/D (and left/right) step
    // sideways; the body faces where the camera does (the app sets yaw).
    void setFirstPerson(bool on) { firstPerson_ = on; }
    // The left button in first person: held, then let go (as the official
    // viewer's LLToolCompGun, for scripts that take controls).
    void setMouselookButton(bool down)
    {
        mouselookUp_ = mouselookDown_ && !down;
        mouselookDown_ = down;
    }

    // A controller's stick (first person): x right, y forward, -1..1.
    void setStick(glm::vec2 stick) { stick_ = stick; }
    // A controller's stick up or down (first person): up jumps (flying,
    // rises), down crouches (flying, sinks), -1..1, pushed past halfway.
    void setRise(float rise) { rise_ = rise; }

    // Another program's input (OSC), alongside the keys: moving (x right,
    // y forward, -1..1; sideways steps in any view), turning (-1..1, right
    // positive; out of first person only, where the body turns itself) and
    // going up (jumping; flying up).
    struct Remote
    {
        glm::vec2 move{0.0f};
        float turn = 0.0f;
        bool up = false;
    };
    void setRemote(const Remote& remote) { remote_ = remote; }

    bool flying() const { return flying_; }
    void setFlying(bool on) { flying_ = on; }
    // Stands up from what we sit on (the stand up flag, sent for a moment).
    void standUp() { standUpFor_ = 0.3f; }
    // Sits where it stands (the sit on ground flag, for a moment).
    void sitOnGround() { sitGroundFor_ = 0.3f; }

    uint32_t controlFlags() const { return flags_; }
    protocol::Quaternion bodyRotation() const;

private:
    uint32_t remoteFlags() const;
    // The flags made this frame kept; AGENT_CONTROL_STOP added for a moment
    // once forward is let go (the simulator stops us at once, rather than
    // as the walk winds down; long enough for an AgentUpdate to carry it).
    void settle(uint32_t flags, float seconds);

    float yaw_ = 0.0f;
    KeyBindings keys_;
    bool flying_ = false;
    float standUpFor_ = 0.0f; // seconds the stand up flag is still sent
    float stopFor_ = 0.0f;    // seconds the stop flag is still sent
    float sitGroundFor_ = 0.0f;
    bool autoWalk_ = false;
    bool firstPerson_ = false;
    bool mouselookDown_ = false;
    bool mouselookUp_ = false;
    uint32_t flags_ = 0;
    glm::vec2 stick_{0.0f};
    float rise_ = 0.0f;
    Remote remote_{};
};

} // namespace viewer
