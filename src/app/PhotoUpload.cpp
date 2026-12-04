#include "PhotoUpload.hpp"

#include "viewer/core/Log.hpp"
#include "viewer/image/J2kEncoder.hpp"
#include "viewer/image/Resize.hpp"
#include "viewer/llsd/Serialization.hpp"
#include "viewer/llsd/Value.hpp"

#include <algorithm>
#include <cstring>
#include <format>

namespace viewer
{

namespace
{

// Permissions (llpermissionsflags.h): the next owner may copy, change,
// give and move it; nobody else may do anything.
constexpr int32_t kPermModify = 1 << 14;
constexpr int32_t kPermCopy = 1 << 15;
constexpr int32_t kPermTransfer = 1 << 13;
constexpr int32_t kPermMove = 1 << 19;

} // namespace

PhotoUpload::~PhotoUpload() = default;

glm::uvec2 PhotoUpload::sizeFor(glm::uvec2 picture)
{
    if(picture.x == 0 || picture.y == 0)
    {
        return {kSmallest, kSmallest};
    }
    const bool wide = picture.x >= picture.y;
    const uint32_t longSide = wide ? picture.x : picture.y;
    const uint32_t shortSide = wide ? picture.y : picture.x;
    // The long side the power of two nearest it, but never bigger than it
    // (no point making it up) unless it's tiny.
    uint32_t along = image::nearestPowerOfTwo(longSide, kSmallest, kLargest);
    while(along > longSide && along > kSmallest)
    {
        along /= 2;
    }
    // The short one: the power of two nearest the shape's.
    const auto shaped =
        static_cast<uint32_t>(static_cast<double>(along) * static_cast<double>(shortSide) /
                              static_cast<double>(longSide));
    const uint32_t across = std::min(image::nearestPowerOfTwo(shaped, kSmallest, kLargest), along);
    return wide ? glm::uvec2(along, across) : glm::uvec2(across, along);
}

image::MipLevel PhotoUpload::prepared(const image::MipLevel& photo)
{
    const glm::uvec2 size = sizeFor({photo.width, photo.height});
    // The middle of the photo, cut to the shape it goes up as.
    const double want = static_cast<double>(size.x) / static_cast<double>(size.y);
    const double have = static_cast<double>(photo.width) / static_cast<double>(photo.height);
    uint32_t w = photo.width;
    uint32_t h = photo.height;
    if(have > want)
    {
        w = std::max(1u, static_cast<uint32_t>(static_cast<double>(photo.height) * want + 0.5));
    }
    else
    {
        h = std::max(1u, static_cast<uint32_t>(static_cast<double>(photo.width) / want + 0.5));
    }
    image::MipLevel cut;
    cut.width = w;
    cut.height = h;
    cut.pixels.resize(static_cast<size_t>(w) * h * 4);
    const uint32_t left = (photo.width - w) / 2;
    const uint32_t top = (photo.height - h) / 2;
    for(uint32_t y = 0; y < h; y++)
    {
        std::memcpy(cut.pixels.data() + static_cast<size_t>(y) * w * 4,
                    photo.pixels.data() + (static_cast<size_t>(top + y) * photo.width + left) * 4,
                    static_cast<size_t>(w) * 4);
    }
    return image::resized(cut, size.x, size.y);
}

bool PhotoUpload::start(image::MipLevel photo, Request request)
{
    if(state_)
    {
        return false;
    }
    state_ = std::make_shared<State>();
    request_ = std::move(request);
    asked_ = false;
    sent_ = false;
    requests_ = std::make_unique<net::HttpRequestGroup>(http_);
    jobs_.submit(
        [state = state_, photo = std::move(photo)]
        {
            std::vector<uint8_t> j2c = image::encodeJ2c(prepared(photo));
            const std::lock_guard lock(state->mutex);
            state->j2c = std::move(j2c);
            state->encoded = true;
        });
    return true;
}

void PhotoUpload::finish(bool ok, std::string message)
{
    // (state_'s mutex held by the caller, or not needed)
    state_->result = Result{ok, std::move(message), {}, {}};
}

std::optional<PhotoUpload::Result> PhotoUpload::poll()
{
    if(!state_)
    {
        return std::nullopt;
    }
    std::unique_lock lock(state_->mutex);
    if(state_->result)
    {
        Result result = std::move(*state_->result);
        lock.unlock();
        state_.reset();
        return result;
    }
    if(!state_->encoded)
    {
        return std::nullopt;
    }
    if(state_->j2c.empty())
    {
        finish(false, "The photo couldn't be encoded; nothing was uploaded.");
        return std::nullopt;
    }
    if(!asked_)
    {
        asked_ = true;
        // What it is, where it goes, and what we expect to pay.
        llsd::Value body;
        body["folder_id"] = request_.folder;
        body["asset_type"] = "texture";
        body["inventory_type"] = "snapshot";
        body["name"] = request_.name;
        body["description"] = request_.description;
        body["next_owner_mask"] = kPermModify | kPermCopy | kPermTransfer | kPermMove;
        body["group_mask"] = 0;
        body["everyone_mask"] = 0;
        body["expected_upload_cost"] = request_.price;
        net::HttpRequest http{.method = net::HttpMethod::Post, .url = request_.capability};
        http.headers.add("Content-Type", std::string(llsd::kXmlContentType));
        const std::string xml = llsd::toXml(body);
        http.body.assign(xml.begin(), xml.end());
        const int32_t price = request_.price;
        requests_->send(
            std::move(http),
            [state = state_, price](net::HttpResponse&& r)
            {
                const auto reply = r.ok() ? llsd::parse(r.bodyText())
                                          : std::expected<llsd::Value, std::string>(
                                                std::unexpected(std::string("HTTP error")));
                const std::lock_guard guard(state->mutex);
                if(!reply || !reply->isMap())
                {
                    log::warn("photo upload: the region refused it (HTTP {})", r.status);
                    state->result = Result{
                        false, "The region wouldn't take the photo; nothing was paid.", {}, {}};
                    return;
                }
                const llsd::Value& v = *reply;
                if(!v["upload_price"].isUndefined() && v["upload_price"].asInteger() != price)
                {
                    state->result = Result{
                        false,
                        std::format("Uploading costs L${} now, not L${}: nothing was uploaded.",
                                    v["upload_price"].asInteger(), price),
                        {},
                        {}};
                    return;
                }
                if(v["state"].asString() != "upload" || v["uploader"].asString().empty())
                {
                    const std::string why = v["message"].asString();
                    state->result = Result{
                        false,
                        why.empty() ? std::string("The region wouldn't take the photo.")
                                    : std::format("The region wouldn't take the photo: {}", why),
                        {},
                        {}};
                    return;
                }
                state->uploader = v["uploader"].asString();
            });
        return std::nullopt;
    }
    if(!sent_ && state_->uploader)
    {
        sent_ = true;
        net::HttpRequest http{.method = net::HttpMethod::Post, .url = *state_->uploader};
        http.headers.add("Content-Type", "application/octet-stream");
        http.body = std::move(state_->j2c);
        http.timeout = std::chrono::milliseconds(120'000);
        requests_->send(std::move(http),
                        [state = state_](net::HttpResponse&& r)
                        {
                            const auto reply = r.ok() ? llsd::parse(r.bodyText())
                                                      : std::expected<llsd::Value, std::string>(
                                                            std::unexpected(std::string("HTTP")));
                            const std::lock_guard guard(state->mutex);
                            if(!reply || (*reply)["state"].asString() != "complete")
                            {
                                log::warn("photo upload: sending it failed (HTTP {})", r.status);
                                state->result =
                                    Result{false,
                                           "Sending the photo failed. Check your balance and "
                                           "inventory before trying again.",
                                           {},
                                           {}};
                                return;
                            }
                            state->result = Result{true, "Uploaded to your Photo Album.",
                                                   (*reply)["new_inventory_item"].asUuid(),
                                                   (*reply)["new_asset"].asUuid()};
                        });
    }
    return std::nullopt;
}

} // namespace viewer
