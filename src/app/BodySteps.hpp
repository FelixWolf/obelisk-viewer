#pragma once

// Our avatar's body following the headset in VR, in the viewer only (as
// VRChat's and Resonite's): the pelvis follows the head about the room
// (under it, eased a little), and the feet stay planted where they stand
// till the body has gone too far from one; then that foot steps, lifted in
// an arc, to where it would be under the body (a little ahead, if the body
// is still going), one foot at a time. Turning in place steps them round
// too. Leg IK puts the ankles there. The simulator's position isn't moved:
// the body is shifted from it.
//
// In avatar space (+X forward, +Y left, +Z up, meters), from where the
// avatar stands as the simulator has it. Distances are a person's, scaled
// by `scale` (the avatar's size over a person's).

#include <glm/glm.hpp>

#include <array>
#include <optional>

namespace viewer
{

class BodySteps
{
public:
    // How fast the pelvis keeps up with the head (1/s).
    static constexpr float kFollow = 15.0f;
    // How far a foot can be from where it would be under the body before
    // it steps; how long a step takes, how high the foot's lifted; how far
    // ahead (at most, of kReach) it's set down while the body moves on.
    static constexpr float kReach = 0.22f;
    static constexpr float kFootSeconds = 0.25f;
    static constexpr float kLift = 0.08f;
    static constexpr float kMostLead = 0.5f;
    // How far the body can turn from a planted foot before it steps round
    // (radians).
    static constexpr float kTurn = 0.6f;

    struct Result
    {
        glm::vec2 shift{0.0f}; // the body's, from where it stands
        // Where each ankle (left, right) is put; none: as animated (and
        // shifted with the body).
        std::array<std::optional<glm::vec3>, 2> feet;
    };
    // Once a frame: where the body's wanted (the shift that puts it under
    // the head), each ankle as animated (unshifted), whether the avatar is
    // moving of itself (walking, flying: its animation moves the feet), and
    // how avatar space moved since the last frame (last frame's to this
    // one's: the avatar turned or moved), which planted feet stay put
    // against.
    Result update(glm::vec2 wanted, const std::array<glm::vec3, 2>& feet, float scale, bool moving,
                  float seconds, const glm::mat4& carried = glm::mat4(1.0f));
    glm::vec2 shift() const { return shift_; }
    // A foot is stepping.
    bool stepping() const { return swing_.has_value(); }
    // Back under where it stands, the feet as animated.
    void reset() { *this = BodySteps(); }

private:
    struct Swing
    {
        size_t foot = 0;
        glm::vec2 from{0.0f};
        float time = 0.0f;
    };

    glm::vec2 shift_{0.0f};
    glm::vec2 velocity_{0.0f}; // the pelvis's (m/s), for where a foot lands
    struct Planted
    {
        glm::vec2 at{0.0f};
        float turned = 0.0f; // the body, since it was set down (radians)
    };
    std::array<std::optional<Planted>, 2> planted_;
    std::optional<Swing> swing_;
};

} // namespace viewer
