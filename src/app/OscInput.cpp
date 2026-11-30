#include "OscInput.hpp"

#include <algorithm>
#include <cmath>

#include <glm/glm.hpp>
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
    const std::vector<net::osc::Argument> args = net::osc::flattened(message.arguments);

    if(address == "/obelisk/chat")
    {
        const int32_t* channel = args.size() == 2 ? std::get_if<int32_t>(&args[0]) : nullptr;
        const std::string* text = args.size() == 2 ? std::get_if<std::string>(&args[1]) : nullptr;
        if(!channel || !text)
        {
            return false;
        }
        channelChat_.push_back({*channel, *text});
        return true;
    }
    if(address == "/obelisk/typing")
    {
        const std::optional<bool> on = args.empty() ? std::nullopt : flag(args[0]);
        if(!on)
        {
            return false;
        }
        typing_ = *on;
        return true;
    }
    if(address.starts_with("/avatar/"))
    {
        return handleAvatar(address, args);
    }
    if(address.starts_with("/tracking/eye/"))
    {
        return handleEyes(address, args);
    }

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

bool OscInput::handleAvatar(std::string_view address, std::span<const net::osc::Argument> args)
{
    // Asking for a value: no arguments.
    if(address == "/avatar/global" || address == "/avatar/position" ||
       address == "/avatar/rotation" || address == "/avatar/region")
    {
        if(!args.empty())
        {
            return false; // only read
        }
        requests_.emplace_back(address);
        return true;
    }

    constexpr std::string_view kGesture = "/avatar/gesture/";
    if(address.starts_with(kGesture))
    {
        const std::string_view name = address.substr(kGesture.size());
        if(name.empty())
        {
            return false;
        }
        if(args.empty())
        {
            requests_.emplace_back(address);
            return true;
        }
        const std::optional<bool> down = flag(args[0]);
        if(!down)
        {
            return false;
        }
        gestures_.push_back({std::string(name), *down});
        return true;
    }

    constexpr std::string_view kBone = "/avatar/bone/";
    if(!address.starts_with(kBone))
    {
        return false;
    }
    const std::string_view rest = address.substr(kBone.size());
    const size_t slash = rest.rfind('/');
    if(slash == std::string_view::npos || slash == 0)
    {
        return false;
    }
    const std::string name(rest.substr(0, slash));
    const std::string_view what = rest.substr(slash + 1);
    if(what != "position" && what != "rotation" && what != "ik")
    {
        return false;
    }
    if(args.empty())
    {
        if(what == "ik")
        {
            return false; // nothing to answer
        }
        requests_.emplace_back(address);
        return true;
    }

    // Numbers from `at` on: `count` of them, or nothing.
    auto numbers = [&](size_t at, size_t count) -> std::optional<std::vector<float>>
    {
        if(args.size() < at + count)
        {
            return std::nullopt;
        }
        std::vector<float> out;
        for(size_t i = at; i < at + count; i++)
        {
            const auto n = number(args[i]);
            if(!n || std::holds_alternative<bool>(args[i]))
            {
                return std::nullopt;
            }
            out.push_back(*n);
        }
        return out;
    };
    auto quaternion = [](const std::vector<float>& v) -> std::optional<glm::quat>
    {
        const glm::quat q(v[3], v[0], v[1], v[2]); // sent x, y, z, w
        const float length = glm::length(q);
        if(!(length > 1e-6f))
        {
            return std::nullopt;
        }
        return q / length;
    };

    const bool nil = args.size() == 1 && std::holds_alternative<net::osc::Nil>(args[0]);
    Bone& bone = bones_[name];
    bool ok = true;
    if(what == "position")
    {
        if(nil)
        {
            bone.position.reset();
        }
        else if(const auto v = numbers(0, 3); v && args.size() == 3)
        {
            bone.position = glm::vec3((*v)[0], (*v)[1], (*v)[2]);
        }
        else
        {
            ok = false;
        }
    }
    else if(what == "rotation")
    {
        const auto v = nil ? std::nullopt : numbers(0, 4);
        const auto q = v && args.size() == 4 ? quaternion(*v) : std::nullopt;
        if(nil)
        {
            bone.rotation.reset();
        }
        else if(q)
        {
            bone.rotation = *q;
        }
        else
        {
            ok = false;
        }
    }
    else if(nil)
    {
        bone.ik.reset();
    }
    else
    {
        // A chain length, a position, and a rotation or not.
        const auto length = number(args[0]);
        const auto position = numbers(1, 3);
        const auto turn = args.size() == 8 ? numbers(4, 4) : std::nullopt;
        const auto q = turn ? quaternion(*turn) : std::nullopt;
        if(!length || std::holds_alternative<bool>(args[0]) || *length < 1.0f || *length > 64.0f ||
           !position || (args.size() != 4 && !q))
        {
            ok = false;
        }
        else
        {
            bone.ik = Bone::Ik{static_cast<int>(*length),
                               glm::vec3((*position)[0], (*position)[1], (*position)[2]), q};
        }
    }
    if(bone.empty())
    {
        bones_.erase(name);
    }
    return ok;
}

bool OscInput::handleEyes(std::string_view address, std::span<const net::osc::Argument> args)
{
    const std::string_view name = address.substr(std::string_view("/tracking/eye/").size());
    // The numbers, if that's all there is and there are `count` of them.
    auto numbers = [&](size_t count) -> std::optional<std::vector<float>>
    {
        if(args.size() != count)
        {
            return std::nullopt;
        }
        std::vector<float> out;
        for(const net::osc::Argument& a : args)
        {
            const auto n = number(a);
            if(!n || std::holds_alternative<bool>(a))
            {
                return std::nullopt;
            }
            out.push_back(*n);
        }
        return out;
    };
    // Pitch down and yaw right (degrees) as a direction: +X forward, +Y
    // left, +Z up.
    auto fromPitchYaw = [](float pitch, float yaw)
    {
        const float p = glm::radians(pitch);
        const float y = glm::radians(yaw);
        return glm::vec3(std::cos(p) * std::cos(y), -std::cos(p) * std::sin(y), -std::sin(p));
    };
    // Unity's (+X right, +Y up, +Z forward) as ours; nothing if it's no
    // direction.
    auto fromUnity = [](float x, float y, float z) -> std::optional<glm::vec3>
    {
        const glm::vec3 v(z, -x, y);
        return glm::length(v) > 1e-4f ? std::optional(v) : std::nullopt;
    };

    if(name == "EyesClosedAmount")
    {
        const auto v = numbers(1);
        if(!v)
        {
            return false;
        }
        // Not limited to 0..1: past 1 turns mesh heads' lids further (to
        // shut heads whose lids need it), below 0 opens them wider.
        eyesClosed_ = (*v)[0];
        eyesClosedCount_++;
        return true;
    }

    Gaze g;
    if(name == "CenterPitchYaw" || name == "CenterPitchYawDist")
    {
        const bool withDistance = name == "CenterPitchYawDist";
        const auto v = numbers(withDistance ? 3 : 2);
        if(!v)
        {
            return false;
        }
        g.left = g.right = fromPitchYaw((*v)[0], (*v)[1]);
        if(withDistance && (*v)[2] > 0.0f)
        {
            g.distance = (*v)[2];
        }
    }
    else if(name == "CenterVec" || name == "CenterVecFull")
    {
        const auto v = numbers(3);
        const auto d = v ? fromUnity((*v)[0], (*v)[1], (*v)[2]) : std::nullopt;
        if(!d)
        {
            return false;
        }
        g.left = g.right = glm::normalize(*d);
        if(name == "CenterVecFull")
        {
            g.distance = glm::length(*d);
        }
    }
    else if(name == "LeftRightPitchYaw")
    {
        const auto v = numbers(4);
        if(!v)
        {
            return false;
        }
        g.left = fromPitchYaw((*v)[0], (*v)[1]);
        g.right = fromPitchYaw((*v)[2], (*v)[3]);
    }
    else if(name == "LeftRightVec")
    {
        const auto v = numbers(6);
        const auto l = v ? fromUnity((*v)[0], (*v)[1], (*v)[2]) : std::nullopt;
        const auto r = v ? fromUnity((*v)[3], (*v)[4], (*v)[5]) : std::nullopt;
        if(!l || !r)
        {
            return false;
        }
        g.left = glm::normalize(*l);
        g.right = glm::normalize(*r);
    }
    else
    {
        return false;
    }
    gaze_ = g;
    gazeCount_++;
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
