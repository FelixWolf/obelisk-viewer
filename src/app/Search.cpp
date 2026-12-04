#include "Search.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace viewer
{

namespace
{

// The directory's flags (as Session::kSearch*).
constexpr uint32_t kEvents = 1u << 3;
constexpr uint32_t kGroups = 1u << 4;
constexpr uint32_t kPeople = 1u << 0;
constexpr uint32_t kDateEvents = 1u << 5;
constexpr uint32_t kDwellSort = 1u << 10;
constexpr uint32_t kIncludeG = 1u << 24;
constexpr uint32_t kIncludeM = 1u << 25;
constexpr uint32_t kIncludeA = 1u << 26;
// Places and groups are only looked for by this many letters or more.
constexpr size_t kShortest = 3;

std::string_view trimmed(std::string_view text)
{
    while(!text.empty() && (text.front() == ' ' || text.front() == '\t'))
    {
        text.remove_prefix(1);
    }
    while(!text.empty() && (text.back() == ' ' || text.back() == '\t'))
    {
        text.remove_suffix(1);
    }
    return text;
}

uint32_t maturityFlags(std::string_view maturity)
{
    uint32_t flags = kIncludeG;
    if(maturity.find('m') != std::string_view::npos)
    {
        flags |= kIncludeM;
    }
    if(maturity.find('a') != std::string_view::npos)
    {
        flags |= kIncludeA;
    }
    return flags;
}

// Where in its region a global position is ("Region (x, y, z)").
std::string placeIn(std::string_view region, const glm::dvec3& global)
{
    const double x = global.x - std::floor(global.x / 256.0) * 256.0;
    const double y = global.y - std::floor(global.y / 256.0) * 256.0;
    return std::format("{} ({:.0f}, {:.0f}, {:.0f})", region.empty() ? "A region" : region, x, y,
                       global.z);
}

} // namespace

std::optional<Search::Kind> Search::kindFrom(std::string_view key)
{
    if(key == "places")
    {
        return Kind::Places;
    }
    if(key == "events")
    {
        return Kind::Events;
    }
    if(key == "groups")
    {
        return Kind::Groups;
    }
    if(key == "people")
    {
        return Kind::People;
    }
    return std::nullopt;
}

std::string_view Search::kindKey(Kind kind)
{
    switch(kind)
    {
    case Kind::Events:
        return "events";
    case Kind::Groups:
        return "groups";
    case Kind::People:
        return "people";
    case Kind::Places:
        break;
    }
    return "places";
}

bool Search::find(Kind kind, std::string_view text, std::string_view maturity, double now)
{
    text = trimmed(text);
    kind_ = kind;
    text_ = std::string(text);
    maturity_ = std::string(maturity);
    results_.clear();
    found_.clear();
    chosen_.reset();
    details_.reset();
    detailsWanted_.reset();
    queryId_ = {};
    searching_ = false;
    hasMore_ = false;
    problem_.clear();
    changed();
    if(kind != Kind::Events && text.size() < kShortest)
    {
        problem_ = std::format("Type at least {} letters to look for.", kShortest);
        return false;
    }
    start_ = 0;
    ask(now);
    return true;
}

void Search::more(double now)
{
    if(!hasMore_ || searching_)
    {
        return;
    }
    start_ += kPage;
    ask(now);
}

void Search::ask(double now)
{
    Query q;
    q.kind = kind_;
    q.start = start_;
    const uint32_t maturity = maturityFlags(maturity_);
    switch(kind_)
    {
    case Kind::Places:
        q.text = text_;
        q.flags = maturity | kDwellSort;
        break;
    case Kind::Events:
        // Upcoming ones ("u"), any category (0), with the text.
        q.text = std::format("u|0|{}", text_);
        q.flags = maturity | kDateEvents | kEvents;
        break;
    case Kind::Groups:
        q.text = text_;
        q.flags = maturity | kGroups;
        break;
    case Kind::People:
        q.text = text_;
        q.flags = kPeople;
        break;
    }
    query_ = std::move(q);
    queryId_ = {};
    askedAt_ = now;
    searching_ = true;
    answered_ = false;
    pageRows_ = 0;
    hasMore_ = false;
    changed();
}

void Search::places(const Uuid& query, const std::vector<PlaceRow>& rows)
{
    if(query.isNull() || query != queryId_ || kind_ != Kind::Places)
    {
        return;
    }
    answered_ = true;
    searching_ = false;
    for(const PlaceRow& row : rows)
    {
        if(row.parcel.isNull())
        {
            continue; // "nothing found"
        }
        if(++pageRows_ > kPage)
        {
            hasMore_ = true; // the one over: more to come
            continue;
        }
        std::string detail = std::format("Traffic {:.0f}", row.dwell);
        if(row.forSale)
        {
            detail += " · For sale";
        }
        results_.push_back({row.name, std::move(detail)});
        found_.push_back({row.parcel, 0});
    }
    problem_ = results_.empty() ? std::format("No places found for \"{}\".", text_) : std::string();
    changed();
}

void Search::events(const Uuid& query, const std::vector<EventRow>& rows)
{
    if(query.isNull() || query != queryId_ || kind_ != Kind::Events)
    {
        return;
    }
    answered_ = true;
    searching_ = false;
    for(const EventRow& row : rows)
    {
        if(row.event == 0 && row.owner.isNull())
        {
            continue;
        }
        if(++pageRows_ > kPage)
        {
            hasMore_ = true;
            continue;
        }
        results_.push_back({row.name, row.date});
        found_.push_back({{}, row.event});
    }
    problem_ = !results_.empty() ? std::string()
               : text_.empty()   ? std::string("No upcoming events found.")
                                 : std::format("No upcoming events found for \"{}\".", text_);
    changed();
}

void Search::groups(const Uuid& query, const std::vector<GroupRow>& rows)
{
    if(query.isNull() || query != queryId_ || kind_ != Kind::Groups)
    {
        return;
    }
    answered_ = true;
    searching_ = false;
    for(const GroupRow& row : rows)
    {
        if(row.group.isNull())
        {
            continue;
        }
        if(++pageRows_ > kPage)
        {
            hasMore_ = true;
            continue;
        }
        results_.push_back({row.name, row.members == 1 ? std::string("1 member")
                                                       : std::format("{} members", row.members)});
        found_.push_back({row.group, 0});
    }
    problem_ = results_.empty() ? std::format("No groups found for \"{}\".", text_) : std::string();
    changed();
}

void Search::people(const Uuid& query, const std::vector<PersonRow>& rows)
{
    if(query.isNull() || query != queryId_ || kind_ != Kind::People)
    {
        return;
    }
    answered_ = true;
    searching_ = false;
    for(const PersonRow& row : rows)
    {
        if(row.agent.isNull())
        {
            continue;
        }
        if(++pageRows_ > kPage)
        {
            hasMore_ = true;
            continue;
        }
        // "First Last", or the first alone for a username (Resident).
        const std::string name = row.lastName.empty() || row.lastName == "Resident"
                                     ? row.firstName
                                     : row.firstName + " " + row.lastName;
        results_.push_back({name, row.online ? std::string("Online") : std::string()});
        found_.push_back({row.agent, 0});
    }
    problem_ = results_.empty() ? std::format("Nobody found for \"{}\".", text_) : std::string();
    changed();
}

std::vector<Uuid> Search::ids() const
{
    std::vector<Uuid> out;
    for(const Found& f : found_)
    {
        out.push_back(f.id);
    }
    return out;
}

void Search::update(double now)
{
    if(searching_ && !answered_ && now - askedAt_ > kQuietSeconds)
    {
        searching_ = false;
        if(results_.empty())
        {
            problem_ = "No answer came. Try again in a moment.";
        }
        changed();
    }
}

void Search::choose(size_t index)
{
    if(index >= found_.size())
    {
        return;
    }
    chosen_ = index;
    details_.reset();
    detailsWanted_ = DetailsWanted{kind_, found_[index].id, found_[index].event};
    changed();
}

void Search::back()
{
    chosen_.reset();
    details_.reset();
    detailsWanted_.reset();
    changed();
}

void Search::placeInfo(const PlaceInfo& info)
{
    if(!chosen_ || kind_ != Kind::Places || found_[*chosen_].id != info.parcel)
    {
        return;
    }
    Details d;
    d.kind = Kind::Places;
    d.name = info.name;
    d.description = info.description;
    d.picture = info.snapshot;
    d.global = info.global;
    d.facts.push_back(placeIn(info.region, info.global));
    d.facts.push_back((info.flags & 0x2) ? "Adult" : (info.flags & 0x1) ? "Moderate" : "General");
    if(info.area > 0)
    {
        d.facts.push_back(std::format("{} m²", info.area));
    }
    details_ = std::move(d);
    changed();
}

void Search::eventInfo(const EventInfo& info)
{
    if(!chosen_ || kind_ != Kind::Events || found_[*chosen_].event != info.event)
    {
        return;
    }
    Details d;
    d.kind = Kind::Events;
    d.name = info.name;
    d.description = info.description;
    d.global = info.global;
    d.facts.push_back(info.date);
    if(info.duration > 0)
    {
        d.facts.push_back(
            info.duration % 60 == 0
                ? std::format("For {} h", info.duration / 60)
                : std::format("For {} h {} min", info.duration / 60, info.duration % 60));
    }
    d.facts.push_back(placeIn(info.region, info.global));
    if(!info.category.empty())
    {
        d.facts.push_back(info.category);
    }
    if(info.cover > 0)
    {
        d.facts.push_back(std::format("Cover charge: L${}", info.cover));
    }
    if(!info.creator.empty())
    {
        d.facts.push_back(std::format("Hosted by {}", info.creator));
    }
    details_ = std::move(d);
    changed();
}

void Search::groupInfo(const GroupInfo& info)
{
    if(!chosen_ || kind_ != Kind::Groups || found_[*chosen_].id != info.group)
    {
        return;
    }
    Details d;
    d.kind = Kind::Groups;
    d.name = info.name;
    d.description = info.charter;
    d.picture = info.insignia;
    d.group = info.group;
    d.canJoin = info.open;
    d.fee = std::max(info.fee, 0);
    d.facts.push_back(info.members == 1 ? std::string("1 member")
                                        : std::format("{} members", info.members));
    d.facts.push_back(!info.open     ? std::string("By invitation only")
                      : info.fee > 0 ? std::format("Anyone may join, for L${}", info.fee)
                                     : std::string("Anyone may join, free"));
    details_ = std::move(d);
    changed();
}

} // namespace viewer
