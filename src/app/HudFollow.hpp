#pragma once

// Where the HUD panel goes in a headset: in front of the head, level, but
// not fixed to it. It turns after the head only once the head's looked
// well away (and then eases round until it's ahead again), so its corners
// can be looked at; and it moves with the head only once that's gone
// further than a lean from where it was, so leaning in to read works.
// In any frame with +Z up (the headset's own, so turning the avatar takes
// it along).

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <optional>

namespace viewer
{

class HudFollow
{
public:
    // Turns after the head once it's looked this far away (radians), until
    // it's within `settle` of it; closing `rate` of the way a second.
    float deadZone = glm::radians(25.0f);
    float settle = glm::radians(2.0f);
    float rate = 4.0f;
    // The head moved further than this from the pivot (m; across, and up
    // or down) takes it along.
    float lean = 0.35f;
    float rise = 0.2f;

    struct Place
    {
        glm::vec3 pivot{0.0f}; // where it's seen from
        float yaw = 0.0f;      // radians, counter-clockwise from +X
        glm::vec3 ahead() const { return {std::cos(yaw), std::sin(yaw), 0.0f}; }
    };

    // The head at `head`, looking along `forward`, at `now` (seconds).
    Place update(const glm::vec3& head, const glm::vec3& forward, double now)
    {
        const float seconds =
            last_ ? static_cast<float>(std::clamp(now - *last_, 0.0, 0.1)) : 0.0f;
        last_ = now;
        // Looking (nearly) straight up or down: no heading to go by.
        const bool level = forward.x * forward.x + forward.y * forward.y > 1e-4f;
        const float heading = level ? std::atan2(forward.y, forward.x) : place_.yaw;
        if(!placed_)
        {
            placed_ = true;
            following_ = false;
            place_ = {head, heading};
            return place_;
        }

        const float off = wrap(heading - place_.yaw);
        if(!following_ && std::abs(off) > deadZone)
        {
            following_ = true;
        }
        if(following_)
        {
            place_.yaw = wrap(place_.yaw + off * (1.0f - std::exp(-rate * seconds)));
            following_ = std::abs(wrap(heading - place_.yaw)) > settle;
        }

        const glm::vec2 across = glm::vec2(head) - glm::vec2(place_.pivot);
        const float away = glm::length(across);
        if(away > lean)
        {
            const glm::vec2 kept = glm::vec2(head) - across / away * lean;
            place_.pivot.x = kept.x;
            place_.pivot.y = kept.y;
        }
        const float up = head.z - place_.pivot.z;
        if(std::abs(up) > rise)
        {
            place_.pivot.z = head.z - std::copysign(rise, up);
        }
        return place_;
    }

    // Straight ahead of the head again, where it is (at the next update).
    void recenter() { placed_ = false; }

private:
    static float wrap(float angle)
    {
        return std::remainder(angle, glm::two_pi<float>());
    }

    bool placed_ = false;
    bool following_ = false;
    Place place_;
    std::optional<double> last_;
};

} // namespace viewer
