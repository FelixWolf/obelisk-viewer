#include "AvatarProfiles.hpp"

#include "viewer/core/Log.hpp"
#include "viewer/llsd/Serialization.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <utility>

namespace viewer
{

namespace
{

constexpr int kLindenEmployee = 3; // charter_member's index for Lindens

std::string lower(std::string s)
{
    std::ranges::transform(s, s.begin(), [](char c)
                           { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return s;
}

std::string count(int n, const char* one, const char* many)
{
    return std::format("{} {}", n, n == 1 ? one : many);
}

} // namespace

std::optional<AvatarProfile> parseAvatarProfile(const llsd::Value& r, const Uuid& asked)
{
    // As LLAvatarPropertiesProcessor::requestAvatarPropertiesCoro: a reply
    // without the id asked about isn't one.
    if(!r.has("id") || r["id"].asUuid() != asked)
    {
        return std::nullopt;
    }
    AvatarProfile p;
    p.id = asked;
    p.image = r["sl_image_id"].asUuid();
    p.firstLifeImage = r["fl_image_id"].asUuid();
    p.partner = r["partner_id"].asUuid();
    p.about = r["sl_about_text"].asString();
    p.firstLifeAbout = r["fl_about_text"].asString();
    if(r.has("member_since"))
    {
        p.bornOn = std::chrono::floor<std::chrono::days>(r["member_since"].asDate());
    }
    p.hideAge = r["hide_age"].asBoolean();
    p.customerType = r["customer_type"].asString();
    p.online = r["online"].asBoolean();
    p.identified = r["identified"].asBoolean();
    p.transacted = r["transacted"].asBoolean();
    // charter_member isn't there when a caption is.
    if(r.has("charter_member"))
    {
        p.captionIndex = r["charter_member"].asInteger();
    }
    else if(r.has("caption"))
    {
        p.caption = r["caption"].asString();
    }
    if(const llsd::Array* groups = r["groups"].get<llsd::Array>())
    {
        for(const llsd::Value& g : *groups)
        {
            p.groups.push_back({g["id"].asUuid(), g["name"].asString(), g["image_id"].asUuid()});
        }
    }
    if(const llsd::Array* picks = r["picks"].get<llsd::Array>())
    {
        for(const llsd::Value& pick : *picks)
        {
            p.picks.push_back({pick["id"].asUuid(), pick["name"].asString()});
        }
    }
    return p;
}

std::string pickLocation(const PickInfo& pick)
{
    std::string out = pick.parcelName;
    if(!pick.simName.empty())
    {
        out += (out.empty() ? "" : ", ") + pick.simName;
    }
    if(pick.global != glm::dvec3(0.0))
    {
        // Within its region (regions are 256 m across).
        const auto local = [](double v)
        { return static_cast<long>(std::lround(std::fmod(v, 256.0))); };
        out += std::format("{}({}, {}, {})", out.empty() ? "" : " ", local(pick.global.x),
                           local(pick.global.y), std::lround(pick.global.z));
    }
    return out;
}

std::string accountType(const AvatarProfile& p)
{
    if(!p.caption.empty())
    {
        return p.caption;
    }
    static constexpr std::array<const char*, 4> kTypes = {"Resident", "Trial", "Charter Member",
                                                          "Linden Lab Employee"};
    return kTypes[static_cast<size_t>(std::clamp(p.captionIndex, 0, 3))];
}

std::string paymentInfo(const AvatarProfile& p)
{
    if(!p.caption.empty() || p.captionIndex == kLindenEmployee)
    {
        return {};
    }
    return p.transacted   ? "Payment info used"
           : p.identified ? "Payment info on file"
                          : "No payment info on file";
}

std::string profileBadge(const AvatarProfile& p)
{
    using namespace std::chrono;
    constexpr sys_days kSecondLifeOpened = 2003y / June / 23;
    const std::string customer = lower(p.customerType);
    if(p.captionIndex == kLindenEmployee && p.caption.empty())
    {
        return "Linden";
    }
    if(p.bornOn && *p.bornOn < kSecondLifeOpened)
    {
        return "Beta";
    }
    if(customer == "beta_lifetime")
    {
        return "Beta Lifetime";
    }
    if(customer == "lifetime")
    {
        return "Lifetime";
    }
    if(customer == "secondlifetime_premium")
    {
        return "Premium Lifetime";
    }
    if(customer == "secondlifetime_premium_plus")
    {
        return "Premium Plus Lifetime";
    }
    return {};
}

std::string profileAge(std::chrono::sys_days bornOn, std::chrono::sys_days today)
{
    // LLDateUtil::ageFromDate: grade-school subtraction, borrowing from the
    // left.
    using namespace std::chrono;
    const year_month_day born(bornOn);
    const year_month_day now(today);
    if(today < bornOn)
    {
        return "Joined today";
    }
    int nowYear = static_cast<int>(now.year());
    int nowMonth = static_cast<int>(static_cast<unsigned>(now.month()));
    int days = static_cast<int>(static_cast<unsigned>(now.day())) -
               static_cast<int>(static_cast<unsigned>(born.day()));
    if(days < 0)
    {
        nowMonth -= 1;
        if(nowMonth == 0)
        {
            nowYear -= 1;
            nowMonth = 12;
        }
        const year_month_day_last last(year(nowYear),
                                       month_day_last(month(static_cast<unsigned>(nowMonth))));
        days += static_cast<int>(static_cast<unsigned>(last.day()));
    }
    int months = nowMonth - static_cast<int>(static_cast<unsigned>(born.month()));
    if(months < 0)
    {
        nowYear -= 1;
        months += 12;
    }
    const int years = nowYear - static_cast<int>(born.year());
    if(years > 0)
    {
        return months > 0 ? count(years, "year", "years") + " " + count(months, "month", "months")
                          : count(years, "year", "years");
    }
    if(months > 0)
    {
        return count(months, "month", "months");
    }
    if(days >= 7)
    {
        return count(days / 7, "week", "weeks");
    }
    if(days > 0)
    {
        return count(days, "day", "days");
    }
    return "Joined today";
}

std::string profileBirthday(std::chrono::sys_days bornOn, bool withYear)
{
    static constexpr std::array<const char*, 12> kMonths = {
        "January", "February", "March",     "April",   "May",      "June",
        "July",    "August",   "September", "October", "November", "December"};
    const std::chrono::year_month_day d(bornOn);
    const char* month = kMonths[(static_cast<unsigned>(d.month()) + 11) % 12];
    const unsigned day = static_cast<unsigned>(d.day());
    return withYear ? std::format("{} {}, {}", month, day, static_cast<int>(d.year()))
                    : std::format("{} {}", month, day);
}

AvatarProfiles::AvatarProfiles(net::HttpClient& http)
    : http_(http), requests_(std::make_unique<net::HttpRequestGroup>(http))
{
}

void AvatarProfiles::request(const Uuid& who, bool again)
{
    if(who.isNull())
    {
        return;
    }
    auto [it, added] = entries_.try_emplace(who);
    if(!added && !again && it->second.state != State::Failed)
    {
        return; // here, or on its way
    }
    it->second.state = State::Loading;
    if(std::ranges::find(wanted_, who) == wanted_.end())
    {
        wanted_.push_back(who);
    }
}

void AvatarProfiles::update(std::string_view capability)
{
    if(!capability.empty())
    {
        for(const Uuid& who : wanted_)
        {
            net::HttpRequest request{.url = std::format("{}/{}", capability, who.toString())};
            request.headers.add("Accept", std::string(llsd::kXmlContentType));
            requests_->send(std::move(request),
                            [answers = answers_, who](net::HttpResponse&& response)
                            {
                                Answer a{who, std::nullopt};
                                if(response.ok())
                                {
                                    if(const auto reply = llsd::parse(response.bodyText()))
                                    {
                                        a.profile = parseAvatarProfile(*reply, who);
                                    }
                                }
                                answers->push(std::move(a));
                            });
        }
        wanted_.clear();
    }
    std::vector<Answer> answers;
    answers_->drain(answers);
    for(Answer& a : answers)
    {
        Entry& e = entries_[a.who];
        if(a.profile)
        {
            for(const AvatarProfile::Pick& pick : a.profile->picks)
            {
                pickRequests_.push_back({a.who, pick.id});
            }
            e.profile = std::move(*a.profile);
            e.known = true;
            e.state = State::Ready;
        }
        else
        {
            log::info("the profile of {} couldn't be had", a.who.toString());
            e.state = e.known ? State::Ready : State::Failed; // the last good one stays
        }
        version_++;
    }
}

const AvatarProfiles::Entry* AvatarProfiles::find(const Uuid& who) const
{
    const auto it = entries_.find(who);
    return it == entries_.end() ? nullptr : &it->second;
}

void AvatarProfiles::pickInfo(PickInfo info)
{
    const Uuid id = info.id;
    picks_[id] = std::move(info);
    version_++;
}

const PickInfo* AvatarProfiles::pick(const Uuid& id) const
{
    const auto it = picks_.find(id);
    return it == picks_.end() ? nullptr : &it->second;
}

void AvatarProfiles::clear()
{
    requests_ = std::make_unique<net::HttpRequestGroup>(http_);
    answers_ = std::make_shared<MessageQueue<Answer>>();
    entries_.clear();
    wanted_.clear();
    picks_.clear();
    pickRequests_.clear();
    version_++;
}

} // namespace viewer
