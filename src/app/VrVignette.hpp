#pragma once

// The comfort vignette: the headset's view darkened round its edges while
// we're moved without moving (walking or flying by the stick, smooth
// turning, riding something), as moving at the edges of sight is most of
// what makes it sickening. Not the wearer's own movements: what it watches
// is where the headset's origin is put (App::Vr::base) and the heading, which
// only move that way. A jump (a teleport, a region crossing, a snap turn)
// is a cut, not movement.

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace viewer
{

class VrVignette
{
public:
    enum class Strength
    {
        Off,
        Light,
        Strong
    };
    Strength strength = Strength::Light;
    // Whether turning counts: only smooth turning turns the view smoothly
    // (a snap turn is a cut).
    bool smoothTurning = false;

    // How much is darkened: clear within `inner` of each eye's axis, black
    // past `outer` (radians).
    struct Shape
    {
        float inner = 0.0f;
        float outer = 0.0f;
    };

    // A frame: the headset's origin in the scene (m), the heading (degrees)
    // and `seconds` since the last frame.
    void update(const glm::vec3& base, float yaw, float seconds)
    {
        const std::optional<glm::vec3> lastBase = std::exchange(lastBase_, base);
        const std::optional<float> lastYaw = std::exchange(lastYaw_, yaw);
        if(!lastBase || !lastYaw || seconds <= 0.0f)
        {
            return;
        }
        // A hitch says little about how fast we went: as it was.
        if(seconds > kLongFrame)
        {
            return;
        }
        float speed = glm::length(base - *lastBase) / seconds;
        if(speed > kCutSpeed)
        {
            speed = 0.0f;
        }
        float turn = 0.0f;
        if(smoothTurning)
        {
            const float step = std::abs(std::remainder(yaw - *lastYaw, 360.0f));
            turn = step > kCutTurn ? 0.0f : step / seconds;
        }
        // Steadied: where we're placed wavers a little as updates arrive.
        speed_ += (speed - speed_) * (1.0f - std::exp(-seconds / kSteadying));
        turn_ += (turn - turn_) * (1.0f - std::exp(-seconds / kSteadying));
        const float target = std::max(ramp(speed_, kSlowest, kFastest),
                                      ramp(turn_, kSlowestTurn, kFastestTurn));
        // Closing in quickly as we start, opening slower as we stop.
        const float settle = target > amount_ ? kClosing : kOpening;
        amount_ += (target - amount_) * (1.0f - std::exp(-seconds / settle));
    }

    // How far it's closed in (0 open, 1 as far as the strength goes).
    float amount() const { return amount_; }

    // The vignette this frame; nothing while it's off or all but open.
    std::optional<Shape> shape() const
    {
        if(strength == Strength::Off || amount_ < 0.01f)
        {
            return std::nullopt;
        }
        // Closed all the way: clear within, black past (degrees).
        const Shape closed = strength == Strength::Strong ? Shape{25.0f, 45.0f} : Shape{40.0f, 65.0f};
        // From past the edge of any view (a right angle from the axis),
        // the same width throughout.
        const float inner = kOpen + (closed.inner - kOpen) * amount_;
        return Shape{glm::radians(inner), glm::radians(inner + closed.outer - closed.inner)};
    }

    // Forgets the last frame (as after the headset wasn't drawn), and opens.
    void reset()
    {
        lastBase_.reset();
        lastYaw_.reset();
        speed_ = 0.0f;
        turn_ = 0.0f;
        amount_ = 0.0f;
    }

    static constexpr float kSlowest = 0.3f;      // m/s: below, none
    static constexpr float kFastest = 2.0f;      // m/s: at and above, all
    static constexpr float kSlowestTurn = 10.0f; // degrees a second
    static constexpr float kFastestTurn = 45.0f;
    static constexpr float kCutSpeed = 60.0f; // m/s: faster is a jump
    static constexpr float kCutTurn = 20.0f;  // degrees in a frame: more is a snap
    static constexpr float kLongFrame = 0.25f;

private:
    static constexpr float kSteadying = 0.08f; // seconds
    static constexpr float kClosing = 0.12f;
    static constexpr float kOpening = 0.3f;
    static constexpr float kOpen = 90.0f; // degrees

    static float ramp(float value, float from, float to)
    {
        const float t = std::clamp((value - from) / (to - from), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    std::optional<glm::vec3> lastBase_;
    std::optional<float> lastYaw_;
    float speed_ = 0.0f;
    float turn_ = 0.0f;
    float amount_ = 0.0f;
};

} // namespace viewer
