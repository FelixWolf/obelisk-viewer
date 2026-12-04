#pragma once

// What the keys and the controllers' buttons do.
//
// Keys: each action (KeyAction) has up to kMostKeys keys, kept as a setting
// each ("keys.forward": "W, Up"), by SDL's names for them. Held ones (walking)
// are read from the keyboard's state; pressed ones (flying, first person)
// from key events.
//
// Controllers: a fixed layout (the main hand's stick turns, jumps and
// crouches, its trigger presses, its grip turns what it holds, its menu
// button opens the menus; the off hand's stick walks, its menu button is the
// microphone's), the main hand the right or the left; and the inputs that
// leaves free (FreeButton) each doing one of a few things (ButtonAction).

#include "Settings.hpp"

#include <SDL3/SDL_scancode.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace viewer
{

enum class KeyAction : uint8_t
{
    Forward,
    Back,
    Left,
    Right,
    Up,
    Down,
    Sideways, // held: left and right step sideways (and the free camera's faster)
    Fly,
    FirstPerson,
    Talk,
    MainMenu,
    FreeCursor, // held: the cursor let go of in first person
    Recenter,   // a headset's view
    Camera,     // the snapshot camera out or put away
    Shutter,    // its photo taken
};
inline constexpr size_t kKeyActions = 15;

struct KeyActionInfo
{
    KeyAction action;
    std::string_view setting; // "keys.forward"
    std::string_view label;
    std::string_view description;
    std::string_view keys; // the default, as KeyBindings::format writes it
};
// Every action, in the order the Settings tab shows them.
const std::array<KeyActionInfo, kKeyActions>& keyActions();
const KeyActionInfo& keyAction(KeyAction action);

class KeyBindings
{
public:
    static constexpr size_t kMostKeys = 3;

    KeyBindings(); // the defaults

    // "W, Up": keys by SDL's names (any case), comma separated; empty: none.
    // Nothing if a name isn't a key's or there are too many (`error` says
    // which). A key twice counts once.
    static std::optional<std::vector<SDL_Scancode>> parse(std::string_view text,
                                                          std::string* error = nullptr);
    static std::string format(const std::vector<SDL_Scancode>& keys);
    // A key's name as parse takes it ("" for none).
    static std::string name(SDL_Scancode key);

    // From the settings (an unreadable one: its default).
    static KeyBindings from(const Settings& settings);

    void set(KeyAction action, std::vector<SDL_Scancode> keys);
    const std::vector<SDL_Scancode>& keys(KeyAction action) const;
    bool is(KeyAction action, SDL_Scancode key) const;
    // Any of its keys down, in SDL_GetKeyboardState's array.
    bool held(KeyAction action, const bool* state) const;
    // The other actions with a key of this one's.
    std::vector<KeyAction> sharing(KeyAction action) const;

private:
    std::array<std::vector<SDL_Scancode>, kKeyActions> keys_;
};

enum class ButtonAction : uint8_t
{
    Nothing,
    Jump,   // held: up (flying, rises)
    Crouch, // held: down (flying, sinks)
    Fly,    // pressed: flying or not
    Microphone,
    MainMenu,
    Recenter,
    StandUp, // pressed: stands up, or sits on the ground
};
inline constexpr size_t kButtonActions = 8;

// As a setting's choice ("jump"), and back (anything else: Nothing).
std::string_view buttonActionKey(ButtonAction action);
ButtonAction buttonActionFrom(std::string_view key);
std::vector<SettingChoice> buttonActionChoices();

// The inputs the layout leaves free.
enum class FreeButton : uint8_t
{
    A,             // the right controller's primary button
    X,             // the left controller's
    OffStickClick, // the off hand's stick, clicked
    OffGrip,       // the off hand's grip
};
inline constexpr size_t kFreeButtons = 4;

class ControllerBindings
{
public:
    bool leftHanded = false;
    std::array<ButtonAction, kFreeButtons> buttons{}; // all Nothing

    // The hands (0 left, 1 right): the one that points and turns, and the
    // one that walks.
    size_t mainHand() const { return leftHanded ? 0 : 1; }
    size_t offHand() const { return leftHanded ? 1 : 0; }

    // A frame: whether each free input is down. What's held now (each
    // action, by any input it's on), and what was pressed this frame.
    struct Actions
    {
        std::array<bool, kButtonActions> held{};
        std::array<bool, kButtonActions> pressed{};
        bool isHeld(ButtonAction a) const { return held[static_cast<size_t>(a)]; }
        bool wasPressed(ButtonAction a) const { return pressed[static_cast<size_t>(a)]; }
    };
    Actions update(const std::array<bool, kFreeButtons>& down);

private:
    std::array<bool, kButtonActions> wasHeld_{};
};

} // namespace viewer
