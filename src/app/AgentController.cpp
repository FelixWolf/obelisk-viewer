#include "AgentController.hpp"

#include "viewer/session/Session.hpp"

#include <SDL3/SDL_keyboard.h>

#include <cmath>

namespace viewer
{

namespace
{

constexpr float kTurnDegreesPerSecond = 120.0f;
// How far another program's axis goes before it moves or turns (the
// simulator's moving is on or off).
constexpr float kRemoteDeadZone = 0.25f;

} // namespace

void AgentController::handleEvent(const SDL_Event& event)
{
    if(event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
       keys_.is(KeyAction::Fly, event.key.scancode))
    {
        flying_ = !flying_;
    }
}

void AgentController::update(float seconds, bool keyboardFree)
{
    namespace control = session::control;
    const bool* keys = SDL_GetKeyboardState(nullptr);
    auto held = [&](KeyAction action) { return keyboardFree && keys_.held(action, keys); };
    const bool shift = held(KeyAction::Sideways);

    uint32_t flags = flying_ ? control::kFly : 0;
    if(standUpFor_ > 0.0f)
    {
        flags |= control::kStandUp;
        standUpFor_ -= seconds;
    }
    if(sitGroundFor_ > 0.0f)
    {
        flags |= control::kSitOnGround;
        sitGroundFor_ -= seconds;
    }
    if(firstPerson_)
    {
        flags |= control::kMouselook;
        flags |= mouselookDown_ ? control::kMouselookDown : 0;
        flags |= mouselookUp_ ? control::kMouselookUp : 0;
        mouselookUp_ = false;         // once
        constexpr float kPush = 0.5f; // how far a stick goes before it walks
        if(stick_.y > kPush)
        {
            flags |= control::kAtPos | control::kFastAt;
        }
        if(stick_.y < -kPush)
        {
            flags |= control::kAtNeg | control::kFastAt;
        }
        if(stick_.x < -kPush)
        {
            flags |= control::kLeftPos | control::kFastLeft;
        }
        if(stick_.x > kPush)
        {
            flags |= control::kLeftNeg | control::kFastLeft;
        }
        if(rise_ > kPush)
        {
            flags |= control::kUpPos | control::kFastUp;
        }
        if(rise_ < -kPush)
        {
            flags |= control::kUpNeg | control::kFastUp;
        }
        flags |= remoteFlags();
        if(held(KeyAction::Forward) || autoWalk_)
        {
            flags |= control::kAtPos | control::kFastAt;
        }
        if(held(KeyAction::Back))
        {
            flags |= control::kAtNeg | control::kFastAt;
        }
        if(held(KeyAction::Left))
        {
            flags |= control::kLeftPos | control::kFastLeft;
        }
        if(held(KeyAction::Right))
        {
            flags |= control::kLeftNeg | control::kFastLeft;
        }
        if(held(KeyAction::Up))
        {
            flags |= control::kUpPos | control::kFastUp;
        }
        if(held(KeyAction::Down))
        {
            flags |= control::kUpNeg | control::kFastUp;
        }
        settle(flags, seconds);
        return;
    }
    // Forward and back walk, left and right turn (stepping sideways,
    // step), up and down go up and down.
    if(held(KeyAction::Forward) || autoWalk_)
    {
        flags |= control::kAtPos | control::kFastAt;
    }
    if(held(KeyAction::Back))
    {
        flags |= control::kAtNeg | control::kFastAt;
    }
    const bool left = held(KeyAction::Left);
    const bool right = held(KeyAction::Right);
    if(shift)
    {
        flags |= left ? control::kLeftPos | control::kFastLeft : 0;
        flags |= right ? control::kLeftNeg | control::kFastLeft : 0;
    }
    else if(left != right)
    {
        // We turn the body ourselves; the flag plays the turning animation.
        flags |= left ? control::kYawPos : control::kYawNeg;
        yaw_ += (left ? 1.0f : -1.0f) * kTurnDegreesPerSecond * seconds;
        yaw_ = std::remainder(yaw_, 360.0f);
    }
    else if(std::abs(remote_.turn) > kRemoteDeadZone)
    {
        flags |= remote_.turn < 0.0f ? control::kYawPos : control::kYawNeg;
        yaw_ -= remote_.turn * kTurnDegreesPerSecond * seconds;
        yaw_ = std::remainder(yaw_, 360.0f);
    }
    flags |= remoteFlags();
    if(held(KeyAction::Up))
    {
        flags |= control::kUpPos | control::kFastUp;
    }
    if(held(KeyAction::Down))
    {
        flags |= control::kUpNeg | control::kFastUp;
    }
    settle(flags, seconds);
}

void AgentController::settle(uint32_t flags, float seconds)
{
    namespace control = session::control;
    constexpr float kStopSeconds = 0.1f;
    if((flags_ & control::kAtPos) != 0 && (flags & control::kAtPos) == 0)
    {
        stopFor_ = kStopSeconds;
    }
    if((flags & control::kAtPos) != 0)
    {
        stopFor_ = 0.0f; // walking again
    }
    if(stopFor_ > 0.0f)
    {
        flags |= control::kStop;
        stopFor_ -= seconds;
    }
    flags_ = flags;
}

uint32_t AgentController::remoteFlags() const
{
    namespace control = session::control;
    uint32_t flags = 0;
    if(remote_.move.y > kRemoteDeadZone)
    {
        flags |= control::kAtPos | control::kFastAt;
    }
    if(remote_.move.y < -kRemoteDeadZone)
    {
        flags |= control::kAtNeg | control::kFastAt;
    }
    if(remote_.move.x < -kRemoteDeadZone)
    {
        flags |= control::kLeftPos | control::kFastLeft;
    }
    if(remote_.move.x > kRemoteDeadZone)
    {
        flags |= control::kLeftNeg | control::kFastLeft;
    }
    if(remote_.up)
    {
        flags |= control::kUpPos | control::kFastUp;
    }
    return flags;
}

protocol::Quaternion AgentController::bodyRotation() const
{
    // About +Z. Rounded so tiny changes don't count as new rotations.
    const float half = std::round(yaw_ * 10.0f) / 10.0f * 3.14159265f / 360.0f;
    return {0.0f, 0.0f, std::sin(half), std::cos(half)};
}

} // namespace viewer
