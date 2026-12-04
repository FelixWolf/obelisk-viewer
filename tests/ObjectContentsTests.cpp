#include "ObjectContents.hpp"

#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace viewer;

namespace
{

const Uuid kObject = *Uuid::parse("aaaaaaaa-0000-0000-0000-000000000001");
const Uuid kFolder = *Uuid::parse("ffffffff-0000-0000-0000-000000000001");

// The legacy inventory text, as a region writes an object's contents.
const char* kFile = R"(	inv_object	0
	{
		obj_id	aaaaaaaa-0000-0000-0000-000000000001
		parent_id	00000000-0000-0000-0000-000000000000
		type	category
		name	Contents|
	}
	inv_item	0
	{
		item_id	bbbbbbbb-0000-0000-0000-000000000001
		parent_id	aaaaaaaa-0000-0000-0000-000000000001
	permissions 0
	{
		base_mask	7fffffff
		owner_mask	7fffffff
		group_mask	00000000
		everyone_mask	00000000
		next_owner_mask	00082000
	}
		asset_id	cccccccc-0000-0000-0000-000000000001
		type	texture
		inv_type	texture
		name	Plywood |
		desc	A board|
	}
	inv_item	0
	{
		item_id	bbbbbbbb-0000-0000-0000-000000000002
		parent_id	aaaaaaaa-0000-0000-0000-000000000001
	permissions 0
	{
		owner_mask	00082000
		next_owner_mask	00080000
	}
		type	lsltext
		name	Giver|
	}
)";

std::vector<uint8_t> bytes(const std::string& s)
{
    return {s.begin(), s.end()};
}

} // namespace

TEST_CASE("Object contents: the legacy inventory text read")
{
    const auto items = ObjectContents::parse(kFile);
    REQUIRE(items.size() == 2);         // its "Contents" folder isn't an item
    CHECK(items[0].name == "Plywood "); // the '|' keeps a trailing space
    CHECK(items[0].type == "texture");
    CHECK(items[0].ownerMask == 0x7fffffffu);
    CHECK(items[0].nextOwnerMask == 0x00082000u);
    CHECK(items[1].name == "Giver");
    CHECK(ObjectContents::kindOf("lsltext") == "Script");
    CHECK(ObjectContents::kindOf("animatn") == "Animation");
}

TEST_CASE("Object contents: asked for, sent in packets, copied out")
{
    using Stage = ObjectContents::Stage;
    ObjectContents c;
    c.open(42, 7, kObject, "Box", false, 0.0);
    const auto ask = c.takeAsk();
    REQUIRE(ask);
    CHECK(ask->localId == 7);
    // Another object's answer: not this one's.
    c.reply(*Uuid::parse("aaaaaaaa-0000-0000-0000-000000000009"), "x.tmp", 0.5);
    CHECK(c.current()->stage == Stage::Asking);
    c.reply(kObject, "inventory_1.tmp", 1.0);
    CHECK(c.current()->stage == Stage::Loading);
    const auto xfer = c.takeXfer();
    REQUIRE(xfer);
    CHECK(xfer->filename == "inventory_1.tmp");

    // Two packets: the first with the size in front, the last marked.
    const std::string file = kFile;
    const size_t half = file.size() / 2;
    std::vector<uint8_t> first = {static_cast<uint8_t>(file.size()),
                                  static_cast<uint8_t>(file.size() >> 8), 0, 0};
    const auto a = bytes(file.substr(0, half));
    first.insert(first.end(), a.begin(), a.end());
    c.packet(xfer->id + 1, 0, first, 1.5); // another transfer's
    CHECK(c.takeConfirms().empty());
    c.packet(xfer->id, 0, first, 1.5);
    CHECK(c.takeConfirms() == std::vector<uint32_t>{0});
    c.packet(xfer->id, 0, first, 1.6); // again (our confirmation lost)
    CHECK(c.takeConfirms() == std::vector<uint32_t>{0});
    c.packet(xfer->id, 1u | 0x80000000u, bytes(file.substr(half)), 2.0);
    CHECK(c.takeConfirms() == std::vector<uint32_t>{1});
    REQUIRE(c.current()->stage == Stage::Shown);
    REQUIRE(c.current()->items.size() == 2);

    // Not ours: copy and transfer wanted. The texture is; the script isn't.
    CHECK(c.copyableCount() == 1);
    c.copy(3.0);
    const auto folder = c.takeFolderWanted();
    REQUIRE(folder);
    CHECK(*folder == "Box");
    c.folderMade(kFolder, 3.5);
    const auto moves = c.takeMoves();
    REQUIRE(moves.size() == 1);
    CHECK(moves[0].item == *Uuid::parse("bbbbbbbb-0000-0000-0000-000000000001"));
    CHECK(moves[0].folder == kFolder);
    CHECK(moves[0].localId == 7);
    CHECK(c.current()->stage == Stage::Done);
    CHECK(c.current()->outcome.find("1 couldn't") != std::string::npos);
}

TEST_CASE("Object contents: empty, or no answer")
{
    ObjectContents c;
    c.open(42, 7, kObject, "Box", true, 0.0);
    c.reply(kObject, "", 1.0);
    CHECK(c.current()->stage == ObjectContents::Stage::Shown);
    CHECK(c.current()->items.empty());

    c.open(42, 7, kObject, "Box", true, 10.0);
    c.update(10.0 + ObjectContents::kWaitSeconds + 1.0);
    CHECK(c.current()->stage == ObjectContents::Stage::Failed);
}
