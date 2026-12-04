#include "SnapshotCamera.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>

namespace viewer
{

namespace
{

constexpr std::array<uint32_t, 5> kLines = {720, 1080, 1440, 2160, 4320};
constexpr std::array<uint32_t, 7> kRates = {1, 5, 10, 15, 20, 25, 30};
constexpr uint32_t kMaxTimer = 60;
// Put out: this far ahead of the
// eyes, a little below them, looking where they do.
constexpr float kOutAhead = 0.6f;
constexpr float kOutBelow = 0.1f;

uint32_t number(std::string_view text, uint32_t fallback)
{
    uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end == text.data() + text.size() ? value : fallback;
}

glm::quat levelYaw(const glm::quat& rotation)
{
    const glm::vec3 forward = rotation * glm::vec3(1.0f, 0.0f, 0.0f);
    const float yaw = std::atan2(forward.y, forward.x);
    return glm::angleAxis(yaw, glm::vec3(0.0f, 0.0f, 1.0f));
}

} // namespace

std::optional<SnapshotCamera::Placement> SnapshotCamera::placementFrom(std::string_view key)
{
    if(key == "world")
    {
        return Placement::World;
    }
    if(key == "avatar")
    {
        return Placement::Avatar;
    }
    return std::nullopt;
}

std::string_view SnapshotCamera::placementKey(Placement placement)
{
    return placement == Placement::Avatar ? "avatar" : "world";
}

glm::uvec2 SnapshotCamera::pictureSize(uint32_t lines, bool portrait)
{
    // 16:9, its width a whole number of pixels (720p: 1280).
    const uint32_t across = (lines * 16 + 8) / 9;
    return portrait ? glm::uvec2(lines, across) : glm::uvec2(across, lines);
}

uint32_t SnapshotCamera::linesFrom(std::string_view key)
{
    const uint32_t lines = number(key, 1080);
    return std::ranges::find(kLines, lines) != kLines.end() ? lines : 1080;
}

uint32_t SnapshotCamera::rateFrom(std::string_view key)
{
    const uint32_t rate = number(key, 15);
    return std::ranges::find(kRates, rate) != kRates.end() ? rate : 15;
}

uint32_t SnapshotCamera::timerFrom(std::string_view key)
{
    return std::min(number(key, 0), kMaxTimer);
}

uint32_t SnapshotCamera::stepRate(uint32_t rate, int steps)
{
    auto at = std::ranges::lower_bound(kRates, rate);
    auto index = static_cast<int>(at - kRates.begin());
    index = std::clamp(index + steps, 0, static_cast<int>(kRates.size()) - 1);
    return kRates[static_cast<size_t>(index)];
}

SnapshotCamera::Pose SnapshotCamera::relativeTo(const Pose& anchor, const Pose& pose) const
{
    const glm::quat inverse = glm::inverse(anchor.rotation);
    return {inverse * (pose.position - anchor.position), inverse * pose.rotation};
}

SnapshotCamera::Pose SnapshotCamera::usualPlace(const Anchors& anchors) const
{
    // Ahead of the eyes, level, looking the way they do (its screen to us).
    const glm::quat level = levelYaw(anchors.head.rotation);
    const glm::vec3 ahead = level * glm::vec3(1.0f, 0.0f, 0.0f);
    return {anchors.head.position + ahead * kOutAhead - glm::vec3(0.0f, 0.0f, kOutBelow), level};
}

void SnapshotCamera::open(const Anchors& anchors)
{
    open_ = true;
    dragged_.reset();
    place(usualPlace(anchors), anchors);
    nextFrame_ = 0.0;
}

void SnapshotCamera::close()
{
    open_ = false;
    dragged_.reset();
    timerEnds_.reset();
    shootNow_ = false;
    desktopView_ = false;
}

void SnapshotCamera::setPlacement(Placement placement, const Anchors& anchors)
{
    if(placement == placement_)
    {
        return;
    }
    if(!placed_)
    {
        placement_ = placement; // put where it goes once it's out
        return;
    }
    const Pose now = pose(anchors);
    placement_ = placement;
    dragged_.reset();
    place(now, anchors); // staying where it is
}

SnapshotCamera::Pose SnapshotCamera::pose(const Anchors& anchors) const
{
    if(dragged_ && anchors.hand)
    {
        const Pose& hand = *anchors.hand;
        return {hand.position + hand.rotation * dragged_->position,
                hand.rotation * dragged_->rotation};
    }
    if(placement_ == Placement::World)
    {
        return {glm::vec3(global_ - anchors.origin), worldRotation_};
    }
    // On the avatar: moving and turning with it.
    const Pose& anchor = anchors.avatar;
    return {anchor.position + anchor.rotation * local_.position, anchor.rotation * local_.rotation};
}

void SnapshotCamera::place(const Pose& pose, const Anchors& anchors)
{
    placed_ = true;
    if(placement_ == Placement::World)
    {
        global_ = anchors.origin + glm::dvec3(pose.position);
        worldRotation_ = pose.rotation;
        return;
    }
    local_ = relativeTo(anchors.avatar, pose);
}

void SnapshotCamera::grab(const Pose& hand, const Anchors& anchors)
{
    dragged_ = relativeTo(hand, pose(anchors));
}

void SnapshotCamera::letGo(const Anchors& anchors)
{
    if(!dragged_)
    {
        return;
    }
    const Pose now = pose(anchors);
    dragged_.reset();
    place(now, anchors);
}

bool SnapshotCamera::due(double now, uint32_t rate)
{
    if(!open_)
    {
        return false;
    }
    if(now < nextFrame_)
    {
        return false;
    }
    const double period = 1.0 / static_cast<double>(std::max(rate, 1u));
    // Keeping the cadence, unless it's fallen behind (then from now).
    nextFrame_ = nextFrame_ + period < now ? now + period : nextFrame_ + period;
    return true;
}

void SnapshotCamera::shutter(double now, uint32_t timerSeconds)
{
    if(!open_ || photo_ != Photo::None)
    {
        return;
    }
    if(timerEnds_)
    {
        timerEnds_.reset(); // stopped
        return;
    }
    if(timerSeconds == 0)
    {
        shootNow_ = true;
        return;
    }
    timerEnds_ = now + static_cast<double>(timerSeconds);
}

std::optional<double> SnapshotCamera::countdown(double now) const
{
    if(!timerEnds_)
    {
        return std::nullopt;
    }
    return std::max(0.0, *timerEnds_ - now);
}

bool SnapshotCamera::takePhoto(double now)
{
    if(!open_ || photo_ != Photo::None)
    {
        return false;
    }
    if(timerEnds_ && now >= *timerEnds_)
    {
        timerEnds_.reset();
        shootNow_ = true;
    }
    if(!shootNow_)
    {
        return false;
    }
    shootNow_ = false;
    photo_ = Photo::Developing;
    saved_ = false;
    uploaded_ = false;
    uploadAskedAt_.reset();
    status_.clear();
    return true;
}

void SnapshotCamera::developed()
{
    if(photo_ == Photo::Developing)
    {
        photo_ = Photo::Shown;
    }
}

void SnapshotCamera::askUpload(double now)
{
    if(photo_ == Photo::Shown && !uploaded_)
    {
        uploadAskedAt_ = now;
    }
}

bool SnapshotCamera::confirmUpload(double now)
{
    if(photo_ != Photo::Shown || uploaded_ || !uploadArmed(now))
    {
        return false;
    }
    uploadAskedAt_.reset();
    photo_ = Photo::Uploading;
    status_ = "Uploading...";
    return true;
}

void SnapshotCamera::uploaded(bool ok, std::string message)
{
    if(photo_ != Photo::Uploading)
    {
        return;
    }
    photo_ = Photo::Shown;
    uploaded_ = ok;
    status_ = std::move(message);
}

void SnapshotCamera::startSave()
{
    if(photo_ == Photo::Shown)
    {
        photo_ = Photo::Saving;
        status_ = "Saving...";
    }
}

void SnapshotCamera::saved(bool ok, std::string message)
{
    if(photo_ != Photo::Saving)
    {
        return;
    }
    photo_ = Photo::Shown;
    saved_ = saved_ || ok;
    status_ = std::move(message);
}

bool SnapshotCamera::discard()
{
    if(photo_ == Photo::Uploading || photo_ == Photo::Saving)
    {
        return false;
    }
    photo_ = Photo::None;
    uploadAskedAt_.reset();
    status_.clear();
    return true;
}

} // namespace viewer
