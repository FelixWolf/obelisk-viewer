#include "OscInput.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace viewer;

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
