#pragma once

// The main menu's Settings tab: the settings' pages on the left (their
// definitions' pages, in order; hidden settings aren't shown), the chosen page's settings on the
// right, scrolling, under their sections' headings. Each as its type has it: a check box
// (booleans), a number field with - and + (whole numbers and reals), a text field (strings and
// ids), keys side by side (choices), or one over the other (listed).
//
// What's typed is checked as it's typed: a value the setting takes is set
// at once (and saved a moment later); one it doesn't is said under the
// field, and the setting keeps its value. Leaving the field shows the
// value as it's kept. In a headset the fields aren't typed into: a key
// asks for the VR keyboard (takeKeyboard()), and what's typed on it comes
// back through type().

#include "Settings.hpp"

#include "viewer/llsd/Value.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace viewer
{

class SettingsView
{
public:
    explicit SettingsView(Settings& settings);

    // Registers the tab's values and events in the menu's model (before its
    // document is loaded); then the model's handle.
    void bind(Rml::DataModelConstructor& model);
    void setHandle(Rml::DataModelHandle handle) { model_ = handle; }

    // Shows the page named `name` (nothing if there's none).
    void showPage(const std::string& name);
    // What a listed setting's chosen from now (shown again if it changed).
    void setList(const std::string& name, const std::vector<SettingChoice>& choices);
    // The page shown.
    const std::string& pageName() const { return pageName_; }

    // Once a frame while the tab shows.
    void update(bool headset);

    // Waiting for a key to set a keys setting to (its Change or Add
    // pressed): the app gives it the next key pressed (capture), before
    // anything else has it.
    bool capturing() const { return capture_.has_value(); }
    // That key, by its name (KeyBindings::name): Change sets the setting to
    // it, Add adds it; `cancel` (Escape) leaves it as it was, `clear`
    // (Backspace) sets it to none.
    void capture(const std::string& key, bool cancel, bool clear);

    // A setting (its name) to type on the VR keyboard, once.
    std::optional<std::string> takeKeyboard() { return std::exchange(keyboard_, std::nullopt); }
    // What was typed for it there.
    void type(const std::string& name, const std::string& text);

    struct Choice
    {
        Rml::String value;
        Rml::String label;
        bool operator==(const Choice&) const = default;
    };
    struct Row
    {
        Rml::String heading; // its section's, if it starts one
        Rml::String label;
        Rml::String description;
        Rml::String kind; // "check", "number", "text", "choice", "list", "keys"
        Rml::String text; // the field's (the page sets it)
        bool on = false;  // a check box's
        Rml::String chosen;
        std::vector<Choice> choices;
        bool wide = false;   // its choices too many or long to sit beside it: below
        bool themed = false; // its choices samples of themes (below)
        Rml::String unit;
        Rml::String placeholder; // shown for an empty field
        Rml::String error;       // what's wrong with what's typed
        bool isDefault = true;
        Rml::String note;        // its definition's note
        bool capturing = false;  // waiting for a key (keys)
        bool restart = false;    // read when the viewer starts
        bool overridden = false; // set for this run (--setting), not saved
        bool operator==(const Row&) const = default;
    };

private:
    // What a row shows of its setting, from it.
    void fill(size_t i);
    void build();
    // What was typed into row i's field, if it changed, set or said wrong
    // (true: the row changed).
    bool typed(size_t i);
    // The row's index, from an event's arguments (-1: none).
    int rowAt(const Rml::VariantList& arguments, size_t at = 0) const;

    Settings& settings_;
    Rml::DataModelHandle model_;
    std::vector<Rml::String> pages_;
    int page_ = 0; // the page sets it
    int pageBuilt_ = -1;
    Rml::String pageName_;
    Rml::String file_;
    bool headset_ = false;
    std::vector<Row> rows_;
    // Each row's setting, the text it was last seen with and the value it
    // last showed.
    struct Shown
    {
        std::string name;
        Rml::String typed;
        llsd::Value value;
    };
    std::vector<Shown> shown_;
    std::map<std::string, std::vector<Choice>> lists_;
    uint64_t version_ = 0;
    std::optional<std::string> keyboard_;
    // The keys setting waiting for a key (its name), and whether it's added.
    struct Capture
    {
        std::string name;
        bool add = false;
    };
    std::optional<Capture> capture_;
    // Every row's note again (any setting's change can change them).
    void notes();
};

} // namespace viewer
