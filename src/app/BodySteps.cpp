#include "BodySteps.hpp"

#include <algorithm>
#include <cmath>

namespace viewer
{

namespace
{

float smooth(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

glm::vec2 carry(const glm::mat4& carried, glm::vec2 at)
{
    return glm::vec2(carried * glm::vec4(at, 0.0f, 1.0f));
}

} // namespace

BodySteps::Result BodySteps::update(glm::vec2 wanted, const std::array<glm::vec3, 2>& feet,
                                    float scale, bool moving, float seconds,
                                    const glm::mat4& carried)
{
    Result r;
    scale = std::max(scale, 0.01f);
    seconds = std::clamp(seconds, 0.0f, 0.1f);

    // The pelvis after the head.
    const glm::vec2 before = shift_;
    shift_ += (wanted - shift_) * (1.0f - std::exp(-seconds * kFollow));
    if(seconds > 0.0f)
    {
        velocity_ = (shift_ - before) / seconds;
    }
    r.shift = shift_;
    if(moving)
    {
        // Its animation walks: the feet as it has them.
        planted_ = {};
        swing_.reset();
        return r;
    }

    // Where each foot would be under the body.
    const std::array<glm::vec2, 2> under = {glm::vec2(feet[0]) + shift_,
                                            glm::vec2(feet[1]) + shift_};
    // Planted ones stay in the world as the avatar turns or moves.
    for(size_t f = 0; f < 2; f++)
    {
        if(swing_ && swing_->foot == f)
        {
            continue; // (in the air)
        }
        if(planted_[f])
        {
            planted_[f]->at = carry(carried, planted_[f]->at);
            // (avatar space turned one way: the body the other)
            planted_[f]->turned -= std::atan2(carried[0].y, carried[0].x);
        }
        else
        {
            planted_[f] = Planted{under[f], 0.0f};
        }
    }
    if(swing_)
    {
        swing_->from = carry(carried, swing_->from);
    }

    // A foot set down where it would be under the body, a little ahead
    // while the body's still going.
    const float reach = kReach * scale;
    glm::vec2 lead = velocity_ * (kFootSeconds * 0.5f);
    if(const float far = glm::length(lead); far > kMostLead * reach)
    {
        lead *= kMostLead * reach / far;
    }
    if(swing_)
    {
        swing_->time += seconds;
        const float u = swing_->time / kFootSeconds;
        const size_t f = swing_->foot;
        const glm::vec2 to = under[f] + lead;
        if(u >= 1.0f)
        {
            planted_[f] = Planted{to, 0.0f};
            swing_.reset();
        }
        else
        {
            const glm::vec2 at = glm::mix(swing_->from, to, smooth(u));
            r.feet[f] = glm::vec3(at, feet[f].z + kLift * scale * std::sin(3.14159265f * u));
        }
    }
    if(!swing_)
    {
        // The one farther from where it should be (or turned from), if
        // it's too far.
        auto off = [&](size_t f)
        {
            return std::max(glm::length(planted_[f]->at - under[f]) / reach,
                            std::abs(planted_[f]->turned) / kTurn);
        };
        const float off0 = off(0);
        const float off1 = off(1);
        const size_t f = off0 >= off1 ? 0 : 1;
        if(std::max(off0, off1) > 1.0f)
        {
            swing_ = Swing{f, planted_[f]->at, 0.0f};
            planted_[f].reset();
            r.feet[f] = glm::vec3(swing_->from, feet[f].z);
        }
    }
    for(size_t f = 0; f < 2; f++)
    {
        if(!r.feet[f] && planted_[f])
        {
            r.feet[f] = glm::vec3(planted_[f]->at, feet[f].z);
        }
    }
    return r;
}

} // namespace viewer
