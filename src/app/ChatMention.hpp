#pragma once

// Whether something said names us: one of our names (first name, user
// name, display name) as a word of its own, any case. Names under three
// letters don't count (they'd be in too much that isn't about us).

#include <span>
#include <string>
#include <string_view>

namespace viewer
{

bool mentions(std::string_view text, std::span<const std::string> names);

} // namespace viewer
