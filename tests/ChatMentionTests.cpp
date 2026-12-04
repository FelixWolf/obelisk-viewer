#include "ChatMention.hpp"

#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace viewer;

TEST_CASE("Chat mentions: our names as words of their own, any case")
{
    const std::vector<std::string> names = {"Coyote", "coyote.enthusiast", "Yote", "Al"};
    CHECK(mentions("hey coyote, look", names));
    CHECK(mentions("COYOTE!", names));
    CHECK(mentions("thanks yote", names));
    CHECK(mentions("ping @coyote.enthusiast please", names));
    CHECK_FALSE(mentions("coyotes are dogs", names)); // part of another word
    CHECK_FALSE(mentions("peyote", names));
    CHECK_FALSE(mentions("al is here", names)); // too short to count
    CHECK_FALSE(mentions("", names));
    CHECK_FALSE(mentions("hi coyote", std::vector<std::string>{}));
    // Beside a character beyond ASCII: part of a word.
    CHECK_FALSE(mentions("coyoteé", names));
}
