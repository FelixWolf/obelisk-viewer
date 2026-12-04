#include "Bindings.hpp"

#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <format>
#include <utility>

namespace viewer
{

namespace
{

constexpr std::array<KeyActionInfo, kKeyActions> kKeyActionInfo{{
    {KeyAction::Forward, "keys.forward", "Forward", "Walks (or flies) forward.", "W, Up"},
    {KeyAction::Back, "keys.back", "Back", "Walks backward.", "S, Down"},
    {KeyAction::Left, "keys.left", "Left", "Turns left (stepping sideways, steps left).",
     "A, Left"},
    {KeyAction::Right, "keys.right", "Right", "Turns right (stepping sideways, steps right).",
     "D, Right"},
    {KeyAction::Up, "keys.up", "Up", "Jumps; flying, goes up.", "E, PageUp"},
    {KeyAction::Down, "keys.down", "Down", "Crouches; flying, goes down.", "Q, C, PageDown"},
    {KeyAction::Sideways, "keys.sideways", "Step sideways",
     "Held: left and right step sideways instead of turning (and the free camera moves "
     "faster).",
     "Left Shift, Right Shift"},
    {KeyAction::Fly, "keys.fly", "Fly", "Starts or stops flying.", "Home"},
    {KeyAction::FirstPerson, "keys.first_person", "First person",
     "Switches between first and third person.", "M"},
    {KeyAction::Talk, "keys.talk", "Talk",
     "Turns the microphone on or off (with push to talk: on while held).", "V"},
    {KeyAction::MainMenu, "keys.main_menu", "Main menu", "Opens and closes the main menu.",
     "Escape"},
    {KeyAction::FreeCursor, "keys.free_cursor", "Free the cursor",
     "Held in first person: the cursor's let go of, to point and click with.", "Tab"},
    {KeyAction::Recenter, "keys.recenter", "Recenter (headset)",
     "Puts a headset's view where your head is now.", "R"},
    {KeyAction::Camera, "keys.camera", "Camera", "Takes out the camera, or puts it away.", "P"},
    {KeyAction::Shutter, "keys.shutter", "Take a photo",
     "The camera's shutter (once its timer's run, if it has one).", "PrintScreen"},
}};

constexpr std::array<std::pair<ButtonAction, std::string_view>, kButtonActions> kButtonKeys{{
    {ButtonAction::Nothing, "none"},
    {ButtonAction::Jump, "jump"},
    {ButtonAction::Crouch, "crouch"},
    {ButtonAction::Fly, "fly"},
    {ButtonAction::Microphone, "microphone"},
    {ButtonAction::MainMenu, "menu"},
    {ButtonAction::Recenter, "recenter"},
    {ButtonAction::StandUp, "stand"},
}};

std::string_view trimmed(std::string_view text)
{
    while(!text.empty() && (text.front() == ' ' || text.front() == '\t'))
    {
        text.remove_prefix(1);
    }
    while(!text.empty() && (text.back() == ' ' || text.back() == '\t'))
    {
        text.remove_suffix(1);
    }
    return text;
}

} // namespace

const std::array<KeyActionInfo, kKeyActions>& keyActions()
{
    return kKeyActionInfo;
}

const KeyActionInfo& keyAction(KeyAction action)
{
    return kKeyActionInfo[static_cast<size_t>(action)];
}

KeyBindings::KeyBindings()
{
    for(const KeyActionInfo& info : kKeyActionInfo)
    {
        keys_[static_cast<size_t>(info.action)] = parse(info.keys).value_or({});
    }
}

std::optional<std::vector<SDL_Scancode>> KeyBindings::parse(std::string_view text,
                                                            std::string* error)
{
    std::vector<SDL_Scancode> keys;
    while(!trimmed(text).empty())
    {
        const size_t comma = text.find(',');
        const std::string part(trimmed(text.substr(0, comma)));
        text = comma == std::string_view::npos ? std::string_view() : text.substr(comma + 1);
        if(part.empty())
        {
            continue;
        }
        const SDL_Scancode key = SDL_GetScancodeFromName(part.c_str());
        if(key == SDL_SCANCODE_UNKNOWN)
        {
            if(error)
            {
                *error = std::format("\"{}\" isn't a key.", part);
            }
            return std::nullopt;
        }
        if(std::ranges::find(keys, key) == keys.end())
        {
            keys.push_back(key);
        }
    }
    if(keys.size() > kMostKeys)
    {
        if(error)
        {
            *error = std::format("At most {} keys.", kMostKeys);
        }
        return std::nullopt;
    }
    return keys;
}

std::string KeyBindings::name(SDL_Scancode key)
{
    const char* name = SDL_GetScancodeName(key);
    return name ? std::string(name) : std::string();
}

std::string KeyBindings::format(const std::vector<SDL_Scancode>& keys)
{
    std::string text;
    for(SDL_Scancode key : keys)
    {
        const std::string n = name(key);
        if(n.empty())
        {
            continue;
        }
        text += text.empty() ? n : ", " + n;
    }
    return text;
}

KeyBindings KeyBindings::from(const Settings& settings)
{
    KeyBindings bindings;
    for(const KeyActionInfo& info : kKeyActionInfo)
    {
        const std::string text = settings.get(SettingKey<std::string>{info.setting});
        if(auto keys = parse(text))
        {
            bindings.set(info.action, std::move(*keys));
        }
    }
    return bindings;
}

void KeyBindings::set(KeyAction action, std::vector<SDL_Scancode> keys)
{
    keys_[static_cast<size_t>(action)] = std::move(keys);
}

const std::vector<SDL_Scancode>& KeyBindings::keys(KeyAction action) const
{
    return keys_[static_cast<size_t>(action)];
}

bool KeyBindings::is(KeyAction action, SDL_Scancode key) const
{
    return key != SDL_SCANCODE_UNKNOWN &&
           std::ranges::find(keys(action), key) != keys(action).end();
}

bool KeyBindings::held(KeyAction action, const bool* state) const
{
    return state && std::ranges::any_of(keys(action), [&](SDL_Scancode key) { return state[key]; });
}

std::vector<KeyAction> KeyBindings::sharing(KeyAction action) const
{
    std::vector<KeyAction> others;
    for(const KeyActionInfo& info : kKeyActionInfo)
    {
        if(info.action != action &&
           std::ranges::any_of(keys(action), [&](SDL_Scancode k) { return is(info.action, k); }))
        {
            others.push_back(info.action);
        }
    }
    return others;
}

std::string_view buttonActionKey(ButtonAction action)
{
    return kButtonKeys[static_cast<size_t>(action)].second;
}

ButtonAction buttonActionFrom(std::string_view key)
{
    for(const auto& [action, k] : kButtonKeys)
    {
        if(k == key)
        {
            return action;
        }
    }
    return ButtonAction::Nothing;
}

std::vector<SettingChoice> buttonActionChoices()
{
    return {{"none", "Nothing"},      {"jump", "Jump / up"},        {"crouch", "Crouch / down"},
            {"fly", "Fly"},           {"microphone", "Microphone"}, {"menu", "Main menu"},
            {"recenter", "Recenter"}, {"stand", "Stand / sit"}};
}

ControllerBindings::Actions ControllerBindings::update(const std::array<bool, kFreeButtons>& down)
{
    Actions out;
    for(size_t b = 0; b < kFreeButtons; b++)
    {
        if(down[b])
        {
            out.held[static_cast<size_t>(buttons[b])] = true;
        }
    }
    out.held[static_cast<size_t>(ButtonAction::Nothing)] = false;
    for(size_t a = 0; a < kButtonActions; a++)
    {
        out.pressed[a] = out.held[a] && !wasHeld_[a];
    }
    wasHeld_ = out.held;
    return out;
}

} // namespace viewer
