#pragma once

// Links in what people write (chat, profiles, dialogs, descriptions), as
// the official viewer finds them (LLUrlRegistry): web links (http://,
// https://), secondlife:// links, and either with a label of its own in
// square brackets ("[https://example.com the shop]"). Text in
// <nolink>...</nolink> is never a link (the tags aren't shown).
//
// secondlife:// links show as the official viewer shows them: a place as
// "Region (x,y,z)", a resident as their name, a chat command as itself.
// Only links the viewer can follow are links; the rest show as text.
//
// The pages show a text as spans: data-for over them, each a link if its
// `link` isn't empty (bindTextLinks: "openLink(s.link)" on a click).

#include "AvatarNames.hpp"

#include "viewer/core/Uuid.hpp"
#include "viewer/session/Login.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace viewer
{

struct TextSpan
{
    std::string text;
    std::string link; // empty: plain text
    bool operator==(const TextSpan&) const = default;
};
using TextSpans = std::vector<TextSpan>;

// A resident's name for a link to them (secondlife:///app/agent/<id>/<verb>):
// empty while it isn't known.
using AgentLabels = std::function<std::string(const Uuid& who, std::string_view verb)>;

// The name a link to someone shows, by its verb: "displayname",
// "username" ("first.last"), "legacyname" ("First Last"), anything else
// the complete name (LLUrlEntryAgent and its kin).
std::string agentLabel(const AvatarName& name, std::string_view verb);

// `text` in spans (consecutive plain text in one). `agents`: residents'
// names for links to them (none: "Loading..."); `pending`, if given, is
// set when one isn't known yet (split again once it is).
TextSpans splitLinks(std::string_view text, const AgentLabels& agents = {},
                     bool* pending = nullptr);

// The text alone (labels in place of links).
std::string plainText(const TextSpans& spans);

// What following a link does.
struct LinkAction
{
    enum class Kind : uint8_t
    {
        Web,      // open it in the web browser
        Teleport, // to `location` (secondlife://Region/x/y/z, app/teleport,
                  // app/worldmap, app/region, maps.secondlife.com links)
        Profile,  // `who`'s (app/agent/<id>/about, inspect, a name, ...)
        Message,  // to `who` (app/agent/<id>/im)
        Chat,     // say `text` on `channel` (app/chat/<channel>/<text>)
    };
    Kind kind = Kind::Web;
    std::string url;
    session::Location location;
    Uuid who;
    int32_t channel = 0;
    std::string text;
};
// Nothing if the viewer doesn't follow it.
std::optional<LinkAction> linkAction(std::string_view url);

// Registers TextSpan (as "text" and "link") and its arrays in a page's model,
// and "openLink(url)", which calls `open` with a link clicked. Once for
// each page, before anything bound into it uses spans.
void bindTextLinks(Rml::DataModelConstructor& model, std::function<void(std::string)> open);

} // namespace viewer
