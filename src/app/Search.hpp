#pragma once

// Search (the main menu's Explore, Search): the grid's directory, as the
// legacy search asks it. Places (by traffic), upcoming events and groups,
// a page of results at a time (more asked for as wanted), each to see in
// full: a place's picture, region and description (ParcelInfoReply), an
// event's time, place and description (EventInfoReply), a group's charter
// and members (GroupProfileReply), and joining it.
//
// What to ask the grid is taken (takeQuery, takeDetails) and sent by the
// app, which gives back the query's id and the answers. Only those of the
// latest query count. Times are seconds on any one clock.

#include "viewer/core/Uuid.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace viewer
{

class Search
{
public:
    enum class Kind : uint8_t
    {
        Places,
        Events,
        Groups,
        People, // (the People tab's)
    };
    static std::optional<Kind> kindFrom(std::string_view key);
    static std::string_view kindKey(Kind kind);

    // No answer this long after asking: nothing was found.
    static constexpr double kQuietSeconds = 12.0;
    static constexpr int32_t kPage = 100; // results a page (more come with one over)

    // Looks for `text` (trimmed; at least 3 letters for places and groups,
    // as the grid wants; any for events) among a kind, of the maturities
    // `maturity` ("g", "gm", "gma") allows. False (and `problem` says
    // why) if it can't be asked.
    bool find(Kind kind, std::string_view text, std::string_view maturity, double now);
    // The next page, after the results so far.
    void more(double now);

    // To send: the query's kind, text as the grid takes it, its flags
    // (Session::kSearch*) and its first result; then sent() with the id
    // it went with.
    struct Query
    {
        Kind kind = Kind::Places;
        std::string text;
        uint32_t flags = 0;
        int32_t start = 0;
    };
    std::optional<Query> takeQuery() { return std::exchange(query_, std::nullopt); }
    void sent(const Uuid& id) { queryId_ = id; }

    // The answers' rows (null ids: the grid's "nothing found").
    struct PlaceRow
    {
        Uuid parcel;
        std::string name;
        bool forSale = false;
        float dwell = 0.0f; // traffic
    };
    struct EventRow
    {
        uint32_t event = 0;
        Uuid owner;
        std::string name;
        std::string date; // as the grid writes it
        uint32_t unixTime = 0;
    };
    struct GroupRow
    {
        Uuid group;
        std::string name;
        int32_t members = 0;
    };
    struct PersonRow
    {
        Uuid agent;
        std::string firstName;
        std::string lastName;
        bool online = false;
    };
    void places(const Uuid& query, const std::vector<PlaceRow>& rows);
    void events(const Uuid& query, const std::vector<EventRow>& rows);
    void groups(const Uuid& query, const std::vector<GroupRow>& rows);
    void people(const Uuid& query, const std::vector<PersonRow>& rows);
    void update(double now);

    // The results as shown: their name and a line about each.
    struct Result
    {
        std::string name;
        std::string detail;
        bool operator==(const Result&) const = default;
    };
    Kind kind() const { return kind_; }
    const std::string& text() const { return text_; }
    const std::vector<Result>& results() const { return results_; }
    // Each result's id (a place's parcel, a group, a person; an event's: none).
    std::vector<Uuid> ids() const;
    bool searching() const { return searching_; }
    bool hasMore() const { return hasMore_; }
    // What to say (nothing found, why it can't look, ...); empty: nothing.
    const std::string& problem() const { return problem_; }

    // One chosen, to see in full (its details asked for: takeDetails).
    void choose(size_t index);
    void back(); // to the results
    std::optional<size_t> chosen() const { return chosen_; }
    struct DetailsWanted
    {
        Kind kind = Kind::Places;
        Uuid id;            // a place's parcel, a group
        uint32_t event = 0; // an event
    };
    std::optional<DetailsWanted> takeDetails()
    {
        return std::exchange(detailsWanted_, std::nullopt);
    }

    // The details' answers.
    struct PlaceInfo
    {
        Uuid parcel;
        std::string name;
        std::string description;
        std::string region;
        glm::dvec3 global{0.0};
        Uuid snapshot;
        int32_t area = 0;
        uint8_t flags = 0; // its maturity: 0x2 adult, 0x1 moderate, else general
    };
    struct EventInfo
    {
        uint32_t event = 0;
        std::string name;
        std::string creator;
        std::string category;
        std::string description;
        std::string date;
        uint32_t duration = 0; // minutes
        uint32_t cover = 0;    // L$
        std::string region;
        glm::dvec3 global{0.0};
    };
    struct GroupInfo
    {
        Uuid group;
        std::string name;
        std::string charter;
        Uuid insignia;
        int32_t members = 0;
        int32_t fee = 0;
        bool open = false;
    };
    void placeInfo(const PlaceInfo& info);
    void eventInfo(const EventInfo& info);
    void groupInfo(const GroupInfo& info);

    // What's chosen, in full once it's come (nothing: not yet).
    struct Details
    {
        Kind kind = Kind::Places;
        std::string name;
        std::string description;
        std::vector<std::string> facts;   // lines: its region, date, members, ...
        Uuid picture;                     // a place's snapshot, a group's insignia
        std::optional<glm::dvec3> global; // where it is (a place, an event)
        Uuid group;                       // a group
        bool canJoin = false;             // open enrollment
        int32_t fee = 0;                  // to join
    };
    const std::optional<Details>& details() const { return details_; }

    // Changes when what's shown might have.
    uint64_t version() const { return version_; }

private:
    void ask(double now);
    void changed() { version_++; }
    // The chosen result's id (to match the details' answer).
    struct Found
    {
        Uuid id;
        uint32_t event = 0;
    };

    Kind kind_ = Kind::Places;
    std::string text_;
    std::string maturity_ = "g";
    int32_t start_ = 0;
    std::optional<Query> query_;
    Uuid queryId_;
    double askedAt_ = 0.0;
    bool searching_ = false;
    bool answered_ = false; // this page has had an answer
    int32_t pageRows_ = 0;  // rows this page
    bool hasMore_ = false;
    std::vector<Result> results_;
    std::vector<Found> found_;
    std::string problem_;
    std::optional<size_t> chosen_;
    std::optional<DetailsWanted> detailsWanted_;
    std::optional<Details> details_;
    uint64_t version_ = 0;
};

} // namespace viewer
