#pragma once

// Steadying a controller's aim: a hand held still shakes a little, and a
// ray swings that shake out across the room (a degree is 5 cm at 3 m). An
// adaptive low-pass (the "1€ filter"): held nearly still it's smoothed
// hard, so the ray settles on what it's pointed at; swung, the smoothing
// lets go in step with how fast, so it doesn't trail behind the hand.

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace viewer
{

class VrPointerSmoothing
{
public:
    bool enabled = true;
    // 0 (barely) .. 1 (heavily): how far below the shake held still is cut.
    float strength = 0.5f;

    // The aim's orientation for a frame, from `raw` and `seconds` since the
    // last one.
    glm::quat update(const glm::quat& raw, float seconds)
    {
        if(!enabled || !last_ || seconds <= 0.0f)
        {
            last_ = raw;
            speed_ = 0.0f;
            return raw;
        }
        // A long frame (a hitch) isn't taken for a slow swing.
        seconds = std::min(seconds, 0.1f);
        // Shortest way round (q and -q are the same turn).
        glm::quat to = raw;
        if(glm::dot(*last_, to) < 0.0f)
        {
            to = -to;
        }
        // How fast it's turning (radians a second), itself smoothed, so one
        // jolt doesn't let the smoothing go.
        const float angle = 2.0f * std::acos(std::clamp(glm::dot(*last_, to), -1.0f, 1.0f));
        speed_ += alpha(kSpeedCutoff, seconds) * (angle / seconds - speed_);
        // Held still: cut off at minCutoff (2 Hz barely, 0.5 Hz halfway,
        // 0.125 Hz heavily); turning, higher, so the ray keeps up.
        const float minCutoff = 2.0f * std::pow(0.0625f, std::clamp(strength, 0.0f, 1.0f));
        const float cutoff = minCutoff + kBeta * speed_;
        last_ = glm::normalize(glm::slerp(*last_, to, alpha(cutoff, seconds)));
        return *last_;
    }
    // Lost track: the next aim is taken as it comes.
    void reset() { last_.reset(); }

private:
    static constexpr float kSpeedCutoff = 1.0f; // Hz
    static constexpr float kBeta = 4.0f;        // Hz more a radian a second

    // How far a frame moves toward its target, cut off at `hz`.
    static float alpha(float hz, float seconds)
    {
        const float tau = 1.0f / (2.0f * std::numbers::pi_v<float> * hz);
        return 1.0f / (1.0f + tau / seconds);
    }

    std::optional<glm::quat> last_;
    float speed_ = 0.0f;
};

} // namespace viewer
