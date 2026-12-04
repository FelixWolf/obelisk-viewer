#pragma once

// An object's contents (click action Open), as the official viewer's Object
// Contents floater: what's in the object's root prim, and its copyable
// items copied into a new folder of ours named after it.
//
// Asked for (RequestTaskInventory); the region answers with a file's name
// (ReplyTaskInventory: none when it's empty), which is asked for over Xfer
// (RequestXfer) and comes in packets, each confirmed (SendXferPacket,
// ConfirmXferPacket): the first begins with the file's size (4 bytes,
// little-endian), the last has the packet number's high bit set. The file
// is the legacy inventory text (inv_item blocks). Copying: a folder made
// (the app's, over AIS), then each copyable item copied into it
// (MoveTaskInventory).
//
// What to send is taken (take*) and sent by the app, which gives back the
// answers. One at a time. Times are seconds on any one clock.

#include "viewer/core/Uuid.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace viewer
{

class ObjectContents
{
public:
    // No answer this long: none's coming.
    static constexpr double kWaitSeconds = 15.0;

    struct Item
    {
        Uuid id;
        std::string name;
        std::string type; // the file's ("texture", "object", "lsltext", ...)
        uint32_t ownerMask = 0;
        uint32_t nextOwnerMask = 0;
    };
    // The legacy inventory text's items (its folders, "Contents", aren't).
    static std::vector<Item> parse(std::string_view text);
    // A type in words ("Texture", "Script", ...).
    static std::string kindOf(std::string_view type);

    enum class Stage : uint8_t
    {
        Asking,  // the contents asked for
        Loading, // their file coming
        Shown,
        Copying, // the folder made, the items copied
        Done,
        Failed,
    };
    struct Contents
    {
        uint64_t region = 0;
        uint32_t localId = 0;
        Uuid object;
        std::string name;
        bool ours = false; // we own it (no-copy items could be moved out)
        Stage stage = Stage::Asking;
        double since = 0.0;
        std::vector<Item> items;
        std::string outcome; // Done or Failed: what happened
    };

    // Opens one (in place of what's open).
    void open(uint64_t region, uint32_t localId, const Uuid& object, std::string name, bool ours,
              double now);
    void close();
    const std::optional<Contents>& current() const { return contents_; }
    // Which items can be copied (copy permission: ours, else the next
    // owner's too, as we'd get them).
    bool copyable(const Item& item) const;
    size_t copyableCount() const;

    // To send.
    struct Ask
    {
        uint64_t region = 0;
        uint32_t localId = 0;
    };
    std::optional<Ask> takeAsk() { return std::exchange(ask_, std::nullopt); }
    struct XferWanted
    {
        uint64_t region = 0;
        uint64_t id = 0;
        std::string filename;
    };
    std::optional<XferWanted> takeXfer() { return std::exchange(xfer_, std::nullopt); }
    // Packets to confirm (each's number, its high bit off), and the
    // transfer they're of.
    std::vector<uint32_t> takeConfirms() { return std::exchange(confirms_, {}); }
    uint64_t xferId() const { return xferId_; }

    // The answers.
    void reply(const Uuid& object, std::string_view filename, double now);
    // An Xfer packet (`xfer`: its id; `packet` as it came, high bit and all).
    void packet(uint64_t xfer, uint32_t packet, std::span<const uint8_t> data, double now);
    void update(double now);

    // Copying: a folder wanted (its name), then made (its id), then the
    // items to copy into it.
    void copy(double now);
    std::optional<std::string> takeFolderWanted() { return std::exchange(folderWanted_, {}); }
    void folderMade(std::optional<Uuid> folder, double now);
    struct Move
    {
        uint64_t region = 0;
        uint32_t localId = 0;
        Uuid item;
        Uuid folder;
    };
    std::vector<Move> takeMoves() { return std::exchange(moves_, {}); }

    // Changes when what's shown might have.
    uint64_t version() const { return version_; }

private:
    void fail(std::string why);
    void changed() { version_++; }

    std::optional<Contents> contents_;
    std::optional<Ask> ask_;
    std::optional<XferWanted> xfer_;
    uint64_t xferId_ = 0;
    uint32_t nextPacket_ = 0;
    std::optional<uint32_t> size_;
    std::vector<uint8_t> file_;
    std::vector<uint32_t> confirms_;
    std::optional<std::string> folderWanted_;
    std::vector<Move> moves_;
    uint64_t version_ = 0;
};

} // namespace viewer
