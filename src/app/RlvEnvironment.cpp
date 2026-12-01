#include "RlvEnvironment.hpp"

#include "Rlv.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <functional>
#include <span>
#include <vector>

namespace viewer::rlv
{

namespace
{

using environment::SkySettings;

std::optional<float> number(std::string_view text)
{
    float v = 0.0f;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if(ec != std::errc() || end != text.data() + text.size() || !std::isfinite(v))
    {
        return std::nullopt;
    }
    return v;
}

std::string text(float v)
{
    std::array<char, 32> buffer{};
    const auto [end, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), v);
    return ec == std::errc() ? std::string(buffer.data(), end) : std::string("0");
}

// "a;b;c" (or fewer parts).
template <size_t N>
std::optional<std::array<float, N>> numbers(std::string_view value)
{
    std::array<float, N> out{};
    for(size_t i = 0; i < N; i++)
    {
        const size_t end = i + 1 < N ? value.find(';') : value.size();
        if(end == std::string_view::npos)
        {
            return std::nullopt;
        }
        const auto v = number(value.substr(0, end));
        if(!v)
        {
            return std::nullopt;
        }
        out[i] = *v;
        value.remove_prefix(i + 1 < N ? end + 1 : end);
    }
    return out;
}

// The settings with parts: a color's r, g, b and intensity, a cloud
// layer's x, y and density, the scroll's x and y.
enum class Parts
{
    Color,  // r g b i
    Cloud,  // x y d
    Scroll, // x y
};

struct Vector
{
    std::string_view name;
    Parts parts;
    std::function<float*(SkySettings&)> at; // its first part (the rest follow)
};

const std::array kVectors{
    Vector{"ambient", Parts::Color, [](SkySettings& s) { return &s.ambient.x; }},
    Vector{"bluedensity", Parts::Color, [](SkySettings& s) { return &s.blueDensity.x; }},
    Vector{"bluehorizon", Parts::Color, [](SkySettings& s) { return &s.blueHorizon.x; }},
    Vector{"cloudcolor", Parts::Color, [](SkySettings& s) { return &s.cloudColor.x; }},
    Vector{"sunmooncolor", Parts::Color, [](SkySettings& s) { return &s.sunlightColor.x; }},
    Vector{"cloud", Parts::Cloud, [](SkySettings& s) { return &s.cloudPosDensity1.x; }},
    Vector{"clouddetail", Parts::Cloud, [](SkySettings& s) { return &s.cloudPosDensity2.x; }},
    Vector{"cloudscroll", Parts::Scroll, [](SkySettings& s) { return &s.cloudScrollRate.x; }},
};

// Single numbers: as the editor's slider shows it, and back.
struct Scalar
{
    std::string_view name;
    std::function<void(SkySettings&, float)> set;
    std::function<float(const SkySettings&)> get;
};

// Where the sun (or moon) is, as an azimuth (from east, counter-clockwise)
// and an elevation, and the rotation of +X (east) that puts it there.
glm::quat placed(float azimuth, float elevation)
{
    return glm::angleAxis(azimuth, glm::vec3(0.0f, 0.0f, 1.0f)) *
           glm::angleAxis(-elevation, glm::vec3(0.0f, 1.0f, 0.0f));
}
glm::vec3 direction(const glm::quat& rotation)
{
    return rotation * glm::vec3(1.0f, 0.0f, 0.0f);
}
float azimuthOf(const glm::quat& rotation)
{
    const glm::vec3 d = direction(rotation);
    float a = std::atan2(d.y, d.x);
    return a < 0.0f ? a + glm::two_pi<float>() : a;
}
float elevationOf(const glm::quat& rotation)
{
    return std::asin(std::clamp(direction(rotation).z, -1.0f, 1.0f));
}

const std::array kScalars{
    Scalar{"cloudcoverage", [](SkySettings& s, float v) { s.cloudShadow = v; },
           [](const SkySettings& s) { return s.cloudShadow; }},
    Scalar{"cloudscale", [](SkySettings& s, float v) { s.cloudScale = v; },
           [](const SkySettings& s) { return s.cloudScale; }},
    Scalar{"cloudvariance", [](SkySettings& s, float v) { s.cloudVariance = v; },
           [](const SkySettings& s) { return s.cloudVariance; }},
    // The editor shows the density multiplier a thousand times over.
    Scalar{"densitymultiplier", [](SkySettings& s, float v) { s.densityMultiplier = v / 1000.0f; },
           [](const SkySettings& s) { return s.densityMultiplier * 1000.0f; }},
    Scalar{"distancemultiplier", [](SkySettings& s, float v) { s.distanceMultiplier = v; },
           [](const SkySettings& s) { return s.distanceMultiplier; }},
    Scalar{"hazedensity", [](SkySettings& s, float v) { s.hazeDensity = v; },
           [](const SkySettings& s) { return s.hazeDensity; }},
    Scalar{"hazehorizon", [](SkySettings& s, float v) { s.hazeHorizon = v; },
           [](const SkySettings& s) { return s.hazeHorizon; }},
    Scalar{"maxaltitude", [](SkySettings& s, float v) { s.maxY = v; },
           [](const SkySettings& s) { return s.maxY; }},
    Scalar{"moonbrightness", [](SkySettings& s, float v) { s.moonBrightness = v; },
           [](const SkySettings& s) { return s.moonBrightness; }},
    Scalar{"moonscale", [](SkySettings& s, float v) { s.moonScale = v; },
           [](const SkySettings& s) { return s.moonScale; }},
    Scalar{"sunscale", [](SkySettings& s, float v) { s.sunScale = v; },
           [](const SkySettings& s) { return s.sunScale; }},
    Scalar{"scenegamma", [](SkySettings& s, float v) { s.gamma = v; },
           [](const SkySettings& s) { return s.gamma; }},
    // The editor's 0..2 is a quarter of a thousandth of the settings'.
    Scalar{"starbrightness", [](SkySettings& s, float v) { s.starBrightness = v * 250.0f; },
           [](const SkySettings& s) { return s.starBrightness / 250.0f; }},
    // The sun's glow, as the editor shows its size and focus.
    Scalar{"sunglowsize", [](SkySettings& s, float v) { s.glow.x = (2.0f - v) * 20.0f; },
           [](const SkySettings& s) { return 2.0f - s.glow.x / 20.0f; }},
    Scalar{"sunglowfocus", [](SkySettings& s, float v) { s.glow.z = -v * 5.0f; },
           [](const SkySettings& s) { return -s.glow.z / 5.0f; }},
    Scalar{"sunazim",
           [](SkySettings& s, float v) { s.sunRotation = placed(v, elevationOf(s.sunRotation)); },
           [](const SkySettings& s) { return azimuthOf(s.sunRotation); }},
    Scalar{"sunelev",
           [](SkySettings& s, float v) { s.sunRotation = placed(azimuthOf(s.sunRotation), v); },
           [](const SkySettings& s) { return elevationOf(s.sunRotation); }},
    Scalar{"moonazim",
           [](SkySettings& s, float v) { s.moonRotation = placed(v, elevationOf(s.moonRotation)); },
           [](const SkySettings& s) { return azimuthOf(s.moonRotation); }},
    Scalar{"moonelev",
           [](SkySettings& s, float v) { s.moonRotation = placed(azimuthOf(s.moonRotation), v); },
           [](const SkySettings& s) { return elevationOf(s.moonRotation); }},
    // The editor's sun and moon (applySkySettings puts them together):
    // how far round its circle the sun is (0 rising, 0.25 overhead, 0.5
    // setting), and how far that circle is turned from east (0..1 of a
    // turn). Read back from where the sun is.
    Scalar{"sunmoonposition", [](SkySettings&, float) {},
           [](const SkySettings& s)
           {
               const glm::vec3 d = direction(s.sunRotation);
               const float a = std::atan2(d.z, glm::length(glm::vec2(d)));
               return (a < 0.0f ? a + glm::two_pi<float>() : a) / glm::two_pi<float>();
           }},
    Scalar{"eastangle", [](SkySettings&, float) {},
           [](const SkySettings& s) { return azimuthOf(s.sunRotation) / glm::two_pi<float>(); }},
};

// The textures.
struct Image
{
    std::string_view name;
    std::function<Uuid&(SkySettings&)> at;
};
const std::array kImages{
    Image{"cloudimage", [](SkySettings& s) -> Uuid& { return s.cloudTexture; }},
    Image{"sunimage", [](SkySettings& s) -> Uuid& { return s.sunTexture; }},
    Image{"moonimage", [](SkySettings& s) -> Uuid& { return s.moonTexture; }},
};

// Accepted, but ours has no rainbow or halo to set.
constexpr std::array<std::string_view, 3> kIgnored{"dropletradius", "icelevel", "moisturelevel"};

// The specification's synonyms (and its misspelling), as the names above.
std::string canonical(std::string_view name)
{
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 8> kSynonyms{{
        {"suntexture", "sunimage"},
        {"sunazimuth", "sunazim"},
        {"sunelevation", "sunelev"},
        {"moontexture", "moonimage"},
        {"moonazimuth", "moonazim"},
        {"moonelevation", "moonelev"},
        {"moonnbrightness", "moonbrightness"},
        {"sunlightcolor", "sunmooncolor"},
    }};
    std::string n = lowerCase(name);
    for(const auto& [from, to] : kSynonyms)
    {
        // Parts too: "sunlightcolorr" is "sunmooncolorr".
        if(n.starts_with(from) && n.size() <= from.size() + 1)
        {
            return std::string(to) + n.substr(from.size());
        }
    }
    return n;
}

// A vector and which part of it ('\0': all of it).
std::optional<std::pair<const Vector*, char>> vectorOf(std::string_view name)
{
    for(const Vector& v : kVectors)
    {
        if(name == v.name)
        {
            return std::pair{&v, '\0'};
        }
        if(name.size() == v.name.size() + 1 && name.starts_with(v.name))
        {
            const char part = name.back();
            const std::string_view parts = v.parts == Parts::Color   ? "rgbi"
                                           : v.parts == Parts::Cloud ? "xyd"
                                                                     : "xy";
            if(parts.find(part) != std::string_view::npos)
            {
                return std::pair{&v, part};
            }
        }
    }
    return std::nullopt;
}

int partIndex(char part)
{
    switch(part)
    {
    case 'r':
    case 'x':
        return 0;
    case 'g':
    case 'y':
        return 1;
    default:
        return 2; // b, d
    }
}

} // namespace

bool isSkySetting(std::string_view name)
{
    const std::string n = canonical(name);
    return vectorOf(n) ||
           std::ranges::any_of(kScalars, [&](const Scalar& s) { return s.name == n; }) ||
           std::ranges::any_of(kImages, [&](const Image& i) { return i.name == n; }) ||
           std::ranges::find(kIgnored, std::string_view(n)) != kIgnored.end();
}

bool applySkySetting(SkySettings& sky, std::string_view name, std::string_view value)
{
    const std::string n = canonical(name);
    if(const auto vector = vectorOf(n))
    {
        const auto& [v, part] = *vector;
        float* at = v->at(sky);
        const size_t size = v->parts == Parts::Scroll ? 2 : 3;
        if(part == '\0')
        {
            if(size == 2)
            {
                const auto xy = numbers<2>(value);
                if(!xy)
                {
                    return false;
                }
                at[0] = (*xy)[0];
                at[1] = (*xy)[1];
                return true;
            }
            const auto xyz = numbers<3>(value);
            if(!xyz)
            {
                return false;
            }
            std::copy(xyz->begin(), xyz->end(), at);
            return true;
        }
        const auto f = number(value);
        if(!f)
        {
            return false;
        }
        if(part == 'i')
        {
            // The color scaled so its largest part is this.
            const float largest = std::max({at[0], at[1], at[2]});
            for(size_t i = 0; i < 3; i++)
            {
                at[i] = largest > 0.0f ? at[i] / largest * *f : *f;
            }
            return true;
        }
        at[partIndex(part)] = *f;
        return true;
    }
    for(const Scalar& s : kScalars)
    {
        if(s.name == n)
        {
            const auto f = number(value);
            if(!f)
            {
                return false;
            }
            s.set(sky, *f);
            return true;
        }
    }
    for(const Image& i : kImages)
    {
        if(i.name == n)
        {
            const auto id = Uuid::parse(value);
            if(!id)
            {
                return false;
            }
            i.at(sky) = *id;
            return true;
        }
    }
    return std::ranges::find(kIgnored, std::string_view(n)) != kIgnored.end();
}

void applySkySettings(SkySettings& sky,
                      std::span<const std::pair<std::string, std::string>> settings)
{
    std::optional<float> position;
    std::optional<float> east;
    for(const auto& [name, value] : settings)
    {
        const std::string n = canonical(name);
        if(n == "sunmoonposition")
        {
            position = number(value);
        }
        else if(n == "eastangle")
        {
            east = number(value);
        }
        else
        {
            applySkySetting(sky, n, value);
        }
    }
    if(position)
    {
        // Round a circle from the east (turned by the east angle), the
        // moon opposite.
        const float turn = east.value_or(0.0f) * glm::two_pi<float>();
        sky.sunRotation =
            glm::angleAxis(turn, glm::vec3(0.0f, 0.0f, 1.0f)) *
            glm::angleAxis(-*position * glm::two_pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
        sky.moonRotation =
            sky.sunRotation * glm::angleAxis(glm::pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
    }
    else if(east)
    {
        // The sun and moon where they are, their circle turned.
        const glm::quat about =
            glm::angleAxis(*east * glm::two_pi<float>(), glm::vec3(0.0f, 0.0f, 1.0f));
        sky.sunRotation = about * sky.sunRotation;
        sky.moonRotation = about * sky.moonRotation;
    }
}

std::optional<std::string> readSkySetting(const SkySettings& sky, std::string_view name)
{
    const std::string n = canonical(name);
    SkySettings copy = sky; // the accessors take it to change
    if(const auto vector = vectorOf(n))
    {
        const auto& [v, part] = *vector;
        const float* at = v->at(copy);
        if(part == '\0')
        {
            return v->parts == Parts::Scroll
                       ? std::format("{};{}", text(at[0]), text(at[1]))
                       : std::format("{};{};{}", text(at[0]), text(at[1]), text(at[2]));
        }
        if(part == 'i')
        {
            return text(std::max({at[0], at[1], at[2]}));
        }
        return text(at[partIndex(part)]);
    }
    for(const Scalar& s : kScalars)
    {
        if(s.name == n)
        {
            return text(s.get(sky));
        }
    }
    for(const Image& i : kImages)
    {
        if(i.name == n)
        {
            return i.at(copy).toString();
        }
    }
    return std::nullopt;
}

} // namespace viewer::rlv
