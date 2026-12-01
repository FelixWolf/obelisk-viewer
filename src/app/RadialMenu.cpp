#include "RadialMenu.hpp"

#include "PanelGeometry.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace viewer
{

namespace
{

// The layout, in panel pixels: Second Life's pie menu (as Firestorm draws
// it) at 210/96 its size, a disc with a hole in the middle.
constexpr float kSize = 460.0f;
constexpr float kMetersPerPixel = 0.0007f; // about 32 cm across (at scale 1)
constexpr float kRadius = 210.0f;          // the disc's
constexpr float kMiddle = 46.0f;           // the hole's
constexpr float kShade = kRadius * 1.09f;  // a submenu's band outside the disc
constexpr float kOuter = 230.0f;           // further out than this isn't on the menu
constexpr float kRing = 150.0f;            // as far out as a stick's cursor goes
constexpr float kDivider = 0.04f;          // a line between slices across (radians)
constexpr float kLine = 2.0f;              // the rings' lines (pixels)
// The slices' labels' middles, counterclockwise from the right (y up).
constexpr float kLabelScale = kRadius / 96.0f;
constexpr glm::vec2 kLabels[] = {{64, 0},  {45, 44},   {0, 73},  {-45, 44},
                                 {-63, 0}, {-45, -44}, {0, -73}, {45, -44}};
constexpr float kTextPixels = 22.0f;
constexpr float kLabelWidth = 124.0f; // wraps wider labels
// A stick pushed less far than this points at the middle.
constexpr float kStickDeadZone = 0.5f;
constexpr float kCursor = 9.0f; // its radius
const glm::vec4 kCursorColor{1.0f, 1.0f, 1.0f, 0.95f};

// Its colors (sRGB): the disc's fades out to its edge, the lines' and the
// pointed at slice's too.
const glm::vec4 kDiscColor{0.24f, 0.24f, 0.24f, 0.59f};
const glm::vec4 kEdgeColor{0.24f, 0.24f, 0.24f, 0.59f * 0.3f};
const glm::vec4 kLineColor{0.0f, 0.0f, 0.0f, 0.5f};
const glm::vec4 kHoverColor{0.72f, 0.72f, 0.74f, 0.3f};
const glm::vec4 kTextColor{1.0f, 1.0f, 1.0f, 1.0f};
const glm::vec4 kDisabledText{1.0f, 1.0f, 1.0f, 0.3f};
const glm::vec4 kTitleColor{1.0f, 1.0f, 1.0f, 0.7f};

constexpr float kStep = glm::two_pi<float>() / static_cast<float>(RadialMenu::kSlices);

} // namespace

void RadialMenu::setRoot(MenuItem root)
{
    root_ = std::move(root);
    levels_.clear();
    hovered_.reset();
    open_ = false;
}

void RadialMenu::open(const glm::mat4& frame)
{
    frame_ = frame;
    levels_ = {Level{&root_, 0}};
    hovered_.reset();
    open_ = true;
    shown_++;
}

void RadialMenu::close()
{
    open_ = false;
    levels_.clear();
    clearPoint();
}

const std::vector<MenuItem>& RadialMenu::shownItems() const
{
    static const std::vector<MenuItem> kNone;
    return levels_.empty() ? kNone : levels_.back().menu->children;
}

int RadialMenu::perPage() const
{
    const int count = static_cast<int>(shownItems().size());
    const int room = kSlices - (hasBack() ? 1 : 0);
    return count <= room ? room : room - 1; // the last slice turns the page
}

int RadialMenu::pages() const
{
    const int count = static_cast<int>(shownItems().size());
    const int per = perPage();
    return std::max(1, (count + per - 1) / per);
}

std::vector<RadialMenu::Slot> RadialMenu::slots() const
{
    std::vector<Slot> out(kSlices);
    const std::vector<MenuItem>& items = shownItems();
    const int total = pages();
    const int first = page() * perPage();
    const int last = std::min(static_cast<int>(items.size()), first + perPage());
    for(int i = first; i < last; i++)
    {
        const MenuItem& item = items[static_cast<size_t>(i)];
        out[static_cast<size_t>(i - first)] = {
            Slot::Kind::Item, &item,
            item.isSubmenu() ? item.shownLabel() + " >" : item.shownLabel(), item.isEnabled()};
    }
    // Going back in the last slice (down and right), as Second Life's
    // "< Back"; the next page before it.
    int corner = kSlices - 1;
    if(hasBack())
    {
        out[static_cast<size_t>(corner--)] = {Slot::Kind::Back, nullptr, "< Back", true};
    }
    if(total > 1)
    {
        out[static_cast<size_t>(corner)] = {Slot::Kind::NextPage, nullptr,
                                            std::format("More {}/{} >", page() + 1, total), true};
    }
    return out;
}

std::string RadialMenu::title() const
{
    return hasBack() ? levels_.back().menu->shownLabel() : std::string();
}

std::optional<int> RadialMenu::slotAt(glm::vec2 pixel) const
{
    const glm::vec2 from = pixel - glm::vec2(kSize * 0.5f);
    const float away = glm::length(from);
    if(away <= kMiddle)
    {
        return std::nullopt;
    }
    if(away > kOuter)
    {
        return std::nullopt;
    }
    // Counterclockwise from the right (pixels: y down), each slice
    // centered on its direction.
    const float angle = std::atan2(-from.y, from.x);
    const int slot = static_cast<int>(std::lround(angle / kStep));
    return ((slot % kSlices) + kSlices) % kSlices;
}

void RadialMenu::pointToward(glm::vec2 stick)
{
    if(!open_)
    {
        clearPoint();
        return;
    }
    // Within the dead zone: across the middle; past it: out over the
    // slices to the ring (y up to pixels' y down).
    const float pushed = std::min(glm::length(stick), 1.0f);
    const float away =
        pushed < kStickDeadZone
            ? pushed / kStickDeadZone * kMiddle
            : kMiddle + (pushed - kStickDeadZone) / (1.0f - kStickDeadZone) * (kRing - kMiddle);
    const glm::vec2 toward =
        pushed > 1e-4f ? glm::vec2(stick.x, -stick.y) / glm::length(stick) : glm::vec2(0.0f);
    cursor_ = glm::vec2(kSize * 0.5f) + toward * away;
    hovered_ = slotAt(*cursor_);
}

std::optional<glm::vec3> RadialMenu::pointRay(const glm::vec3& origin, const glm::vec3& direction)
{
    if(!open_)
    {
        return std::nullopt;
    }
    const auto hit = panelHit(frame_, glm::vec2(kSize), kMetersPerPixel * scale_, origin, direction);
    if(!hit)
    {
        return std::nullopt;
    }
    if(glm::length(hit->pixel - glm::vec2(kSize * 0.5f)) > kOuter)
    {
        clearPoint();
        return std::nullopt; // in the panel's corners: not on the menu
    }
    hovered_ = slotAt(hit->pixel);
    cursor_ = hit->pixel;
    return hit->position;
}

bool RadialMenu::choose()
{
    if(!open_ || !hovered_)
    {
        return false;
    }
    const int chosen = *hovered_;
    hovered_.reset();
    const std::vector<Slot> shown = slots();
    if(chosen < 0 || chosen >= static_cast<int>(shown.size()))
    {
        return false;
    }
    const Slot& slot = shown[static_cast<size_t>(chosen)];
    if(slot.kind == Slot::Kind::Back)
    {
        levels_.pop_back();
        shown_++;
        return true;
    }
    if(slot.kind == Slot::Kind::NextPage)
    {
        levels_.back().page = (levels_.back().page + 1) % pages();
        shown_++;
        return true;
    }
    if(!slot.item || !slot.enabled)
    {
        return false;
    }
    if(slot.item->isSubmenu())
    {
        levels_.push_back({slot.item, 0});
        shown_++;
        return true;
    }
    // The action may change what the menu holds: closed (if it closes)
    // before it runs.
    const std::function<void()> action = slot.item->action;
    if(!slot.item->keepOpen)
    {
        close();
    }
    if(action)
    {
        action();
    }
    return true;
}

render::Panel RadialMenu::panel() const
{
    // As Firestorm's PieMenu::draw: the disc; the pointed at slice; each
    // slice's line before it (a submenu's band outside); the labels; the
    // rings round the edge and the hole.
    render::Panel p;
    p.frame = frame_;
    p.size = glm::vec2(kSize);
    p.metersPerPixel = kMetersPerPixel * scale_;
    const glm::vec2 middle(kSize * 0.5f);
    auto wedge = [&](float inner, float outer, float from, float to, const glm::vec4& innerColor,
                     const glm::vec4& outerColor)
    { p.wedges.push_back({middle, inner, outer, from, to, innerColor, outerColor}); };
    const float round = glm::two_pi<float>();
    wedge(kMiddle, kRadius, 0.0f, round, kDiscColor, kEdgeColor);

    const std::vector<Slot> shown = slots();
    for(int i = 0; i < kSlices; i++)
    {
        const Slot& slot = shown[static_cast<size_t>(i)];
        const float start = kStep * static_cast<float>(i) - kStep * 0.5f;
        const float from = start + kDivider * 0.5f;
        const float to = start + kStep - kDivider * 0.5f;
        if(slot.kind == Slot::Kind::Item && slot.item->isSubmenu())
        {
            wedge(kRadius, kShade, from, to, kHoverColor, kHoverColor);
        }
        if(hovered_ == i && slot.enabled)
        {
            wedge(kMiddle, kRadius, from, to, kHoverColor, kEdgeColor);
        }
        wedge(kMiddle, kRadius, start - kDivider * 0.5f, start + kDivider * 0.5f, kLineColor,
              kEdgeColor);
        if(slot.kind != Slot::Kind::Empty)
        {
            const glm::vec2 at = kLabels[i] * kLabelScale;
            p.texts.push_back({slot.label, middle + glm::vec2(at.x, -at.y), kTextPixels,
                               slot.enabled ? kTextColor : kDisabledText, kLabelWidth, true});
        }
    }
    wedge(kRadius - kLine, kRadius, 0.0f, round, kLineColor, kEdgeColor);
    wedge(kMiddle - kLine * 0.5f, kMiddle + kLine * 0.5f, 0.0f, round, kEdgeColor, kLineColor);

    const std::string name = title();
    if(!name.empty())
    {
        p.texts.push_back({name, middle, kTextPixels * 0.7f, kTitleColor, kMiddle * 1.9f, true});
    }
    if(cursor_)
    {
        // Over the slices and their labels.
        p.over.push_back(
            {*cursor_ - glm::vec2(kCursor), glm::vec2(kCursor * 2.0f), kCursorColor, kCursor});
    }
    return p;
}

} // namespace viewer
