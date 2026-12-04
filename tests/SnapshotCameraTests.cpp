#include "PhotoUpload.hpp"
#include "SnapshotCamera.hpp"
#include "TestUtil.hpp"

#include "viewer/image/J2kDecoder.hpp"
#include "viewer/image/J2kEncoder.hpp"
#include "viewer/image/Png.hpp"
#include "viewer/image/Resize.hpp"
#include "viewer/image/TextureProcessing.hpp"

#include <doctest/doctest.h>

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <fstream>

using namespace viewer;

namespace
{

bool near(const glm::vec3& a, const glm::vec3& b, float within = 1e-4f)
{
    return glm::length(a - b) < within;
}

SnapshotCamera::Anchors anchors()
{
    SnapshotCamera::Anchors a;
    a.origin = glm::dvec3(256000.0, 256000.0, 0.0);
    a.avatar.position = glm::vec3(10.0f, 10.0f, 20.0f);
    a.head.position = glm::vec3(10.0f, 10.0f, 21.6f);
    return a;
}

image::MipLevel gradient(uint32_t w, uint32_t h)
{
    image::MipLevel m;
    m.width = w;
    m.height = h;
    m.pixels.resize(static_cast<size_t>(w) * h * 4);
    for(uint32_t y = 0; y < h; y++)
    {
        for(uint32_t x = 0; x < w; x++)
        {
            uint8_t* p = &m.pixels[(static_cast<size_t>(y) * w + x) * 4];
            p[0] = static_cast<uint8_t>(x * 255 / std::max(w - 1, 1u));
            p[1] = static_cast<uint8_t>(y * 255 / std::max(h - 1, 1u));
            p[2] = 128;
            p[3] = 255;
        }
    }
    return m;
}

} // namespace

TEST_CASE("SnapshotCamera: sizes, rates and settings read leniently")
{
    CHECK(SnapshotCamera::pictureSize(720, false) == glm::uvec2(1280, 720));
    CHECK(SnapshotCamera::pictureSize(1080, false) == glm::uvec2(1920, 1080));
    CHECK(SnapshotCamera::pictureSize(1440, false) == glm::uvec2(2560, 1440));
    CHECK(SnapshotCamera::pictureSize(2160, false) == glm::uvec2(3840, 2160));
    CHECK(SnapshotCamera::pictureSize(4320, false) == glm::uvec2(7680, 4320));
    CHECK(SnapshotCamera::pictureSize(1080, true) == glm::uvec2(1080, 1920));
    CHECK(SnapshotCamera::linesFrom("1440") == 1440);
    CHECK(SnapshotCamera::linesFrom("1000") == 1080);
    CHECK(SnapshotCamera::linesFrom("x") == 1080);
    // 1, then fives: no 0 (no frames makes no sense).
    CHECK(SnapshotCamera::stepRate(1, 1) == 5);
    CHECK(SnapshotCamera::stepRate(5, -1) == 1);
    CHECK(SnapshotCamera::stepRate(1, -1) == 1);
    CHECK(SnapshotCamera::stepRate(25, 1) == 30);
    CHECK(SnapshotCamera::stepRate(30, 1) == 30);
    CHECK(SnapshotCamera::rateFrom("7") == 15);
    CHECK(SnapshotCamera::rateFrom("1") == 1);
    CHECK(SnapshotCamera::timerFrom("10") == 10);
    CHECK(SnapshotCamera::timerFrom("9999") == 60);
    for(const char* key : {"world", "avatar"})
    {
        const auto p = SnapshotCamera::placementFrom(key);
        REQUIRE(p);
        CHECK(SnapshotCamera::placementKey(*p) == key);
    }
    CHECK_FALSE(SnapshotCamera::placementFrom("pocket"));
    CHECK_FALSE(SnapshotCamera::placementFrom("head")); // gone: spun with every turn
    CHECK_FALSE(SnapshotCamera::placementFrom("held")); // gone: it couldn't be put down
}

TEST_CASE("SnapshotCamera: drawn at its rate, a photo whenever")
{
    SnapshotCamera c;
    CHECK_FALSE(c.due(0.0, 10)); // put away
    c.open(anchors());
    CHECK(c.due(0.0, 10));
    CHECK_FALSE(c.due(0.05, 10));
    CHECK(c.due(0.1, 10));
    CHECK_FALSE(c.due(0.15, 10));
    // Fallen behind: from now, not a burst to catch up.
    CHECK(c.due(5.0, 10));
    CHECK_FALSE(c.due(5.05, 10));
    CHECK(c.due(5.1, 10));
}

TEST_CASE("SnapshotCamera: the shutter, the timer and the photo's stages")
{
    using Photo = SnapshotCamera::Photo;
    SnapshotCamera c;
    c.shutter(0.0, 0);
    CHECK_FALSE(c.takePhoto(0.0)); // not out
    c.open(anchors());
    c.shutter(0.0, 0);
    CHECK(c.takePhoto(0.0));
    CHECK_FALSE(c.takePhoto(0.0)); // once
    CHECK(c.photo() == Photo::Developing);
    c.shutter(0.1, 0); // nothing while one's on its way
    c.developed();
    CHECK(c.photo() == Photo::Shown);
    CHECK_FALSE(c.takePhoto(0.2));

    // Saving, then uploading: asked, armed a moment later, once.
    c.startSave();
    CHECK(c.photo() == Photo::Saving);
    CHECK_FALSE(c.discard()); // not while saving
    c.saved(true, "Saved to x.png");
    CHECK(c.wasSaved());
    CHECK(c.status() == "Saved to x.png");
    CHECK_FALSE(c.confirmUpload(10.0)); // not asked
    c.askUpload(10.0);
    CHECK(c.uploadAsked());
    CHECK_FALSE(c.uploadArmed(10.0 + SnapshotCamera::kArmSeconds * 0.5));
    CHECK_FALSE(c.confirmUpload(10.0 + SnapshotCamera::kArmSeconds * 0.5));
    c.cancelUpload();
    CHECK_FALSE(c.uploadAsked());
    c.askUpload(20.0);
    CHECK(c.confirmUpload(21.0));
    CHECK(c.photo() == Photo::Uploading);
    CHECK_FALSE(c.confirmUpload(22.0));
    c.uploaded(true, "Uploaded");
    CHECK(c.wasUploaded());
    c.askUpload(30.0); // already up: not again
    CHECK_FALSE(c.uploadAsked());
    CHECK(c.discard());
    CHECK(c.photo() == Photo::None);

    // The timer: the photo once it's run; pressed again, stopped.
    c.shutter(100.0, 5);
    REQUIRE(c.countdown(101.0));
    CHECK(*c.countdown(101.0) == doctest::Approx(4.0));
    CHECK_FALSE(c.takePhoto(104.9));
    CHECK(c.takePhoto(105.0));
    c.discard();
    c.shutter(200.0, 5);
    c.shutter(201.0, 5);
    CHECK_FALSE(c.countdown(201.0));
    CHECK_FALSE(c.takePhoto(210.0));
}

TEST_CASE("PhotoUpload: powers of two up to 2048, the photo's shape kept by cutting")
{
    CHECK(PhotoUpload::sizeFor({1920, 1080}) == glm::uvec2(1024, 512));
    CHECK(PhotoUpload::sizeFor({1280, 720}) == glm::uvec2(1024, 512));
    CHECK(PhotoUpload::sizeFor({2560, 1440}) == glm::uvec2(2048, 1024));
    CHECK(PhotoUpload::sizeFor({7680, 4320}) == glm::uvec2(2048, 1024));
    CHECK(PhotoUpload::sizeFor({1080, 1920}) == glm::uvec2(512, 1024));
    CHECK(PhotoUpload::sizeFor({4320, 7680}) == glm::uvec2(1024, 2048));
    for(const glm::uvec2 picture : {glm::uvec2(1280, 720), glm::uvec2(3840, 2160),
                                    glm::uvec2(1440, 2560), glm::uvec2(100, 100)})
    {
        const glm::uvec2 s = PhotoUpload::sizeFor(picture);
        INFO(picture.x << "x" << picture.y);
        CHECK(s.x <= PhotoUpload::kLargest);
        CHECK(s.y <= PhotoUpload::kLargest);
        CHECK((s.x & (s.x - 1)) == 0);
        CHECK((s.y & (s.y - 1)) == 0);
    }

    // Cut from the middle: the edges' columns gone, the middle's kept.
    const image::MipLevel photo = gradient(1280, 720);
    const image::MipLevel up = PhotoUpload::prepared(photo);
    CHECK(up.width == 1024);
    CHECK(up.height == 512);
    // 1280x720 cut to 2:1 is 1280x640: rows 40..679; the top row's green
    // is about 40/719 of the way.
    CHECK(std::abs(static_cast<int>(up.pixels[1]) - 40 * 255 / 719) <= 3);
}

TEST_CASE("Images: resized, encoded as the grid takes them, written as PNG")
{
    const image::MipLevel photo = gradient(300, 200);
    const image::MipLevel small = image::resized(photo, 64, 32);
    CHECK(small.width == 64);
    CHECK(small.height == 32);
    CHECK(small.pixels.size() == 64u * 32u * 4u);
    // Averages stay in range and in order.
    CHECK(small.pixels[0] < small.pixels[(63) * 4]);
    const image::MipLevel big = image::resized(small, 128, 64);
    CHECK(big.pixels.size() == 128u * 64u * 4u);
    CHECK(image::nearestPowerOfTwo(1400, 64, 2048) == 1024);
    CHECK(image::nearestPowerOfTwo(1500, 64, 2048) == 2048);
    CHECK(image::nearestPowerOfTwo(9000, 64, 2048) == 2048);

    // A J2C that decodes back to about the same picture.
    const image::MipLevel square = gradient(256, 128);
    const std::vector<uint8_t> j2c = image::encodeJ2c(square);
    REQUIRE_FALSE(j2c.empty());
    CHECK(j2c.size() < square.pixels.size() / 4); // compressed
    const auto info = image::readJ2kInfo(j2c);
    REQUIRE(info);
    CHECK(info->width == 256);
    CHECK(info->height == 128);
    const auto decoder = image::createJ2kDecoder();
    const auto back = image::textureFromJ2k(*decoder, j2c);
    REQUIRE(back);
    REQUIRE_FALSE(back->levels.empty());
    const image::MipLevel& level = back->levels.front();
    REQUIRE(level.width == 256);
    int worst = 0;
    for(size_t i = 0; i < level.pixels.size(); i += 4)
    {
        for(size_t c = 0; c < 3; c++)
        {
            worst = std::max(worst, std::abs(static_cast<int>(level.pixels[i + c]) -
                                             static_cast<int>(square.pixels[i + c])));
        }
    }
    CHECK(worst < 24);

    // A PNG: compressed (a gradient packs small), RGB or RGBA.
    test::TempDirectory dir("snapshot_png");
    const auto file = dir.path() / "photo.png";
    REQUIRE(image::writePng(file, photo, false));
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    const auto bytes = static_cast<size_t>(in.tellg());
    CHECK(bytes > 50);
    CHECK(bytes < photo.pixels.size() / 4);
    in.seekg(0);
    char header[26] = {};
    in.read(header, sizeof(header));
    CHECK(std::string_view(header + 1, 3) == "PNG");
    CHECK(header[25] == 2); // RGB
}

TEST_CASE("SnapshotCamera: a placement chosen before it's out puts it there")
{
    SnapshotCamera c;
    const SnapshotCamera::Anchors a = anchors();
    c.setPlacement(SnapshotCamera::Placement::World, a);
    c.open(a);
    // Out ahead of the eyes, not at them.
    CHECK(glm::length(c.pose(a).position - a.head.position) > 0.3f);
}

TEST_CASE("SnapshotCamera: out in front of us, where it's put, on what it's on")
{
    using Placement = SnapshotCamera::Placement;
    SnapshotCamera c;
    SnapshotCamera::Anchors a = anchors();
    // Out ahead of the eyes, looking the way they do: never at them.
    c.open(a);
    CHECK(c.placement() == Placement::World);
    const glm::vec3 there = c.pose(a).position;
    CHECK(glm::length(there - a.head.position) > 0.4f);
    CHECK(near(c.pose(a).forward(), glm::vec3(1.0f, 0.0f, 0.0f)));

    // In the world: it stays as we move, and as the scene's origin moves
    // (a region crossed).
    a.head.position += glm::vec3(5.0f, 0.0f, 0.0f);
    a.avatar.position += glm::vec3(5.0f, 0.0f, 0.0f);
    CHECK(near(c.pose(a).position, there));
    a.origin.x += 256.0;
    CHECK(near(c.pose(a).position, there - glm::vec3(256.0f, 0.0f, 0.0f), 1e-3f));
    a.origin.x -= 256.0;

    // On the avatar: it moves and turns with it.
    c.setPlacement(Placement::Avatar, a);
    CHECK(near(c.pose(a).position, there)); // where it was
    const glm::vec3 offset = c.pose(a).position - a.avatar.position;
    a.avatar.position += glm::vec3(0.0f, 3.0f, 0.0f);
    CHECK(near(c.pose(a).position - a.avatar.position, offset));
    const glm::quat left = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0.0f, 0.0f, 1.0f));
    a.avatar.rotation = left;
    CHECK(near(c.pose(a).position - a.avatar.position, left * offset));

    // Grabbed: it follows the pointer, turning with it (a selfie), and
    // stays where it's let go.
    c.setPlacement(Placement::World, a);
    const glm::vec3 before = c.pose(a).position;
    const glm::vec3 facing = c.pose(a).forward();
    a.hand = SnapshotCamera::Pose{before - glm::vec3(1.0f, 0.0f, 0.0f),
                                  glm::quat(1.0f, 0.0f, 0.0f, 0.0f)};
    c.grab(*a.hand, a);
    CHECK(c.dragging());
    a.hand->position += glm::vec3(0.0f, 0.0f, 1.0f);
    CHECK(near(c.pose(a).position, before + glm::vec3(0.0f, 0.0f, 1.0f)));
    const glm::quat around = glm::angleAxis(glm::pi<float>(), glm::vec3(0.0f, 0.0f, 1.0f));
    a.hand->rotation = around;
    const glm::vec3 turned = c.pose(a).position;
    CHECK(near(c.pose(a).forward(), around * facing));
    c.letGo(a);
    CHECK_FALSE(c.dragging());
    a.hand.reset();
    CHECK(near(c.pose(a).position, turned));

    // Taken out again: in front of us again.
    c.close();
    a.head.position += glm::vec3(10.0f, 0.0f, 0.0f);
    c.open(a);
    CHECK(glm::length(c.pose(a).position - a.head.position) < 1.0f);

    // Put where the view is (the desktop's way to aim it).
    c.place(a.head, a);
    CHECK(near(c.pose(a).position, a.head.position));
}
