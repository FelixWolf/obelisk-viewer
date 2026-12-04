#include "ObjectContents.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <random>

namespace viewer
{

namespace
{

// Permissions (llpermissionsflags.h).
constexpr uint32_t kPermCopy = 1u << 15;
constexpr uint32_t kPermTransfer = 1u << 13;
// An Xfer packet's last (its number's high bit).
constexpr uint32_t kLastPacket = 0x80000000u;

std::string_view trimmed(std::string_view s)
{
    while(!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
    {
        s.remove_prefix(1);
    }
    while(!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
    {
        s.remove_suffix(1);
    }
    return s;
}

uint32_t hex(std::string_view text)
{
    uint32_t value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value, 16);
    return value;
}

uint64_t randomId()
{
    std::random_device random;
    return (static_cast<uint64_t>(random()) << 32) | random();
}

} // namespace

std::vector<ObjectContents::Item> ObjectContents::parse(std::string_view text)
{
    std::vector<Item> items;
    bool inItem = false;
    int depth = 0; // braces open within the item
    while(!text.empty())
    {
        const size_t end = text.find('\n');
        std::string_view line = trimmed(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if(line.empty())
        {
            continue;
        }
        const size_t gap = line.find_first_of(" \t");
        const std::string_view key = line.substr(0, gap);
        const std::string_view value =
            gap == std::string_view::npos ? std::string_view() : trimmed(line.substr(gap));
        if(!inItem)
        {
            if(key == "inv_item")
            {
                inItem = true;
                depth = 0;
                items.emplace_back();
            }
            continue;
        }
        if(key == "{")
        {
            depth++;
            continue;
        }
        if(key == "}")
        {
            if(--depth <= 0)
            {
                inItem = false;
            }
            continue;
        }
        Item& item = items.back();
        if(key == "item_id")
        {
            item.id = Uuid::parse(value).value_or(Uuid());
        }
        else if(key == "type")
        {
            item.type = std::string(value);
        }
        else if(key == "name")
        {
            // Written with a '|' at its end (so a trailing space survives).
            std::string_view name = value;
            if(!name.empty() && name.back() == '|')
            {
                name.remove_suffix(1);
            }
            item.name = std::string(name);
        }
        else if(key == "owner_mask")
        {
            item.ownerMask = hex(value);
        }
        else if(key == "next_owner_mask")
        {
            item.nextOwnerMask = hex(value);
        }
    }
    std::erase_if(items, [](const Item& i) { return i.id.isNull(); });
    return items;
}

std::string ObjectContents::kindOf(std::string_view type)
{
    struct Name
    {
        std::string_view type;
        std::string_view words;
    };
    static constexpr Name kNames[] = {
        {"texture", "Texture"},       {"txtr_tga", "Texture"},   {"sound", "Sound"},
        {"callcard", "Calling card"}, {"landmark", "Landmark"},  {"clothing", "Clothing"},
        {"object", "Object"},         {"notecard", "Notecard"},  {"lsltext", "Script"},
        {"lslbyte", "Script"},        {"bodypart", "Body part"}, {"snapshot", "Snapshot"},
        {"animatn", "Animation"},     {"gesture", "Gesture"},    {"settings", "Settings"},
        {"material", "Material"},     {"mesh", "Mesh"},
    };
    for(const Name& n : kNames)
    {
        if(n.type == type)
        {
            return std::string(n.words);
        }
    }
    return type.empty() ? std::string("Item") : std::string(type);
}

void ObjectContents::open(uint64_t region, uint32_t localId, const Uuid& object, std::string name,
                          bool ours, double now)
{
    close();
    Contents c;
    c.region = region;
    c.localId = localId;
    c.object = object;
    c.name = name.empty() ? std::string("Object") : std::move(name);
    c.ours = ours;
    c.since = now;
    contents_ = std::move(c);
    ask_ = Ask{region, localId};
    changed();
}

void ObjectContents::close()
{
    contents_.reset();
    ask_.reset();
    xfer_.reset();
    xferId_ = 0;
    nextPacket_ = 0;
    size_.reset();
    file_.clear();
    confirms_.clear();
    folderWanted_.reset();
    moves_.clear();
    changed();
}

void ObjectContents::fail(std::string why)
{
    contents_->stage = Stage::Failed;
    contents_->outcome = std::move(why);
    xferId_ = 0;
    changed();
}

bool ObjectContents::copyable(const Item& item) const
{
    if(!contents_)
    {
        return false;
    }
    // Ours: copy permission; another's: copy and transfer (as we'd get it).
    return contents_->ours
               ? (item.ownerMask & kPermCopy) != 0
               : (item.ownerMask & kPermCopy) != 0 && (item.ownerMask & kPermTransfer) != 0;
}

size_t ObjectContents::copyableCount() const
{
    if(!contents_)
    {
        return 0;
    }
    return static_cast<size_t>(
        std::ranges::count_if(contents_->items, [this](const Item& i) { return copyable(i); }));
}

void ObjectContents::reply(const Uuid& object, std::string_view filename, double now)
{
    if(!contents_ || contents_->stage != Stage::Asking || object != contents_->object)
    {
        return;
    }
    contents_->since = now;
    if(trimmed(filename).empty())
    {
        contents_->stage = Stage::Shown; // nothing in it
        changed();
        return;
    }
    xferId_ = randomId();
    nextPacket_ = 0;
    size_.reset();
    file_.clear();
    xfer_ = XferWanted{contents_->region, xferId_, std::string(filename)};
    contents_->stage = Stage::Loading;
    changed();
}

void ObjectContents::packet(uint64_t xfer, uint32_t packet, std::span<const uint8_t> data,
                            double now)
{
    if(!contents_ || xfer != xferId_ || xferId_ == 0)
    {
        return;
    }
    const uint32_t number = packet & ~kLastPacket;
    // One we've had again (our confirmation lost): confirmed again, even
    // once the file's read.
    if(number + 1 == nextPacket_)
    {
        confirms_.push_back(number);
        return;
    }
    if(contents_->stage != Stage::Loading)
    {
        return;
    }
    if(number != nextPacket_)
    {
        return; // not the next: it'll come again
    }
    contents_->since = now;
    confirms_.push_back(number);
    nextPacket_++;
    if(number == 0)
    {
        // The first begins with the file's size.
        if(data.size() < 4)
        {
            fail("Its contents couldn't be read.");
            return;
        }
        size_ = static_cast<uint32_t>(data[0]) | static_cast<uint32_t>(data[1]) << 8 |
                static_cast<uint32_t>(data[2]) << 16 | static_cast<uint32_t>(data[3]) << 24;
        data = data.subspan(4);
    }
    file_.insert(file_.end(), data.begin(), data.end());
    if((packet & kLastPacket) == 0)
    {
        return;
    }
    if(size_ && file_.size() > *size_)
    {
        file_.resize(*size_);
    }
    const std::string_view text(reinterpret_cast<const char*>(file_.data()), file_.size());
    contents_->items = parse(text);
    std::ranges::sort(contents_->items,
                      [](const Item& a, const Item& b) { return a.name < b.name; });
    contents_->stage = Stage::Shown;
    file_.clear(); // (its id kept: the last packet may come again)
    changed();
}

void ObjectContents::update(double now)
{
    if(!contents_)
    {
        return;
    }
    const Stage s = contents_->stage;
    if((s == Stage::Asking || s == Stage::Loading || s == Stage::Copying) &&
       now - contents_->since > kWaitSeconds)
    {
        fail(s == Stage::Copying ? std::string("The folder for its contents couldn't be made.")
                                 : std::string("Its contents didn't come."));
    }
}

void ObjectContents::copy(double now)
{
    if(!contents_ || contents_->stage != Stage::Shown || copyableCount() == 0)
    {
        return;
    }
    contents_->stage = Stage::Copying;
    contents_->since = now;
    folderWanted_ = contents_->name;
    changed();
}

void ObjectContents::folderMade(std::optional<Uuid> folder, double now)
{
    (void)now;
    if(!contents_ || contents_->stage != Stage::Copying)
    {
        return;
    }
    if(!folder || folder->isNull())
    {
        fail("The folder for its contents couldn't be made.");
        return;
    }
    size_t copied = 0;
    for(const Item& item : contents_->items)
    {
        if(copyable(item))
        {
            moves_.push_back({contents_->region, contents_->localId, item.id, *folder});
            copied++;
        }
    }
    const size_t left = contents_->items.size() - copied;
    contents_->stage = Stage::Done;
    contents_->outcome = std::format("Copied {} {} to \"{}\" in your inventory.", copied,
                                     copied == 1 ? "item" : "items", contents_->name) +
                         (left > 0 ? std::format(" {} couldn't be copied.", left) : std::string());
    changed();
}

} // namespace viewer
