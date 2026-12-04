#include "Bindings.hpp"
#include "Settings.hpp"
#include "TestUtil.hpp"
#include "ViewerSettings.hpp"

#include <doctest/doctest.h>

#include <array>
#include <string>

using namespace viewer;

TEST_CASE("KeyBindings: keys by name, read and written")
{
    std::string error;
    const auto keys = KeyBindings::parse(" w ,up,W", &error);
    REQUIRE(keys);
    CHECK(keys->size() == 2); // W once
    CHECK(KeyBindings::format(*keys) == "W, Up");
    CHECK(KeyBindings::parse("Left Shift, PageDown")->size() == 2);
    CHECK(KeyBindings::parse("")->empty());
    CHECK(KeyBindings::parse(" , ")->empty());

    CHECK_FALSE(KeyBindings::parse("W, Nope", &error));
    CHECK(error.find("Nope") != std::string::npos);
    CHECK_FALSE(KeyBindings::parse("A, B, C, D", &error));
    CHECK(error.find('3') != std::string::npos);

    // Each name round trips.
    for(SDL_Scancode key : {SDL_SCANCODE_HOME, SDL_SCANCODE_ESCAPE, SDL_SCANCODE_TAB,
                            SDL_SCANCODE_RSHIFT, SDL_SCANCODE_F5, SDL_SCANCODE_KP_8})
    {
        const auto back = KeyBindings::parse(KeyBindings::name(key));
        REQUIRE(back);
        REQUIRE(back->size() == 1);
        CHECK(back->front() == key);
    }
}

TEST_CASE("KeyBindings: the defaults, and none of them shared")
{
    const KeyBindings keys;
    CHECK(keys.is(KeyAction::Forward, SDL_SCANCODE_W));
    CHECK(keys.is(KeyAction::Forward, SDL_SCANCODE_UP));
    CHECK(keys.is(KeyAction::Down, SDL_SCANCODE_C));
    CHECK(keys.is(KeyAction::Fly, SDL_SCANCODE_HOME));
    CHECK(keys.is(KeyAction::MainMenu, SDL_SCANCODE_ESCAPE));
    CHECK_FALSE(keys.is(KeyAction::Recenter, SDL_SCANCODE_HOME)); // was both: now R
    for(const KeyActionInfo& info : keyActions())
    {
        INFO(info.label);
        CHECK(&keyAction(info.action) == &info);
        CHECK_FALSE(keys.keys(info.action).empty());
        CHECK(keys.sharing(info.action).empty());
    }
}

TEST_CASE("KeyBindings: held, and shared keys found")
{
    KeyBindings keys;
    std::array<bool, SDL_SCANCODE_COUNT> state{};
    CHECK_FALSE(keys.held(KeyAction::Forward, state.data()));
    state[SDL_SCANCODE_UP] = true;
    CHECK(keys.held(KeyAction::Forward, state.data()));
    CHECK_FALSE(keys.held(KeyAction::Back, state.data()));
    CHECK_FALSE(keys.held(KeyAction::Forward, nullptr));

    keys.set(KeyAction::Fly, {SDL_SCANCODE_F, SDL_SCANCODE_W});
    CHECK(keys.is(KeyAction::Fly, SDL_SCANCODE_F));
    CHECK_FALSE(keys.is(KeyAction::Fly, SDL_SCANCODE_HOME));
    const auto shared = keys.sharing(KeyAction::Forward);
    REQUIRE(shared.size() == 1);
    CHECK(shared.front() == KeyAction::Fly);
    keys.set(KeyAction::Talk, {});
    CHECK_FALSE(keys.is(KeyAction::Talk, SDL_SCANCODE_V));
    CHECK_FALSE(keys.is(KeyAction::Talk, SDL_SCANCODE_UNKNOWN));
}

TEST_CASE("KeyBindings: from the settings, with notes of shared keys")
{
    test::TempDirectory dir("bindings_settings");
    Settings s(viewerSettings(), dir.path() / "settings.llsd");
    const auto fly = SettingKey<std::string>{keyAction(KeyAction::Fly).setting};
    CHECK(s.get(fly) == "Home");
    CHECK(s.setText(fly.name, "F, W").empty());
    CHECK_FALSE(s.setText(fly.name, "F, Nope").empty()); // said wrong, kept
    const KeyBindings keys = KeyBindings::from(s);
    CHECK(keys.is(KeyAction::Fly, SDL_SCANCODE_F));
    CHECK(keys.is(KeyAction::Forward, SDL_SCANCODE_W));

    const SettingDefinition* forward = s.definition(keyAction(KeyAction::Forward).setting);
    REQUIRE(forward);
    CHECK(forward->keys);
    REQUIRE(forward->note);
    CHECK(forward->note(s) == "Also: Fly");
    s.reset(fly.name);
    CHECK(forward->note(s).empty());
}

TEST_CASE("ControllerBindings: free inputs held and pressed, by what they do")
{
    ControllerBindings c;
    CHECK(c.mainHand() == 1);
    CHECK(c.offHand() == 0);
    c.leftHanded = true;
    CHECK(c.mainHand() == 0);
    CHECK(c.offHand() == 1);

    c.buttons = {ButtonAction::Jump, ButtonAction::Fly, ButtonAction::Fly, ButtonAction::Nothing};
    using B = std::array<bool, kFreeButtons>;
    auto a = c.update(B{true, false, false, true});
    CHECK(a.isHeld(ButtonAction::Jump));
    CHECK(a.wasPressed(ButtonAction::Jump));
    CHECK_FALSE(a.isHeld(ButtonAction::Nothing)); // the grip, set to nothing
    a = c.update(B{true, true, false, false});
    CHECK(a.isHeld(ButtonAction::Jump));
    CHECK_FALSE(a.wasPressed(ButtonAction::Jump)); // still held
    CHECK(a.wasPressed(ButtonAction::Fly));
    // Fly on two inputs: the second going down while the first's held
    // isn't another press.
    a = c.update(B{false, true, true, false});
    CHECK(a.isHeld(ButtonAction::Fly));
    CHECK_FALSE(a.wasPressed(ButtonAction::Fly));
    a = c.update(B{});
    CHECK_FALSE(a.isHeld(ButtonAction::Fly));
    a = c.update(B{false, false, true, false});
    CHECK(a.wasPressed(ButtonAction::Fly));

    CHECK(buttonActionFrom("microphone") == ButtonAction::Microphone);
    CHECK(buttonActionFrom("nonsense") == ButtonAction::Nothing);
    for(const SettingChoice& choice : buttonActionChoices())
    {
        CHECK(buttonActionKey(buttonActionFrom(choice.value)) == choice.value);
    }
    CHECK(buttonActionChoices().size() == kButtonActions);
}
