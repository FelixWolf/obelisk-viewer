#pragma once

// The main menu: who we are, where, the time and frame rate, Quit and
// Close along the top; a bar of sections along the bottom (Home, Social,
// Explore, Inventory, Outfits, Settings), and the chosen tab's page between,
// with the section's tabs as keys above it. An interface page
// (assets/ui/main_menu.rml) shown over the window on the desktop, or on a
// panel in VR (and first person). Home shows who's around, the
// conversations, and where we are (with a map of our region and its
// neighbours, and who's on it: RegionMap). Social: People (friends and
// who's nearby: PeopleView), Chat (local chat and instant messages) and
// our Profile (ProfileView; the header's picture opens it too: others'
// open on a page of their own, ProfilePage). Explore: the world map,
// search, the Destination Guide (its categories, a category's places, a
// place alone, to teleport to), the parcel we're on (its picture, owner,
// group, size, rules, description, and its estate) and Media (the
// parcel's music and video, and the media on prims around). Inventory,
// its folders as a file explorer shows them, the item chosen beside them;
// Outfits; Settings, page by page (SettingsView), and About, the version
// and the licenses of everything in the viewer (gathered by the build:
// cmake/Licenses.cmake). Quit asks first, and offers logging out instead.
//
// The app gives it what it shows (update()); what it looks like is the
// documents' (they can be reloaded while running: reload()).

#include "ChatView.hpp"
#include "CurrentOutfit.hpp"
#include "Destinations.hpp"
#include "GridPopulation.hpp"
#include "InventoryBrowser.hpp"
#include "MusicStream.hpp"
#include "ObjectMedia.hpp"
#include "ParcelInfo.hpp"
#include "PeopleView.hpp"
#include "ProfileView.hpp"
#include "RegionMap.hpp"
#include "SearchView.hpp"
#include "SettingsView.hpp"
#include "TextLinks.hpp"
#include "WorldMapView.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/gui/Gui.hpp"

#include <RmlUi/Core/DataModelHandle.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace viewer
{

class MainMenu
{
public:
    // The page's size in pixels (its image's).
    static constexpr glm::ivec2 kSize{1280, 800};

    // Null if the page can't be made.
    static std::unique_ptr<MainMenu> create(gui::Gui& gui, Destinations& destinations,
                                            GridPopulation& population, InventoryBrowser& inventory,
                                            Settings& settings);
    // Names of avatars (creators, ...): empty until known ("Unknown" if
    // there's none).
    void setAvatarNames(std::function<std::string(const Uuid&)> names)
    {
        avatarNames_ = std::move(names);
    }

    // Residents' names for links to them (chat, our profile).
    void setAgentLabels(const AgentLabels& labels)
    {
        chat_.setAgentLabels(labels);
        profile_.setAgentLabels(labels);
        agentLabels_ = labels;
    }

    bool isOpen() const { return open_; }
    void setOpen(bool open);
    void toggle() { setOpen(!open_); }
    // Shows a tab (its id: "home", "explore", ...).
    void showTab(const std::string& id)
    {
        tab_ = id;
        model_.DirtyVariable("tab");
    }
    const std::string& tab() const { return tab_; }

    // What Home shows; given each frame while open.
    struct Status
    {
        float viewerFps = 0.0f;
        std::optional<float> regionFps;
        std::optional<float> timeDilation;
        std::string region;   // its name
        std::string position; // where in it
        std::string name;     // ours (first name), for the greeting
        // The header's: our display name, profile picture (null: none or
        // not known yet) and L$ (nothing: not heard yet).
        std::string displayName;
        Uuid picture;
        std::optional<int32_t> balance;
        // The maturity of places to show ("g", "gm" or "gma": the
        // resident's preference), and whether we can teleport.
        std::string maturity = "g";
        bool inWorld = false;
        // The parcel we're on (nothing: not known), its owner's and
        // group's names (empty: not known yet), and its estate's.
        const Parcel* parcel = nullptr;
        std::string parcelOwner;
        std::string parcelGroup;
        const ParcelInfo::Estate* estate = nullptr;
        std::string estateOwner;
        // What we wear (attachments' items), and those being put on or
        // taken off.
        const std::unordered_set<Uuid>* worn = nullptr;
        std::function<bool(const Uuid&)> changing;
        // Clothing and body parts worn (linked in the Current Outfit Folder).
        std::function<bool(const Uuid&)> wearing;
        // The outfit worn last (null: none), and an outfit being put on.
        Uuid baseOutfit;
        bool outfitChanging = false;
        // Local chat heard, instant messages, our id, and whether we're in
        // a headset (typing on the VR keyboard).
        const LocalChat* chat = nullptr;
        const InstantMessages* ims = nullptr;
        const ChatLogs* chatLogs = nullptr; // null: chat isn't logged
        Uuid self;
        bool headset = false;
        // Friends and who's around (People), their names, and where we are
        // on the grid (nothing: not in the world).
        const Friends* friends = nullptr;
        const Nearby* nearby = nullptr;
        PeopleView::Names names;
        const Search* peopleFound = nullptr; // People, Search's
        std::optional<glm::dvec3> here;
        // Profiles (ours on the Profile tab).
        const AvatarProfiles* profiles = nullptr;
        // Home's map of the regions around ours (null: not shown), and
        // whether it's hidden (RLV) rather than not there yet.
        const RegionMap* regionMap = nullptr;
        bool mapHidden = false;
        // Media: the parcel's music stream, whether it starts by itself,
        // how a script last said the parcel's video should play, and the
        // prims around with media (nearest first; their names empty until
        // known).
        const MusicStream* music = nullptr;
        bool musicAutoPlay = true;
        const ParcelInfo::MediaPlay* parcelMediaPlay = nullptr;
        // Voice, in words (empty: not in the world), and the microphone.
        std::string voice;
        // A call: what it's doing ("In a call with Ann"; empty: none), its
        // conversation's session, and whether one can be made.
        std::string callLine;
        std::string callSession;
        bool callable = false;
        PeopleView::Voice voiceStatus;
        PeopleView::RenderingOf rendering; // how those around are drawn
        bool microphone = false;
        struct PrimMedia
        {
            Uuid object;
            std::string name;
            float distance = 0.0f; // meters
            const ObjectMediaData* media = nullptr;
        };
        std::vector<PrimMedia> primMedia;
        // What a face's media is doing ("Playing", "Click to play"; empty:
        // nothing to say), by object and face.
        std::function<std::string(const Uuid&, size_t)> primMediaState;
        size_t primMediaTotal = 0; // all known (more than listed)
        // The hidden HUDs bar (in a headset): the HUDs we wear that are
        // hidden (the others are set on their own title bars).
        bool hudBar = false;
        struct Hud
        {
            Uuid object;
            std::string name;
            std::string point;
        };
        std::vector<Hud> huds;
    };
    // The page's values, then its layout and animations (once a frame
    // while open, before render()).
    void update(const Status& status);
    // Into its image (outside any render pass).
    void render(SDL_GPUCommandBuffer* commands) { surface_->render(commands); }

    // A destination the page asked to teleport to ("Region/x/y/z",
    // URL-encoded), once.
    std::optional<std::string> takeTeleport() { return std::exchange(teleport_, std::nullopt); }
    // A link clicked in what someone wrote (TextLinks), once.
    std::optional<std::string> takeLink() { return std::exchange(link_, std::nullopt); }
    // Log out was pressed, once.
    bool takeLogOut() { return std::exchange(logOut_, false); }
    // Quit (the viewer) was pressed, once.
    bool takeQuit() { return std::exchange(quit_, false); }
    // An item the page asked to attach or take off, once.
    struct InventoryAction
    {
        enum class Kind
        {
            Attach,
            Detach,
            Wear,       // clothing or a body part, instead of others of its kind
            Add,        // clothing, over what's worn
            TakeOff,    // clothing
            WearOutfit, // an outfit (a folder) instead of what's worn
            Teleport,   // to a landmark
        };
        Kind kind = Kind::Attach;
        Uuid item; // the item itself (not a link to it), or the outfit's folder
    };
    std::optional<InventoryAction> takeInventoryAction()
    {
        return std::exchange(inventoryAction_, std::nullopt);
    }
    // What the Media tab asked for, once.
    enum class MediaAction
    {
        PlayMusic,
        StopMusic,
        Louder,
        Quieter,
    };
    std::optional<MediaAction> takeMediaAction()
    {
        return std::exchange(mediaAction_, std::nullopt);
    }

    // Explore, Map: the world map it shows (the app's), and what it asked.
    void setWorldMap(WorldMap* map) { worldMap_.setMap(map); }
    WorldMapView& worldMap() { return worldMap_; }
    // Explore, Search: what it looks among (the app's), and what it asked.
    void setSearch(Search* search) { search_.setSearch(search); }
    SearchView& search() { return search_; }
    // Explore's page shown ("map", "search", "guide").
    const std::string& exploreTab() const { return exploreTab_; }
    void showExplore(const std::string& page)
    {
        exploreTab_ = page;
        model_.DirtyVariable("exploreTab");
    }

    // The Profile tab was just shown: ours should be asked for afresh, once.
    bool takeProfileWanted() { return std::exchange(profileWanted_, false); }
    // One of our picks' Teleport: where to (meters on the grid), once.
    std::optional<glm::dvec3> takeProfileTeleport() { return profile_.takeTeleport(); }

    // A call asked for: hung up, or a conversation's (its session), once.
    struct CallAction
    {
        bool hangUp = false;
        std::string session;
    };
    std::optional<CallAction> takeCallAction() { return std::exchange(callAction_, std::nullopt); }

    // The header's voice key was pressed (the microphone, on or off), once.
    bool takeMicrophone() { return std::exchange(microphonePressed_, false); }
    // A hidden HUD to show again (its object), once.
    std::optional<Uuid> takeHudShown() { return std::exchange(hudShown_, {}); }

    gui::Surface& surface() { return *surface_; }
    // The Chat tab: what it said, and whether it wants the VR keyboard.
    ChatView& chat() { return chat_; }
    // The People tab: what it asked for.
    PeopleView& people() { return people_; }
    // The Settings tab: whether it wants the VR keyboard.
    SettingsView& settings() { return *settings_; }
    // Reads the document and its style sheets again.
    void reload();

    // A tab, and the section of the bar along the bottom it's under (the
    // section's other tabs are keys above its page).
    struct Tab
    {
        Rml::String id;
        Rml::String name;
        Rml::String section;
    };
    // A destination as the page shows it.
    struct Place
    {
        Rml::String name;
        Rml::String description;
        Rml::String maturity;   // "General", "Moderate", "Adult"
        Rml::String rating;     // "g", "m", "a" (for its style)
        Rml::String image;      // image://..., empty until it's here
        Rml::String largeImage; // the full-sized picture, when the place is shown alone
        Rml::String people;     // "12 people" (from the map), empty until known
        bool operator==(const Place&) const = default;
    };
    // A line of an inventory folder, as the page shows it.
    struct InvEntry
    {
        Rml::String name;
        Rml::String kind; // "Texture", "Folder", ...
        Rml::String icon; // icons/<icon>.svg
        bool link = false;
        bool broken = false;
        bool worn = false;
        bool operator==(const InvEntry&) const = default;
    };
    // An item, shown alone.
    struct InvItem
    {
        Rml::String name;
        Rml::String kind;
        Rml::String icon;
        Rml::String description;
        Rml::String creator;
        Rml::String permissions; // "Copy · Modify · Transfer"
        Rml::String created;
        Rml::String image; // asset://... for textures; empty: none
        Rml::String link;  // "A link" when it's one
        bool attachable = false;
        bool landmark = false; // can be teleported to
        bool clothing = false; // can be added over others, and taken off
        bool bodyPart = false;
        bool worn = false;
        bool changing = false; // being put on or taken off
        bool operator==(const InvItem&) const = default;
    };
    // An outfit, as the page shows it.
    struct OutfitCard
    {
        Rml::String name;
        Rml::String image; // asset://... its thumbnail; empty: none
        bool worn = false;
        bool operator==(const OutfitCard&) const = default;
    };
    // A face's media, as the Media tab lists it (the first of an object's
    // has its name and distance).
    struct MediaRow
    {
        Rml::String object; // empty: the same as the row before
        Rml::String where;
        Rml::String face;
        Rml::String url;
        Rml::String details;
        bool operator==(const MediaRow&) const = default;
    };
    // One of a parcel's rules, as the page shows it.
    struct Rule
    {
        Rml::String name;
        Rml::String state; // "yes", "no", "group" (for its style)
        Rml::String text;  // "Allowed", ...
        bool operator==(const Rule&) const = default;
    };
    // A region on Home's map, as the page shows it (the northern row
    // first).
    struct MapTile
    {
        Rml::String name;  // empty: not known
        Rml::String image; // empty: water
        bool here = false; // ours
        bool operator==(const MapTile&) const = default;
    };
    // Someone on Home's map: where ("37.5%" across from the left and down
    // from the top) and who ("self", "friend" or "other", for its style).
    struct MapDot
    {
        Rml::String left;
        Rml::String top;
        Rml::String kind;
        bool operator==(const MapDot&) const = default;
    };
    // A category of the Destination Guide, as the page shows it.
    struct Category
    {
        Rml::String id; // its simple_name
        Rml::String name;
        Rml::String places; // "364 places"
        Rml::String image;
        bool operator==(const Category&) const = default;
    };

private:
    MainMenu() = default;
    void set(const char* variable, std::string& field, std::string value);
    void readLicenses();
    // The license text's document over the page's box for it, shown while
    // the box is (About).
    void placeLicenseText();
    static constexpr const char* kLicenseText = "license_text.rml";
    void updateDestinations(const Status& status);
    void updateParcel(const Status& status);
    void updateMedia(const Status& status);
    void updateInventory(const Status& status);
    void openInventoryEntry(int index);
    void updateOutfits(const Status& status);
    void updateMap(const Status& status);

    Destinations* destinations_ = nullptr;
    GridPopulation* population_ = nullptr;
    InventoryBrowser* inventory_ = nullptr;
    std::function<std::string(const Uuid&)> avatarNames_;
    std::vector<std::string> placeRegions_;
    uint64_t populationVersion_ = ~uint64_t{0};
    double populationAt_ = -1.0; // when the numbers were last looked at (seconds)
    std::unique_ptr<gui::Surface> surface_;
    bool logOut_ = false;
    bool quit_ = false;
    Rml::String quitFrom_ = "home"; // the tab Quit was asked from
    std::optional<std::string> link_;
    AgentLabels agentLabels_;
    Rml::DataModelHandle model_;
    ChatView chat_;
    PeopleView people_;
    WorldMapView worldMap_;
    SearchView search_;
    Rml::String exploreTab_ = "map";
    bool worldHidden_ = false; // RLV hides the map
    ProfileView profile_;
    bool profileWanted_ = false;
    Rml::String lastTab_; // the tab shown at the last update
    std::unique_ptr<SettingsView> settings_;
    bool open_ = false;

    std::vector<Tab> tabs_;
    Rml::String tab_ = "home";
    Rml::String tabName_;
    Rml::String section_ = "home"; // the chosen tab's
    Rml::String sectionName_ = "Home";
    // The tab last shown in each section (its key on the bar goes back to it).
    std::unordered_map<std::string, std::string> sectionTabs_;
    // Home's: who's around, the nearest few, and how many in all.
    std::vector<PeopleView::Row> homeNearby_;
    int homeNearbyCount_ = 0;
    float viewerFps_ = 0.0f;
    float regionFps_ = 0.0f;
    float dilation_ = 1.0f;
    std::string viewerFpsText_;
    std::string regionFpsText_;
    std::string dilationText_;
    std::string slt_;
    std::string sltDate_;
    std::string local_;
    std::string localDate_;
    std::string region_;
    std::string position_;
    std::string greeting_;
    std::string displayName_;   // the header's
    std::string picture_;       // its picture's source (empty: none)
    std::string balance_;       // "L$1,234" (empty: not known)
    std::string voice_;         // the header's
    bool microphone_ = false;
    bool microphonePressed_ = false;
    Rml::String callLine_;
    Rml::String callSession_;
    bool callable_ = false;
    std::optional<CallAction> callAction_;
    // The HUD bar's rows (and their objects, in order).
    struct HudRow
    {
        Rml::String name;
        Rml::String point;
        bool operator==(const HudRow&) const = default;
    };
    bool hudBar_ = false;
    bool hudListOpen_ = false; // the hidden HUDs' list
    std::vector<HudRow> huds_;
    std::vector<Uuid> hudObjects_;
    std::optional<Uuid> hudShown_;
    double lastNumbers_ = -1.0; // when the numbers were last shown (seconds)
    // Home's map: its regions, and the people on it.
    std::vector<MapTile> mapTiles_;
    std::vector<MapDot> mapDots_;
    bool mapShown_ = false;
    Rml::String mapEmpty_ = "Log in to see the map"; // why it isn't
    uint64_t mapVersion_ = ~uint64_t{0};
    double mapDotsAt_ = -1.0; // when the people were last placed (seconds)
    // Destinations: the categories; one's places (category_ isn't empty);
    // one place alone (chosen_ isn't -1). The page picks them.
    std::vector<Category> categories_;
    Rml::String categoriesNote_; // loading, failed
    Rml::String category_;
    Rml::String shownCategory_;
    Rml::String categoryName_;
    Rml::String categoryText_; // its description
    std::string maturity_;     // the places' (Status::maturity)
    bool hasMore_ = false;     // it has more places than those shown
    bool loadingMore_ = false;
    std::vector<Place> places_;
    std::vector<std::string> placeLocations_;
    uint64_t placesVersion_ = ~uint64_t{0};
    Rml::String placesNote_; // loading, failed, none
    int chosen_ = -1;        // the place shown alone (the page picks it); -1: the list
    int shownChosen_ = -2;
    Place pick_; // the chosen one
    bool inWorld_ = false;
    std::optional<std::string> teleport_;
    // Inventory: the folders opened from the root, and an item shown alone
    // (null: none). The page asks (invOpen, invUp, invBack).
    std::vector<Uuid> invPath_;
    Uuid invShown_;
    std::vector<InventoryEntry> invEntriesKnown_; // the lines, as the page has them
    Uuid invFolderShown_;
    uint64_t invVersion_ = ~uint64_t{0};
    size_t invPathShown_ = 0;
    std::vector<Rml::String> invCrumbs_;
    std::vector<InvEntry> invEntries_;
    Rml::String invNote_;
    bool invItemShown_ = false;
    InvItem invItem_;
    int invChosen_ = -1;          // the shown item's line (-1: none)
    Rml::String invFolderName_;   // the folder shown's (the root's "Inventory")
    Uuid invTarget_; // the item shown (a link's target)
    std::unordered_set<Uuid> invWornShown_;
    double invWornAt_ = -1.0; // when the lines' worn marks were last looked at (seconds)
    std::optional<InventoryAction> inventoryAction_;
    // Outfits: those in My Outfits, and one shown alone (null: none).
    std::vector<Uuid> outfitIds_;
    std::vector<OutfitCard> outfitCards_;
    Rml::String outfitsNote_;
    uint64_t outfitsVersion_ = ~uint64_t{0};
    Uuid outfitShown_;
    Uuid outfitShownBuilt_; // the one the page's items are of
    Uuid outfitBaseShown_;  // the outfit worn, as shown
    bool outfitPage_ = false;
    OutfitCard outfit_;
    std::vector<InvEntry> outfitItems_;
    Rml::String outfitNote_;
    bool outfitChanging_ = false;
    // Parcel.
    bool parcelKnown_ = false;
    Rml::String parcelName_;
    Rml::String parcelWhere_; // its region (and category)
    TextSpans parcelText_;    // its description
    Rml::String parcelImage_; // asset://..., empty: none
    Rml::String parcelOwner_;
    Rml::String parcelGroup_;
    Rml::String parcelArea_;
    Rml::String parcelPrims_;
    Rml::String parcelSale_; // empty: not for sale
    Rml::String parcelMusic_;
    std::vector<Rule> parcelRules_;
    Rml::String estateName_;
    Rml::String estateOwner_;    // empty: none said (mainland)
    Rml::String estateCovenant_; // whether it has one
    // Media.
    Rml::String musicUrl_; // empty: the parcel has none
    Rml::String musicState_;
    Rml::String musicDetail_; // format, rate, bitrate
    Rml::String musicStation_;
    Rml::String musicTitle_;
    Rml::String musicError_;
    bool musicOn_ = false; // playing (or trying to)
    int musicVolume_ = 50; // percent
    Rml::String musicAuto_;
    Rml::String videoUrl_; // empty: none
    Rml::String videoDetail_;
    Rml::String videoNote_;
    std::vector<MediaRow> primMedia_;
    Rml::String primMediaNote_;
    std::optional<MediaAction> mediaAction_;
    // About.
    std::string appName_{branding::kName};
    std::string version_;
    std::string builtWith_;
    std::vector<Rml::String> licenseNames_;
    // Each license in chunks of lines (readLicenses), the shown one's in
    // license_text.rml (laid over the page: placeLicenseText).
    std::vector<std::vector<Rml::String>> licenses_;
    int license_ = 0; // which is shown (the page picks it)
    int shownLicense_ = -1;
    std::vector<Rml::String> licenseChunks_;
    Rml::DataModelHandle licensesModel_;
    glm::vec4 licensePlaced_{0.0f}; // where it was put: x, y, width, height
    bool licenseFromTop_ = false;   // another license: back to its top
};

} // namespace viewer
