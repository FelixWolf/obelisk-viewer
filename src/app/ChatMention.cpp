#include "ChatMention.hpp"

#include <cctype>

namespace viewer
{

namespace
{

// A letter or digit (or a byte of a character beyond ASCII): part of a
// word, so a name beside one isn't a word of its own.
bool wordy(char c)
{
    const auto u = static_cast<unsigned char>(c);
    return u >= 0x80 || std::isalnum(u) != 0;
}

char lower(char c)
{
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

} // namespace

bool mentions(std::string_view text, std::span<const std::string> names)
{
    for(const std::string& name : names)
    {
        if(name.size() < 3 || name.size() > text.size())
        {
            continue;
        }
        for(size_t at = 0; at + name.size() <= text.size(); at++)
        {
            bool same = true;
            for(size_t i = 0; i < name.size() && same; i++)
            {
                same = lower(text[at + i]) == lower(name[i]);
            }
            if(!same)
            {
                continue;
            }
            const bool before = at > 0 && wordy(text[at - 1]);
            const bool after = at + name.size() < text.size() && wordy(text[at + name.size()]);
            if(!before && !after)
            {
                return true;
            }
        }
    }
    return false;
}

} // namespace viewer
