#include "OscInput.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace viewer
{

namespace
{

// An argument as a number: ints, floats and true/false (nothing for
// anything else).
std::optional<float> number(const net::osc::Argument& a)
{
    if(const auto* i = std::get_if<int32_t>(&a))
    {
        return static_cast<float>(*i);
    }
    if(const auto* f = std::get_if<float>(&a))
    {
        return std::isfinite(*f) ? std::optional(*f) : std::nullopt;
    }
    if(const auto* b = std::get_if<bool>(&a))
    {
        return *b ? 1.0f : 0.0f;
    }
    return std::nullopt;
}

std::optional<bool> flag(const net::osc::Argument& a)
{
    const auto n = number(a);
    return n ? std::optional(*n >= 0.5f) : std::nullopt;
}

} // namespace

bool OscInput::handle(const net::osc::Message& message)
{
    const std::string_view address = message.address;
    const auto& args = message.arguments;

    if(address == "/chatbox/input")
    {
        const std::string* text = args.empty() ? nullptr : std::get_if<std::string>(&args[0]);
        if(!text)
        {
            return false;
        }
        // The notification sound (a third argument) has nothing here to
        // play.
        const std::optional<bool> send = args.size() > 1 ? flag(args[1]) : std::nullopt;
        chat_.push_back({*text, send.value_or(false)});
        return true;
    }
    if(address == "/chatbox/typing")
    {
        const std::optional<bool> on = args.empty() ? std::nullopt : flag(args[0]);
        if(!on)
        {
            return false;
        }
        typing_ = *on;
        return true;
    }

    constexpr std::string_view kInput = "/input/";
    if(!address.starts_with(kInput) || args.empty())
    {
        return false;
    }
    const std::string_view name = address.substr(kInput.size());
    const std::optional<float> value = number(args[0]);
    if(!value)
    {
        return false;
    }
    const float axis = std::clamp(*value, -1.0f, 1.0f);
    const bool down = *value >= 0.5f;

    // A button going from 0 to 1 counts once.
    auto press = [&](bool& held, int& count, int step)
    {
        if(down && !held)
        {
            count += step;
        }
        held = down;
    };

    if(name == "Vertical")
    {
        vertical_ = axis;
    }
    else if(name == "Horizontal")
    {
        horizontal_ = axis;
    }
    else if(name == "LookHorizontal")
    {
        lookHorizontal_ = axis;
    }
    else if(name == "MoveForward")
    {
        moveForward_ = down;
    }
    else if(name == "MoveBackward")
    {
        moveBackward_ = down;
    }
    else if(name == "MoveLeft")
    {
        moveLeft_ = down;
    }
    else if(name == "MoveRight")
    {
        moveRight_ = down;
    }
    else if(name == "LookLeft")
    {
        lookLeft_ = down;
    }
    else if(name == "LookRight")
    {
        lookRight_ = down;
    }
    else if(name == "Jump")
    {
        jump_ = down;
    }
    else if(name == "Run")
    {
        run_ = down;
    }
    else if(name == "ComfortLeft")
    {
        press(comfortLeft_, snapTurns_, -1);
    }
    else if(name == "ComfortRight")
    {
        press(comfortRight_, snapTurns_, 1);
    }
    else if(name == "Voice")
    {
        press(voice_, voicePresses_, 1);
    }
    else if(name == "QuickMenuToggleLeft")
    {
        press(menuLeft_, menuToggles_, 1);
    }
    else if(name == "QuickMenuToggleRight")
    {
        press(menuRight_, menuToggles_, 1);
    }
    else
    {
        return false;
    }
    return true;
}

void OscInput::clear()
{
    *this = OscInput{};
}

glm::vec2 OscInput::move() const
{
    const float forward = vertical_ + (moveForward_ ? 1.0f : 0.0f) - (moveBackward_ ? 1.0f : 0.0f);
    const float right = horizontal_ + (moveRight_ ? 1.0f : 0.0f) - (moveLeft_ ? 1.0f : 0.0f);
    return {std::clamp(right, -1.0f, 1.0f), std::clamp(forward, -1.0f, 1.0f)};
}

float OscInput::turn() const
{
    const float t = lookHorizontal_ + (lookRight_ ? 1.0f : 0.0f) - (lookLeft_ ? 1.0f : 0.0f);
    return std::clamp(t, -1.0f, 1.0f);
}

} // namespace viewer
