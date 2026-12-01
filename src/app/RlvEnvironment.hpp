#pragma once

// RLV's @setenv_<name>:<value>=force and @getenv_<name>: the sky's settings
// by the names the specification gives them (those of the Windlight
// editor's sliders, in its ranges), onto and from a sky. Vectors take
// "r;g;b" (or "x;y;d"); their parts are <name>r, <name>g, <name>b and
// <name>i (the intensity: the largest part, the others scaled with it).
// "daytime", "reset" and "preset" aren't the sky's: they're Engine's.

#include "viewer/environment/Sky.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace viewer::rlv
{

// A name of one of the sky's settings (synonyms included).
bool isSkySetting(std::string_view name);
// Sets it; false if the name or the value isn't one.
bool applySkySetting(environment::SkySettings& sky, std::string_view name, std::string_view value);
// Several, in order (later ones win), the sun's position and east angle
// together after the rest.
void applySkySettings(environment::SkySettings& sky,
                      std::span<const std::pair<std::string, std::string>> settings);
// What it is now (nothing: not one we keep, such as the rainbow's).
std::optional<std::string> readSkySetting(const environment::SkySettings& sky,
                                          std::string_view name);

} // namespace viewer::rlv
