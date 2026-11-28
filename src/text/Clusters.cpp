#include "viewer/text/Clusters.hpp"

#include <hb.h>

namespace viewer::text
{

namespace
{

constexpr char32_t kJoiner = 0x200D;

bool isMark(char32_t c)
{
    switch(hb_unicode_general_category(hb_unicode_funcs_get_default(), c))
    {
    case HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK:
    case HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK:
        return true;
    default:
        return false;
    }
}

bool isVariationSelector(char32_t c)
{
    return (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0100 && c <= 0xE01EF);
}

bool isSkinTone(char32_t c)
{
    return c >= 0x1F3FB && c <= 0x1F3FF;
}

bool isTag(char32_t c)
{
    return c >= 0xE0020 && c <= 0xE007F;
}

bool isRegionalIndicator(char32_t c)
{
    return c >= 0x1F1E6 && c <= 0x1F1FF;
}

} // namespace

std::vector<Cluster> clusters(std::u32string_view text)
{
    std::vector<Cluster> out;
    for(size_t i = 0; i < text.size(); i++)
    {
        const char32_t c = text[i];
        bool joins = false;
        if(!out.empty())
        {
            const Cluster& last = out.back();
            const char32_t previous = text[i - 1];
            const bool pairStarted =
                isRegionalIndicator(text[last.start]) && last.end - last.start == 1;
            joins = isMark(c) || isVariationSelector(c) || c == kJoiner || isSkinTone(c) ||
                    isTag(c) || previous == kJoiner || (pairStarted && isRegionalIndicator(c));
        }
        if(!joins)
        {
            out.push_back({i, i + 1, Presentation::Default});
            continue;
        }
        Cluster& cluster = out.back();
        cluster.end = i + 1;
        if(c == 0xFE0E)
        {
            cluster.presentation = Presentation::Text;
        }
        else if(c == 0xFE0F || c == 0x20E3 || isSkinTone(c) || c == kJoiner)
        {
            cluster.presentation = Presentation::Emoji;
        }
    }
    return out;
}

uint32_t scriptOf(char32_t codepoint)
{
    const hb_script_t script = hb_unicode_script(hb_unicode_funcs_get_default(), codepoint);
    if(script == HB_SCRIPT_COMMON || script == HB_SCRIPT_INHERITED || script == HB_SCRIPT_UNKNOWN)
    {
        return 0;
    }
    return static_cast<uint32_t>(script);
}

} // namespace viewer::text
