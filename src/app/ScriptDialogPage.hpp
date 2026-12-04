#pragma once

// The page that shows what scripts ask of us (ScriptDialogs' oldest
// waiting): a dialog's message and buttons (as llDialog lays them out), a
// text box, a permission request (Allow, Deny) or a web page offered (Open,
// Not now); and, when no script asks, what's offered (Offers' oldest: a
// teleport, friendship, inventory, ...: two answers, or one). Over the
// window's top right on the desktop; on a panel beside the view in first
// person and in a headset (VrControls' notice). What's clicked is taken by
// the app (takeAction), which answers. Before all those, a payment or
// purchase we started (Purchases): its amounts, then what it is and to
// whom, to confirm, then what happened.

#include "ObjectContents.hpp"
#include "Offers.hpp"
#include "Purchases.hpp"
#include "ScriptDialogs.hpp"
#include "TextLinks.hpp"
#include "VoiceCalls.hpp"

#include "viewer/gui/Gui.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <glm/glm.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace viewer
{

// A payment or purchase to show (Purchases' current), with what the app
// knows besides.
struct PurchaseShown
{
    const Purchases::Purchase* purchase = nullptr;
    std::string owner; // whom it's paid to, by name (empty while not known)
    std::optional<int32_t> balance;
    bool armed = false; // Confirm counts now
    uint64_t version = 0;
    bool operator==(const PurchaseShown& o) const
    {
        return version == o.version && owner == o.owner && balance == o.balance &&
               armed == o.armed && (purchase != nullptr) == (o.purchase != nullptr);
    }
};

class ScriptDialogPage
{
public:
    static constexpr glm::ivec2 kSize{560, 520};
    static constexpr float kMetersPerPixel = 0.0006f; // about 34 cm across

    // Null if the page can't be made.
    static std::unique_ptr<ScriptDialogPage> create(gui::Gui& gui);

    // Names of avatars by id (empty until known), for web pages' owners.
    void setNames(std::function<std::string(const Uuid&)> names) { names_ = std::move(names); }
    // Residents' names for links to them in messages.
    void setAgentLabels(AgentLabels labels) { agentLabels_ = std::move(labels); }
    // A link clicked in a message (TextLinks), once.
    std::optional<std::string> takeLink() { return std::exchange(link_, std::nullopt); }

    // Shows what's waiting (filled again when it changes); once a frame,
    // before render(). `headset`: links open on the desktop (the page says
    // so); `keyboard`: text is typed on the VR keyboard (a button opens
    // it); `pointHint`: first person on the desktop (hold Tab to point).
    // `call`: a call to answer (shown after a purchase, before the rest).
    void update(const ScriptDialogs& dialogs, const Offers& offers, const PurchaseShown& purchase,
                const VoiceCalls::Invitation* call, const ObjectContents& contents, bool headset,
                bool keyboard, bool pointHint);
    void render(SDL_GPUCommandBuffer* commands) { surface_->render(commands); }
    void reload() { surface_->reload(); }
    gui::Surface& surface() { return *surface_; }

    struct Action
    {
        enum class Kind : uint8_t
        {
            Choose, // a dialog's button (`button`)
            Send,   // a text box's text (`text`)
            Allow,
            Deny,
            Open,     // the web page
            Ignore,   // gone without an answer
            Keyboard, // type the text box's text on the VR keyboard
            Accept,   // an offer's first answer
            Decline,  // its other
            // A purchase's: an amount's button (`button`), a typed amount
            // (`text`), Confirm, Back (to the amounts), Cancel, Close (its
            // outcome).
            Amount,
            AmountTyped,
            Confirm,
            Back,
            Cancel,
            Close,
        };
        Kind kind = Kind::Ignore;
        bool offer = false;    // about an offer (else a script's notice)
        bool purchase = false; // about a purchase
        Uuid call;             // about a call to answer (its session; null: not)
        bool contents = false; // about an object's contents
        uint64_t serial = 0; // the notice it's about
        size_t button = 0;
        std::string text;
    };
    // What was clicked (once).
    std::optional<Action> takeAction();

    struct Button
    {
        Rml::String label;
        int index = 0;
    };
    struct Row
    {
        std::vector<Button> buttons;
    };

private:
    explicit ScriptDialogPage(gui::Gui& gui) : gui_(gui) {}
    bool setUp();
    void fill(const ScriptNotice* notice, size_t waiting);
    void fill(const Offer& offer, size_t waiting);
    void fill(const PurchaseShown& shown);
    void fill(const VoiceCalls::Invitation& call);
    void fill(const ObjectContents& contents);
    // The name to show for an avatar, if known.
    std::string nameOf(const Uuid& id) const { return names_ ? names_(id) : std::string(); }
    void act(Action::Kind kind, size_t button = 0);
    // The message's links (again, while a name in one is coming); true if
    // they changed.
    bool linkMessage();

    gui::Gui& gui_;
    std::unique_ptr<gui::Surface> surface_;
    Rml::DataModelHandle model_;
    std::function<std::string(const Uuid&)> names_;
    std::string shownOwner_; // a web page's owner's name as shown (it may arrive later)
    uint64_t serial_ = 0;    // the notice shown
    bool offer_ = false;     // it's an offer
    bool purchase_ = false;  // it's a purchase
    Uuid call_;              // it's a call to answer (its session)
    bool contents_ = false;  // it's an object's contents
    uint64_t contentsVersion_ = ~0ull;
    std::optional<PurchaseShown> shownPurchase_;
    // A purchase: still asking what it takes; its amounts' buttons (as
    // "L$5"); whether another may be typed; why what's chosen can't be;
    // to confirm: what, to or from whom, the balance; what happened.
    bool loading_ = false;
    std::vector<Button> amounts_;
    bool payOther_ = false;
    Rml::String problem_;
    Rml::String headline_;
    Rml::String party_;
    Rml::String balanceLine_;
    bool armed_ = false;
    bool canGoBack_ = false;
    Rml::String outcome_;
    bool failed_ = false;
    std::optional<std::pair<uint64_t, uint64_t>> shownVersions_; // scripts', offers'
    std::optional<Action> action_;

    Rml::String kind_; // dialog, textbox, permissions, url; empty: none
    Rml::String objectName_;
    Rml::String owner_;
    Rml::String message_;
    TextSpans messageText_; // the message, with its links
    bool messagePending_ = false;
    AgentLabels agentLabels_;
    std::optional<std::string> link_;
    std::vector<Row> rows_; // a dialog's buttons as laid out: rows from the top
    std::vector<Rml::String> permissions_;
    bool caution_ = false;
    bool experience_ = false;
    Rml::String url_;
    // An offer: what it is (under its title), details, its answers' labels
    // (no decline: one answer).
    Rml::String subtitle_;
    std::vector<Rml::String> details_;
    Rml::String acceptLabel_;
    Rml::String declineLabel_;
    int more_ = 0; // waiting after this one
    Rml::String reply_;
    bool headset_ = false;
    bool keyboard_ = false;
    bool pointHint_ = false;
};

} // namespace viewer
