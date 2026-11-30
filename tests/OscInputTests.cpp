#include "OscInput.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace viewer;
namespace osc = viewer::net::osc;

TEST_CASE("OSC input: axes and buttons move and turn together")
{
    OscInput in;
    CHECK(in.handle({"/input/Vertical", {0.5f}}));
    CHECK(in.move() == glm::vec2(0.0f, 0.5f));
    CHECK(in.handle({"/input/MoveForward", {int32_t{1}}}));
    CHECK(in.move().y == 1.0f); // clamped
    CHECK(in.handle({"/input/MoveLeft", {true}}));
    CHECK(in.move().x == -1.0f);
    CHECK(in.handle({"/input/Horizontal", {5.0f}}));
    CHECK(in.move().x == 0.0f); // 1 right, 1 left

    CHECK(in.handle({"/input/LookRight", {int32_t{1}}}));
    CHECK(in.turn() == 1.0f);
    CHECK(in.handle({"/input/LookHorizontal", {-0.5f}}));
    CHECK(in.turn() == 0.5f);

    CHECK(in.handle({"/input/Jump", {int32_t{1}}}));
    CHECK(in.handle({"/input/Run", {1.0f}}));
    CHECK(in.jump());
    CHECK(in.run());
    CHECK(in.handle({"/input/Jump", {false}}));
    CHECK_FALSE(in.jump());

    in.clear();
    CHECK(in.move() == glm::vec2(0.0f));
    CHECK(in.turn() == 0.0f);
    CHECK_FALSE(in.run());
}

TEST_CASE("OSC input: presses count once each, from 0 to 1")
{
    OscInput in;
    in.handle({"/input/ComfortRight", {int32_t{1}}});
    in.handle({"/input/ComfortRight", {int32_t{1}}}); // still held
    in.handle({"/input/ComfortRight", {int32_t{0}}});
    in.handle({"/input/ComfortRight", {int32_t{1}}});
    in.handle({"/input/ComfortLeft", {int32_t{1}}});
    CHECK(in.takeSnapTurns() == 1);
    CHECK(in.takeSnapTurns() == 0);

    in.handle({"/input/Voice", {int32_t{1}}});
    CHECK(in.voice());
    in.handle({"/input/Voice", {int32_t{0}}});
    CHECK_FALSE(in.voice());
    CHECK(in.takeVoicePresses() == 1);

    in.handle({"/input/QuickMenuToggleLeft", {int32_t{1}}});
    in.handle({"/input/QuickMenuToggleRight", {int32_t{1}}});
    CHECK(in.takeMenuToggles() == 2);
}

TEST_CASE("OSC input: the chatbox")
{
    OscInput in;
    CHECK(in.handle({"/chatbox/input", {std::string("hello"), true}}));
    CHECK(in.handle({"/chatbox/input", {std::string("draft"), false, false}}));
    CHECK(in.handle({"/chatbox/input", {std::string("no flag")}}));
    CHECK(in.takeChat() ==
          std::vector<OscInput::Chat>{{"hello", true}, {"draft", false}, {"no flag", false}});
    CHECK(in.takeChat().empty());

    CHECK_FALSE(in.takeTyping());
    CHECK(in.handle({"/chatbox/typing", {true}}));
    CHECK(in.takeTyping() == true);
    CHECK(in.handle({"/chatbox/typing", {int32_t{0}}}));
    CHECK(in.takeTyping() == false);
}

TEST_CASE("OSC input: what isn't ours is left alone")
{
    OscInput in;
    CHECK_FALSE(in.handle({"/avatar/parameters/Thing", {true}}));
    CHECK_FALSE(in.handle({"/input/GrabRight", {int32_t{1}}}));
    CHECK_FALSE(in.handle({"/input/Vertical"}));                     // no value
    CHECK_FALSE(in.handle({"/input/Vertical", {std::string("1")}})); // not a number
    CHECK_FALSE(in.handle({"/chatbox/input", {int32_t{1}}}));        // not text
    CHECK_FALSE(in.handle({"/input/Vertical", {std::nanf("")}}));    // not finite
    CHECK(in.move() == glm::vec2(0.0f));
}

TEST_CASE("OSC input: our chat and typing")
{
    OscInput in;
    CHECK(in.handle({"/obelisk/chat", {int32_t{5}, std::string("hi script")}}));
    CHECK(in.handle(
        {"/obelisk/chat", {osc::ArrayBegin{}, int32_t{0}, std::string("hello"), osc::ArrayEnd{}}}));
    CHECK_FALSE(in.handle({"/obelisk/chat", {std::string("no channel")}}));
    CHECK(in.takeChannelChat() ==
          std::vector<OscInput::ChannelChat>{{5, "hi script"}, {0, "hello"}});
    CHECK(in.handle({"/obelisk/typing", {int32_t{1}}}));
    CHECK(in.takeTyping() == true);
}

TEST_CASE("OSC input: gestures, and asking for values")
{
    OscInput in;
    CHECK(in.handle({"/avatar/gesture/Hello_there", {int32_t{1}}}));
    CHECK(in.handle({"/avatar/gesture/Hello_there", {false}}));
    CHECK(in.takeGestures() ==
          std::vector<OscInput::GesturePress>{{"Hello_there", true}, {"Hello_there", false}});
    CHECK(in.handle({"/avatar/position"}));
    CHECK(in.handle({"/avatar/gesture/Wave"}));
    CHECK(in.handle({"/avatar/bone/mHead/rotation"}));
    CHECK_FALSE(in.handle({"/avatar/position", {1.0f, 2.0f, 3.0f}})); // only read
    CHECK(in.takeRequests() == std::vector<std::string>{"/avatar/position", "/avatar/gesture/Wave",
                                                        "/avatar/bone/mHead/rotation"});
}

TEST_CASE("OSC input: posing bones")
{
    OscInput in;
    CHECK(in.handle({"/avatar/bone/mHead/position",
                     {osc::ArrayBegin{}, 0.1f, 0.0f, int32_t{1}, osc::ArrayEnd{}}}));
    // x, y, z, w; made unit length.
    CHECK(in.handle({"/avatar/bone/mHead/rotation", {0.0f, 0.0f, 0.0f, 2.0f}}));
    REQUIRE(in.bones().contains("mHead"));
    const OscInput::Bone& head = in.bones().at("mHead");
    CHECK(*head.position == glm::vec3(0.1f, 0.0f, 1.0f));
    CHECK(head.rotation->w == 1.0f);

    CHECK(in.handle({"/avatar/bone/mWristLeft/ik",
                     {int32_t{3}, osc::ArrayBegin{}, 0.3f, 0.2f, 1.2f, osc::ArrayEnd{},
                      osc::ArrayBegin{}, 0.0f, 0.0f, 0.0f, 1.0f, osc::ArrayEnd{}}}));
    CHECK(in.handle({"/avatar/bone/mWristRight/ik", {int32_t{3}, 0.3f, -0.2f, 1.2f}}));
    CHECK(in.bones().at("mWristLeft").ik->length == 3);
    CHECK(in.bones().at("mWristLeft").ik->rotation);
    CHECK_FALSE(in.bones().at("mWristRight").ik->rotation);

    CHECK_FALSE(in.handle({"/avatar/bone/mHead/rotation", {0.0f, 0.0f, 0.0f, 0.0f}}));
    CHECK_FALSE(in.handle({"/avatar/bone/mHead/position", {1.0f, 2.0f}}));
    CHECK_FALSE(in.handle({"/avatar/bone/mHead/scale", {1.0f, 2.0f, 3.0f}}));

    // Nil lets go.
    CHECK(in.handle({"/avatar/bone/mHead/position", {osc::Nil{}}}));
    CHECK(in.handle({"/avatar/bone/mHead/rotation", {osc::Nil{}}}));
    CHECK_FALSE(in.bones().contains("mHead"));
    in.clear();
    CHECK(in.bones().empty());
}

TEST_CASE("OSC input: eye tracking, from VRChat's axes to ours")
{
    auto near = [](const glm::vec3& a, const glm::vec3& b) { return glm::length(a - b) < 1e-4f; };
    OscInput in;
    CHECK_FALSE(in.gaze());

    // Pitch down and yaw right positive: 90 right is our -Y, 90 down -Z.
    CHECK(in.handle({"/tracking/eye/CenterPitchYaw", {0.0f, 90.0f}}));
    CHECK(near(in.gaze()->left, {0.0f, -1.0f, 0.0f}));
    CHECK(near(in.gaze()->right, {0.0f, -1.0f, 0.0f}));
    CHECK_FALSE(in.gaze()->distance);
    CHECK(in.handle({"/tracking/eye/CenterPitchYawDist", {90.0f, 0.0f, 0.5f}}));
    CHECK(near(in.gaze()->left, {0.0f, 0.0f, -1.0f}));
    CHECK(in.gaze()->distance == 0.5f);

    // Unity's +X right, +Y up, +Z forward as our +X forward, +Y left, +Z up.
    CHECK(in.handle(
        {"/tracking/eye/CenterVec", {osc::ArrayBegin{}, 1.0f, 0.0f, 0.0f, osc::ArrayEnd{}}}));
    CHECK(near(in.gaze()->left, {0.0f, -1.0f, 0.0f}));
    CHECK(in.handle({"/tracking/eye/CenterVecFull", {0.0f, 0.0f, 2.0f}}));
    CHECK(near(in.gaze()->left, {1.0f, 0.0f, 0.0f}));
    CHECK(in.gaze()->distance == doctest::Approx(2.0f));

    CHECK(in.handle({"/tracking/eye/LeftRightPitchYaw", {0.0f, -10.0f, 0.0f, 10.0f}}));
    CHECK(in.gaze()->left.y > 0.0f);  // the left eye looks left
    CHECK(in.gaze()->right.y < 0.0f); // the right one right: cross-eyed
    CHECK(in.handle({"/tracking/eye/LeftRightVec", {0.0f, 1.0f, 0.0f, 0.0f, -1.0f, 0.0f}}));
    CHECK(near(in.gaze()->left, {0.0f, 0.0f, 1.0f}));
    CHECK(near(in.gaze()->right, {0.0f, 0.0f, -1.0f}));
    CHECK(in.gazeCount() == 6);

    CHECK_FALSE(in.handle({"/tracking/eye/CenterVec", {0.0f, 0.0f, 0.0f}})); // no direction
    CHECK_FALSE(in.handle({"/tracking/eye/CenterPitchYaw", {1.0f}}));
    CHECK_FALSE(in.handle({"/tracking/eye/centerpitchyaw", {1.0f, 2.0f}})); // case matters
    CHECK(in.gazeCount() == 6);

    CHECK(in.handle({"/tracking/eye/EyesClosedAmount", {0.25f}}));
    CHECK(in.eyesClosed() == 0.25f);
    // Not limited: past 1 turns mesh heads' lids further.
    CHECK(in.handle({"/tracking/eye/EyesClosedAmount", {1.5f}}));
    CHECK(in.eyesClosed() == 1.5f);
    CHECK(in.eyesClosedCount() == 2);
}
