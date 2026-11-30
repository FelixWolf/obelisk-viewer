#include "Gestures.hpp"

#include "viewer/core/Log.hpp"

#include <algorithm>
#include <charconv>

namespace viewer
{

namespace
{

constexpr int kGestureVersion = 2;
// Waits that end anyway (LLGestureMgr's MAX_WAIT_ANIM_SECS and
// MAX_WAIT_KEY_SECS).
constexpr double kMaxWaitAnimations = 30.0;
constexpr double kMaxWaitRelease = 600.0;

// The text a line at a time (as LLDataPackerAsciiBuffer reads it).
class Lines
{
public:
    explicit Lines(std::string_view text) : text_(text) {}

    std::optional<std::string_view> next()
    {
        if(at_ >= text_.size())
        {
            return std::nullopt;
        }
        const size_t end = std::min(text_.find('\n', at_), text_.size());
        std::string_view line = text_.substr(at_, end - at_);
        at_ = end + 1;
        if(!line.empty() && line.back() == '\r')
        {
            line.remove_suffix(1); // saved on Windows, some of them
        }
        return line;
    }

    template <typename T>
    std::optional<T> number()
    {
        const auto line = next();
        if(!line)
        {
            return std::nullopt;
        }
        T value{};
        const char* begin = line->data();
        const char* end = line->data() + line->size();
        while(begin != end && *begin == ' ')
        {
            begin++;
        }
        const auto [ptr, ec] = std::from_chars(begin, end, value);
        if(ec != std::errc())
        {
            return std::nullopt;
        }
        return value;
    }

    std::optional<Uuid> uuid()
    {
        const auto line = next();
        if(!line)
        {
            return std::nullopt;
        }
        return line->empty() ? std::optional(Uuid()) : Uuid::parse(*line);
    }

private:
    std::string_view text_;
    size_t at_ = 0;
};

} // namespace

std::optional<Gesture> parseGesture(std::string_view text)
{
    Lines lines(text);
    if(lines.number<int>() != kGestureVersion)
    {
        return std::nullopt;
    }
    Gesture g;
    const auto key = lines.number<int>();
    const auto mask = lines.number<uint32_t>();
    const auto trigger = lines.next();
    const auto replacement = lines.next();
    const auto count = lines.number<int>();
    if(!key || !mask || !trigger || !replacement || !count || *count < 0)
    {
        return std::nullopt;
    }
    g.key = *key;
    g.mask = *mask;
    g.trigger = std::string(*trigger);
    g.replacement = std::string(*replacement);
    for(int i = 0; i < *count; i++)
    {
        const auto type = lines.number<int>();
        GestureStep step;
        switch(type.value_or(-1))
        {
        case 0:
        case 1:
        {
            const auto name = lines.next();
            const auto asset = lines.uuid();
            const auto flags = lines.number<uint32_t>();
            if(!name || !asset || !flags)
            {
                return std::nullopt;
            }
            step.kind = *type == 0 ? GestureStep::Kind::Animation : GestureStep::Kind::Sound;
            step.text = std::string(*name);
            step.asset = *asset;
            step.flags = *flags;
            break;
        }
        case 2:
        {
            const auto said = lines.next();
            const auto flags = lines.number<uint32_t>();
            if(!said || !flags)
            {
                return std::nullopt;
            }
            step.kind = GestureStep::Kind::Chat;
            step.text = std::string(*said);
            step.flags = *flags;
            break;
        }
        case 3:
        {
            const auto seconds = lines.number<float>();
            const auto flags = lines.number<uint32_t>();
            if(!seconds || !flags)
            {
                return std::nullopt;
            }
            step.kind = GestureStep::Kind::Wait;
            step.seconds = *seconds;
            step.flags = *flags;
            break;
        }
        default:
            return std::nullopt;
        }
        g.steps.push_back(std::move(step));
    }
    return g;
}

GesturePlayer::GesturePlayer(Gesture gesture, bool byKey)
    : gesture_(std::move(gesture)), byKey_(byKey)
{
}

bool GesturePlayer::step(double now, const std::unordered_set<Uuid>& playing,
                         const GestureActions& actions)
{
    // Started ones that stopped; requested ones that started.
    std::erase_if(started_, [&](const Uuid& id) { return !playing.contains(id); });
    for(auto it = requested_.begin(); it != requested_.end();)
    {
        if(playing.contains(*it))
        {
            started_.insert(*it);
            it = requested_.erase(it);
        }
        else
        {
            ++it;
        }
    }
    // (Asked for this step counts at once, as the official viewer's.)
    auto animating = [&] { return !requested_.empty() || !started_.empty(); };

    while(true)
    {
        if(current_ >= gesture_.steps.size())
        {
            // At the end: done once its animations are.
            return animating();
        }
        if(waitingRelease_)
        {
            if(!released_ && now - waitFrom_ <= kMaxWaitRelease)
            {
                return true;
            }
            waitingRelease_ = false;
            current_++;
            continue;
        }
        if(waitingAnimations_)
        {
            if(animating() && now - waitFrom_ <= kMaxWaitAnimations)
            {
                return true;
            }
            waitingAnimations_ = false;
            current_++;
            continue;
        }
        const GestureStep& s = gesture_.steps[current_];
        if(waitingTime_)
        {
            if(now - waitFrom_ <= static_cast<double>(s.seconds))
            {
                return true;
            }
            waitingTime_ = false;
            current_++;
            continue;
        }

        switch(s.kind)
        {
        case GestureStep::Kind::Animation:
            if(!s.asset.isNull())
            {
                const bool start = (s.flags & kGestureAnimationStop) == 0;
                if(actions.animate)
                {
                    actions.animate(s.asset, start);
                }
                if(start)
                {
                    requested_.insert(s.asset);
                }
                else
                {
                    requested_.erase(s.asset);
                }
            }
            current_++;
            break;
        case GestureStep::Kind::Sound:
            if(!s.asset.isNull() && actions.sound)
            {
                actions.sound(s.asset);
            }
            current_++;
            break;
        case GestureStep::Kind::Chat:
            if(actions.say)
            {
                actions.say(s.text);
            }
            current_++;
            break;
        case GestureStep::Kind::Wait:
            waitFrom_ = now;
            // A key's release is only waited for once a run, so the gesture
            // can't wait forever.
            if(byKey_ && !waitedRelease_ && (s.flags & kGestureWaitKeyRelease) != 0)
            {
                waitingRelease_ = true;
                waitedRelease_ = true;
            }
            else if((s.flags & kGestureWaitTime) != 0)
            {
                waitingTime_ = true;
            }
            else if((s.flags & kGestureWaitAnimations) != 0)
            {
                waitingAnimations_ = true;
            }
            else
            {
                current_++;
            }
            break;
        }
    }
}

void GesturePlayer::stop(const GestureActions& actions)
{
    if(actions.animate)
    {
        for(const Uuid& id : requested_)
        {
            actions.animate(id, false);
        }
        for(const Uuid& id : started_)
        {
            actions.animate(id, false);
        }
    }
    requested_.clear();
    started_.clear();
    current_ = gesture_.steps.size();
}

std::string gestureKey(std::string_view name)
{
    std::string out;
    out.reserve(name.size());
    for(size_t i = 0; i < name.size(); i++)
    {
        char c = name[i];
        if(c == '%' && i + 2 < name.size())
        {
            int value = 0;
            const auto [ptr, ec] =
                std::from_chars(name.data() + i + 1, name.data() + i + 3, value, 16);
            if(ec == std::errc() && ptr == name.data() + i + 3)
            {
                c = static_cast<char>(value);
                i += 2;
            }
        }
        if(c == ' ')
        {
            c = '_';
        }
        if(c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
        out += c;
    }
    return out;
}

Gestures::Gestures(net::HttpClient& http) : requests_(std::make_unique<net::HttpRequestGroup>(http))
{
}

Gestures::~Gestures()
{
    requests_->cancelAll();
}

void Gestures::setActive(std::vector<Active> active, const GestureActions& actions)
{
    clear(actions);
    active_ = std::move(active);
    for(const Active& a : active_)
    {
        entries_.push_back({a});
    }
}

void Gestures::setName(const Uuid& item, std::string name)
{
    for(Active& a : active_)
    {
        if(a.item == item)
        {
            a.name = name;
        }
    }
    for(Entry& e : entries_)
    {
        if(e.active.item == item)
        {
            e.active.name = name;
        }
    }
}

void Gestures::setViewerAssetUrl(std::string url)
{
    if(url == viewerAssetUrl_)
    {
        return;
    }
    viewerAssetUrl_ = std::move(url);
    // Those that failed may load from the new region's.
    for(Entry& e : entries_)
    {
        e.failed = e.failed && viewerAssetUrl_.empty();
    }
}

Gestures::Entry* Gestures::find(std::string_view name)
{
    const std::string key = gestureKey(name);
    for(Entry& e : entries_)
    {
        if(!e.active.name.empty() && gestureKey(e.active.name) == key)
        {
            return &e;
        }
    }
    return nullptr;
}

const Gestures::Entry* Gestures::find(std::string_view name) const
{
    return const_cast<Gestures*>(this)->find(name);
}

bool Gestures::press(std::string_view name)
{
    Entry* e = find(name);
    if(!e)
    {
        return false;
    }
    e->asked = std::string(name);
    if(!e->player)
    {
        e->pressed = true; // started by update(), once loaded
    }
    return true;
}

bool Gestures::release(std::string_view name)
{
    Entry* e = find(name);
    if(!e)
    {
        return false;
    }
    e->pressed = false;
    if(e->player)
    {
        e->player->release();
    }
    return true;
}

bool Gestures::playing(std::string_view name) const
{
    const Entry* e = find(name);
    return e && (e->player || e->pressed);
}

void Gestures::load(Entry& e)
{
    if(e.loading || e.failed || e.gesture || viewerAssetUrl_.empty())
    {
        return;
    }
    e.loading = true;
    net::HttpRequest r{.method = net::HttpMethod::Get,
                       .url = viewerAssetUrl_ + "/?gesture_id=" + e.active.asset.toString()};
    requests_->send(std::move(r),
                    [queue = loaded_, asset = e.active.asset](net::HttpResponse&& response)
                    { queue->push({asset, std::move(response)}); });
}

void Gestures::update(double now, const std::unordered_set<Uuid>& playing,
                      const GestureActions& actions)
{
    std::vector<Loaded> loaded;
    loaded_->drain(loaded);
    for(Loaded& l : loaded)
    {
        for(Entry& e : entries_)
        {
            if(e.active.asset != l.asset || !e.loading)
            {
                continue;
            }
            e.loading = false;
            e.gesture = l.response.ok() ? parseGesture(l.response.bodyText()) : std::nullopt;
            if(!e.gesture)
            {
                e.failed = true;
                log::warn("gesture {} ({}) couldn't be loaded: {}", e.active.name,
                          e.active.asset.toString(),
                          l.response.ok() ? std::string("not a gesture")
                                          : std::to_string(l.response.status));
            }
        }
    }

    for(Entry& e : entries_)
    {
        if(e.pressed && !e.player)
        {
            if(!e.gesture)
            {
                load(e);
                if(e.failed)
                {
                    e.pressed = false;
                    changes_.emplace_back(e.asked, false);
                }
                continue;
            }
            e.pressed = false;
            e.player.emplace(*e.gesture, true);
            changes_.emplace_back(e.asked, true);
        }
        if(e.player && !e.player->step(now, playing, actions))
        {
            e.player.reset();
            changes_.emplace_back(e.asked, false);
        }
    }
}

void Gestures::clear(const GestureActions& actions)
{
    requests_->cancelAll();
    std::vector<Loaded> dropped;
    loaded_->drain(dropped);
    for(Entry& e : entries_)
    {
        if(e.player)
        {
            e.player->stop(actions);
            changes_.emplace_back(e.asked, false);
        }
        else if(e.pressed)
        {
            changes_.emplace_back(e.asked, false);
        }
    }
    entries_.clear();
    active_.clear();
}

} // namespace viewer
