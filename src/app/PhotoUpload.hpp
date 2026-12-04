#pragma once

// A photo uploaded to the grid as a texture, into our inventory (as the
// official viewer's snapshot to inventory): made a size the grid takes
// (each side a power of two, at most 2048: the photo's middle cut to that
// shape, then scaled, so it isn't stretched), encoded as JPEG 2000 on a
// worker, then sent through the region's NewFileAgentInventory: first
// what it is and what we expect to pay (the answer says where to send it,
// and what it costs; if that's not what we were told, nothing's sent),
// then the image. One at a time; poll() on the main thread.

#include "viewer/core/JobSystem.hpp"
#include "viewer/core/Uuid.hpp"
#include "viewer/image/TextureData.hpp"
#include "viewer/net/HttpClient.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace viewer
{

class PhotoUpload
{
public:
    static constexpr uint32_t kLargest = 2048;
    static constexpr uint32_t kSmallest = 64;

    PhotoUpload(net::HttpClient& http, JobSystem& jobs) : http_(http), jobs_(jobs) {}
    ~PhotoUpload();
    PhotoUpload(const PhotoUpload&) = delete;
    PhotoUpload& operator=(const PhotoUpload&) = delete;

    // The size a picture this big goes up at: its long side the power of
    // two nearest it (at most kLargest), the other the one nearest its
    // shape.
    static glm::uvec2 sizeFor(glm::uvec2 picture);
    // The photo at that size: its middle, cut to that shape, scaled.
    static image::MipLevel prepared(const image::MipLevel& photo);

    struct Request
    {
        std::string capability; // NewFileAgentInventory
        Uuid folder;            // where the item goes (the photo album)
        std::string name;
        std::string description;
        int32_t price = 0; // what we were told it costs, and agreed to
    };
    // False while one's under way.
    bool start(image::MipLevel photo, Request request);
    bool busy() const { return state_ != nullptr; }

    struct Result
    {
        bool ok = false;
        std::string message;
        Uuid item; // the new inventory item
        Uuid asset;
    };
    // Moves it along; its outcome, once.
    std::optional<Result> poll();

private:
    struct State
    {
        std::mutex mutex;
        bool encoded = false;
        std::vector<uint8_t> j2c;
        std::optional<Result> result;
        std::optional<std::string> uploader; // where to send the image
    };
    void finish(bool ok, std::string message);

    net::HttpClient& http_;
    JobSystem& jobs_;
    std::unique_ptr<net::HttpRequestGroup> requests_;
    std::shared_ptr<State> state_;
    Request request_;
    bool asked_ = false; // the capability's been asked
    bool sent_ = false;  // the image has been sent
};

} // namespace viewer
