#include "TextLinks.hpp"

#include <RmlUi/Core/Event.h>

#include <algorithm>
#include <charconv>
#include <limits>

namespace viewer
{

namespace
{

char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool startsWithNoCase(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() &&
           std::equal(prefix.begin(), prefix.end(), text.begin(),
                      [](char a, char b) { return lower(a) == lower(b); });
}

size_t findNoCase(std::string_view text, std::string_view what, size_t from)
{
    for(size_t i = from; i + what.size() <= text.size(); ++i)
    {
        if(startsWithNoCase(text.substr(i), what))
        {
            return i;
        }
    }
    return std::string_view::npos;
}

bool space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

bool wordChar(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

constexpr std::string_view kSchemes[] = {"https://", "http://", "secondlife://"};

// The scheme a link starts with ("" if none).
std::string_view schemeAt(std::string_view text)
{
    for(std::string_view scheme : kSchemes)
    {
        if(startsWithNoCase(text, scheme))
        {
            return scheme;
        }
    }
    return {};
}

// %xx decoded ("+" kept: paths, as LLURI::unescape).
std::string unescape(std::string_view s)
{
    auto hex = [](char c)
    {
        return c >= '0' && c <= '9'   ? c - '0'
               : c >= 'a' && c <= 'f' ? c - 'a' + 10
               : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                      : -1;
    };
    std::string out;
    out.reserve(s.size());
    for(size_t i = 0; i < s.size(); ++i)
    {
        if(s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0)
        {
            out.push_back(static_cast<char>(hex(s[i + 1]) * 16 + hex(s[i + 2])));
            i += 2;
        }
        else
        {
            out.push_back(s[i]);
        }
    }
    return out;
}

// The parts of a path ("a/b//c/" is a, b, c).
std::vector<std::string_view> pathParts(std::string_view path)
{
    std::vector<std::string_view> parts;
    while(!path.empty())
    {
        const size_t slash = path.find('/');
        const std::string_view part = path.substr(0, slash);
        if(!part.empty())
        {
            parts.push_back(part);
        }
        if(slash == std::string_view::npos)
        {
            break;
        }
        path.remove_prefix(slash + 1);
    }
    return parts;
}

std::string_view withoutQuery(std::string_view url)
{
    return url.substr(0, std::min(url.find('?'), url.find('#')));
}

bool number(std::string_view s)
{
    if(!s.empty() && s.front() == '-')
    {
        s.remove_prefix(1);
    }
    return !s.empty() &&
           std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// "Region (x,y,z)" from "Region/x/y/z" (escaped), as LLUrlEntryPlace
// labels them; empty if it isn't a place.
std::string placeLabel(std::string_view where)
{
    const auto parts = pathParts(withoutQuery(where));
    if(parts.empty() || parts.size() > 4 ||
       !std::all_of(parts.begin() + 1, parts.end(), [](std::string_view p) { return number(p); }))
    {
        return {};
    }
    std::string label = unescape(parts[0]);
    if(parts.size() > 1)
    {
        label += " (";
        for(size_t i = 1; i < parts.size(); ++i)
        {
            label += (i > 1 ? "," : "");
            label += parts[i];
        }
        label += ")";
    }
    return label;
}

// What's after "secondlife:///app/" (empty if it isn't an app link).
std::string_view appPath(std::string_view url)
{
    constexpr std::string_view kApp = "secondlife:///app/";
    return startsWithNoCase(url, kApp) ? url.substr(kApp.size()) : std::string_view();
}

// The place in a maps.secondlife.com or slurl.com link ("Region/x/y/z").
std::optional<std::string_view> mapPlace(std::string_view url)
{
    for(std::string_view host : {"maps.secondlife.com/secondlife/", "slurl.com/secondlife/"})
    {
        for(std::string_view scheme : {"https://", "http://"})
        {
            if(startsWithNoCase(url, scheme) && startsWithNoCase(url.substr(scheme.size()), host))
            {
                return url.substr(scheme.size() + host.size());
            }
        }
    }
    return std::nullopt;
}

// Where a teleport link goes: its place ("Region/x/y/z", escaped).
std::optional<std::string_view> teleportPlace(std::string_view url)
{
    if(const auto place = mapPlace(url))
    {
        return place;
    }
    if(!startsWithNoCase(url, "secondlife://"))
    {
        return std::nullopt;
    }
    if(const std::string_view app = appPath(url); !app.empty())
    {
        for(std::string_view command : {"teleport/", "worldmap/", "region/"})
        {
            if(startsWithNoCase(app, command))
            {
                return app.substr(command.size());
            }
        }
        return std::nullopt;
    }
    // secondlife://Region/x/y/z (a host-less "secondlife:///..." is an app
    // link, or nothing).
    const std::string_view place = url.substr(std::string_view("secondlife://").size());
    if(place.empty() || place.front() == '/')
    {
        return std::nullopt;
    }
    return place;
}

// The resident and verb of secondlife:///app/agent/<id>/<verb>.
std::optional<std::pair<Uuid, std::string>> agentLink(std::string_view url)
{
    const std::string_view app = appPath(url);
    if(!startsWithNoCase(app, "agent/"))
    {
        return std::nullopt;
    }
    const auto parts = pathParts(withoutQuery(app.substr(6)));
    if(parts.size() != 2)
    {
        return std::nullopt;
    }
    const auto id = Uuid::parse(parts[0]);
    if(!id || id->isNull())
    {
        return std::nullopt;
    }
    std::string verb(parts[1]);
    std::transform(verb.begin(), verb.end(), verb.begin(), lower);
    return std::pair{*id, verb};
}

// The channel and text of secondlife:///app/chat/<channel>/<text>: only
// channels above 0 and below DEBUG_CHANNEL, as the official viewer.
std::optional<std::pair<int32_t, std::string>> chatLink(std::string_view url)
{
    const std::string_view app = appPath(url);
    if(!startsWithNoCase(app, "chat/"))
    {
        return std::nullopt;
    }
    std::string_view rest = app.substr(5);
    const size_t slash = rest.find('/');
    if(slash == std::string_view::npos || slash + 1 >= rest.size())
    {
        return std::nullopt;
    }
    int32_t channel = 0;
    const std::string_view digits = rest.substr(0, slash);
    const auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), channel);
    if(ec != std::errc() || end != digits.data() + digits.size() || channel <= 0 ||
       channel >= std::numeric_limits<int32_t>::max())
    {
        return std::nullopt;
    }
    return std::pair{channel, unescape(rest.substr(slash + 1))};
}

// Where a link found in text ends: at a space or one of <>" (as the
// official viewer's patterns), less trailing punctuation, and a closing
// bracket or parenthesis that wasn't opened in it.
size_t linkEnd(std::string_view text)
{
    size_t end = 0;
    while(end < text.size() && !space(text[end]) && text[end] != '<' && text[end] != '>' &&
          text[end] != '"')
    {
        ++end;
    }
    while(end > 0)
    {
        const char c = text[end - 1];
        if(c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?' || c == '\'')
        {
            --end;
            continue;
        }
        if(c == ')' || c == ']')
        {
            const char open = c == ')' ? '(' : '[';
            const std::string_view link = text.substr(0, end);
            if(std::count(link.begin(), link.end(), open) < std::count(link.begin(), link.end(), c))
            {
                --end;
                continue;
            }
        }
        break;
    }
    return end;
}

std::string linkLabel(std::string_view url, const AgentLabels& agents, bool& pending)
{
    if(const auto agent = agentLink(url))
    {
        std::string name = agents ? agents(agent->first, agent->second) : std::string();
        if(name.empty())
        {
            pending = true;
            return "Loading...";
        }
        return name;
    }
    if(const std::string_view app = appPath(url); startsWithNoCase(app, "teleport/"))
    {
        const std::string place = placeLabel(app.substr(9));
        return place.empty() ? unescape(url) : "Teleport to " + place;
    }
    if(const auto place = teleportPlace(url))
    {
        std::string label = placeLabel(*place);
        if(!label.empty())
        {
            return label;
        }
    }
    return unescape(url);
}

void appendText(TextSpans& spans, std::string_view text)
{
    if(text.empty())
    {
        return;
    }
    if(spans.empty() || !spans.back().link.empty())
    {
        spans.push_back({});
    }
    spans.back().text += text;
}

void appendLink(TextSpans& spans, std::string text, std::string_view url)
{
    // A link the viewer doesn't follow is text (its label, if it has one).
    if(!linkAction(url))
    {
        appendText(spans, text);
        return;
    }
    spans.push_back({std::move(text), std::string(url)});
}

} // namespace

std::string agentLabel(const AvatarName& name, std::string_view verb)
{
    if(verb == "displayname")
    {
        return name.displayName;
    }
    if(verb == "username")
    {
        return name.username;
    }
    if(verb == "legacyname")
    {
        return name.userName();
    }
    return name.completeName();
}

TextSpans splitLinks(std::string_view text, const AgentLabels& agents, bool* pending)
{
    TextSpans spans;
    bool waiting = false;
    size_t plain = 0; // where the plain text not yet added starts
    size_t i = 0;
    while(i < text.size())
    {
        const std::string_view rest = text.substr(i);
        // <nolink>...</nolink>: its text, as it is.
        if(rest.front() == '<' && startsWithNoCase(rest, "<nolink>"))
        {
            const size_t close = findNoCase(text, "</nolink>", i + 8);
            if(close != std::string_view::npos)
            {
                appendText(spans, text.substr(plain, i - plain));
                appendText(spans, text.substr(i + 8, close - i - 8));
                i = plain = close + 9;
                continue;
            }
        }
        // [url label]
        if(rest.front() == '[' && !schemeAt(rest.substr(1)).empty())
        {
            const std::string_view inner = rest.substr(1);
            size_t urlEnd = 0;
            while(urlEnd < inner.size() && !space(inner[urlEnd]) && inner[urlEnd] != ']')
            {
                ++urlEnd;
            }
            const size_t close = inner.find(']', urlEnd);
            if(urlEnd < inner.size() && (inner[urlEnd] == ' ' || inner[urlEnd] == '\t') &&
               close != std::string_view::npos)
            {
                std::string_view label = inner.substr(urlEnd, close - urlEnd);
                while(!label.empty() && space(label.front()))
                {
                    label.remove_prefix(1);
                }
                while(!label.empty() && space(label.back()))
                {
                    label.remove_suffix(1);
                }
                if(!label.empty())
                {
                    appendText(spans, text.substr(plain, i - plain));
                    appendLink(spans, std::string(label), inner.substr(0, urlEnd));
                    i = plain = i + 1 + close + 1;
                    continue;
                }
            }
        }
        // A link alone, starting a word.
        if(const std::string_view scheme = schemeAt(rest);
           !scheme.empty() && (i == 0 || !wordChar(text[i - 1])))
        {
            const size_t end = linkEnd(rest);
            if(end > scheme.size())
            {
                const std::string_view url = rest.substr(0, end);
                if(linkAction(url))
                {
                    appendText(spans, text.substr(plain, i - plain));
                    spans.push_back({linkLabel(url, agents, waiting), std::string(url)});
                    plain = i + end;
                }
                i += end; // one the viewer doesn't follow stays as it's written
                continue;
            }
        }
        ++i;
    }
    appendText(spans, text.substr(plain));
    if(pending)
    {
        *pending = waiting;
    }
    return spans;
}

std::string plainText(const TextSpans& spans)
{
    std::string text;
    for(const TextSpan& span : spans)
    {
        text += span.text;
    }
    return text;
}

std::optional<LinkAction> linkAction(std::string_view url)
{
    LinkAction action;
    action.url = std::string(url);
    if(const auto place = teleportPlace(url))
    {
        const auto location = session::parseLocation(unescape(withoutQuery(*place)));
        if(!location)
        {
            return std::nullopt;
        }
        action.kind = LinkAction::Kind::Teleport;
        action.location = *location;
        return action;
    }
    if(const auto agent = agentLink(url))
    {
        action.kind = agent->second == "im" ? LinkAction::Kind::Message : LinkAction::Kind::Profile;
        action.who = agent->first;
        return action;
    }
    if(const auto chat = chatLink(url))
    {
        action.kind = LinkAction::Kind::Chat;
        action.channel = chat->first;
        action.text = chat->second;
        return action;
    }
    if(startsWithNoCase(url, "https://") || startsWithNoCase(url, "http://"))
    {
        action.kind = LinkAction::Kind::Web;
        return action;
    }
    return std::nullopt;
}

void bindTextLinks(Rml::DataModelConstructor& model, std::function<void(std::string)> open)
{
    if(auto span = model.RegisterStruct<TextSpan>())
    {
        span.RegisterMember("text", &TextSpan::text);
        span.RegisterMember("link", &TextSpan::link);
    }
    model.RegisterArray<TextSpans>();
    model.BindEventCallback(
        "openLink",
        [open = std::move(open)](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
        {
            const auto url = a.empty() ? Rml::String() : a[0].Get<Rml::String>();
            if(!url.empty())
            {
                open(url);
            }
        });
}

} // namespace viewer
