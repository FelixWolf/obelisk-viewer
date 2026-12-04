#include "Purchases.hpp"

#include <algorithm>
#include <charconv>
#include <format>

namespace viewer
{

namespace
{

// A free purchase moves no money (no transaction comes back): done once
// the region's had this long to refuse it.
constexpr double kFreeSettles = 3.0;

std::string_view trimmed(std::string_view text)
{
    while(!text.empty() && (text.front() == ' ' || text.front() == '\t'))
    {
        text.remove_prefix(1);
    }
    while(!text.empty() && (text.back() == ' ' || text.back() == '\t'))
    {
        text.remove_suffix(1);
    }
    return text;
}

} // namespace

bool Purchases::pay(const PurchaseTarget& target, double now)
{
    (void)now;
    if(current_ && current_->stage == Stage::Sent)
    {
        return false;
    }
    current_ = Purchase{};
    current_->serial = nextSerial_++;
    current_->kind = Kind::Pay;
    current_->target = target;
    changed();
    return true;
}

bool Purchases::buy(const PurchaseTarget& target, double now)
{
    if(!pay(target, now))
    {
        return false;
    }
    current_->kind = Kind::Buy;
    return true;
}

void Purchases::payPrices(const Uuid& object, int32_t defaultPrice,
                          std::span<const int32_t> buttons, double now)
{
    if(!current_ || current_->kind != Kind::Pay || current_->stage != Stage::Loading ||
       current_->target.object != object)
    {
        return;
    }
    Purchase& p = *current_;
    p.amounts.clear();
    for(size_t b = 0; b < buttons.size() && b < std::size(kDefaultButtons); b++)
    {
        const int32_t price = buttons[b] == kPriceDefault ? kDefaultButtons[b] : buttons[b];
        if(price > 0)
        {
            p.amounts.push_back(price);
        }
    }
    p.otherAmount = defaultPrice != kPriceHide;
    p.suggested = defaultPrice > 0 ? std::optional(defaultPrice) : std::nullopt;
    p.pricesKnown = true;
    loaded(now);
    changed();
}

void Purchases::properties(const Uuid& object, std::string_view name, const Uuid& owner,
                           const Uuid& group, uint8_t saleType, int32_t salePrice, double now)
{
    if(!current_ || current_->stage != Stage::Loading || current_->target.object != object)
    {
        return;
    }
    Purchase& p = *current_;
    p.name = name.empty() ? std::string("Object") : std::string(name);
    p.owner = owner;
    // A group's objects are owned by it (deeded): its id is theirs.
    p.groupOwned = !group.isNull() && owner == group;
    p.saleType = saleType;
    if(p.kind == Kind::Buy)
    {
        p.amount = salePrice;
    }
    p.propertiesKnown = true;
    loaded(now);
    changed();
}

void Purchases::loaded(double now)
{
    Purchase& p = *current_;
    if(!p.propertiesKnown)
    {
        return;
    }
    if(p.owner.isNull())
    {
        p.stage = Stage::Failed;
        p.outcome = "Who owns it isn't known, so nothing was paid.";
        return;
    }
    if(p.kind == Kind::Buy)
    {
        if(p.saleType < kSaleOriginal || p.saleType > kSaleContents || p.amount < 0)
        {
            p.stage = Stage::Failed;
            p.outcome = "It isn't for sale.";
            return;
        }
        confirming(now);
        return;
    }
    if(!p.pricesKnown)
    {
        return;
    }
    if(p.amounts.empty() && !p.otherAmount)
    {
        p.stage = Stage::Failed;
        p.outcome = "It doesn't take payments.";
        return;
    }
    p.stage = Stage::Choosing;
}

void Purchases::confirming(double now)
{
    Purchase& p = *current_;
    p.stage = Stage::Confirming;
    p.confirmFrom = now + kArmSeconds;
    p.problem.clear();
}

bool Purchases::choose(int32_t amount, std::optional<int32_t> balance, double now)
{
    if(!current_ || current_->kind != Kind::Pay || current_->stage != Stage::Choosing)
    {
        return false;
    }
    Purchase& p = *current_;
    changed();
    if(!p.otherAmount && std::ranges::find(p.amounts, amount) == p.amounts.end())
    {
        p.problem = "It takes only the amounts shown.";
        return false;
    }
    if(amount <= 0)
    {
        p.problem = "Choose an amount above L$0.";
        return false;
    }
    if(balance && amount > *balance)
    {
        p.problem = std::format("That's more than you have (L${}).", *balance);
        return false;
    }
    p.amount = amount;
    confirming(now);
    return true;
}

bool Purchases::chooseTyped(std::string_view text, std::optional<int32_t> balance, double now)
{
    if(!current_ || current_->kind != Kind::Pay || current_->stage != Stage::Choosing)
    {
        return false;
    }
    Purchase& p = *current_;
    text = trimmed(text);
    if(text.starts_with("L$") || text.starts_with("l$"))
    {
        text = trimmed(text.substr(2));
    }
    int32_t amount = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), amount);
    if(text.empty() || error != std::errc() || end != text.data() + text.size())
    {
        p.problem = "Type a whole number of L$.";
        changed();
        return false;
    }
    if(!p.otherAmount)
    {
        p.problem = "It takes only the amounts shown.";
        changed();
        return false;
    }
    return choose(amount, balance, now);
}

void Purchases::back()
{
    if(current_ && current_->kind == Kind::Pay && current_->stage == Stage::Confirming)
    {
        current_->stage = Stage::Choosing;
        current_->problem.clear();
        changed();
    }
}

void Purchases::cancel()
{
    if(current_ && current_->stage != Stage::Sent)
    {
        current_.reset();
        changed();
    }
}

std::optional<Purchases::Request> Purchases::confirm(std::optional<int32_t> balance, double now)
{
    if(!current_ || current_->stage != Stage::Confirming || now < current_->confirmFrom ||
       !current_->propertiesKnown || current_->owner.isNull())
    {
        return std::nullopt;
    }
    Purchase& p = *current_;
    if(p.kind == Kind::Pay ? p.amount <= 0 : p.amount < 0)
    {
        return std::nullopt;
    }
    if(balance && p.amount > *balance)
    {
        p.problem = std::format("You have L${}: not enough.", *balance);
        changed();
        return std::nullopt;
    }
    p.stage = Stage::Sent;
    p.sentAt = now;
    p.problem.clear();
    changed();
    return Request{p.kind, p.target, p.amount, p.saleType, p.name};
}

void Purchases::transaction(bool success, int32_t amount, std::string_view description)
{
    if(!current_ || current_->stage != Stage::Sent || amount != current_->amount ||
       current_->amount <= 0)
    {
        return;
    }
    Purchase& p = *current_;
    if(success)
    {
        p.stage = Stage::Done;
        p.outcome = p.kind == Kind::Pay ? std::format("Paid L${} to {}.", p.amount, p.name)
                                        : std::format("Bought {} for L${}.", p.name, p.amount);
    }
    else
    {
        p.stage = Stage::Failed;
        p.outcome = description.empty() ? std::string("It was refused; nothing was paid.")
                                        : std::format("It was refused: {}", description);
    }
    changed();
}

void Purchases::alert(std::string_view message)
{
    if(!current_ || current_->stage != Stage::Sent || trimmed(message).empty())
    {
        return;
    }
    current_->stage = Stage::Failed;
    current_->outcome = std::format("The region said: {}", trimmed(message));
    changed();
}

void Purchases::update(double now)
{
    if(!current_ || current_->stage != Stage::Sent)
    {
        return;
    }
    Purchase& p = *current_;
    if(p.kind == Kind::Buy && p.amount == 0 && now - p.sentAt > kFreeSettles)
    {
        p.stage = Stage::Done;
        p.outcome = std::format("Took {} (free): it'll arrive in your inventory.", p.name);
        changed();
    }
    else if(now - p.sentAt > kAnswerSeconds)
    {
        p.stage = Stage::Failed;
        p.outcome = "No answer came from the region. Check your balance before trying again.";
        changed();
    }
}

void Purchases::dismiss()
{
    if(current_ && (current_->stage == Stage::Done || current_->stage == Stage::Failed))
    {
        current_.reset();
        changed();
    }
}

} // namespace viewer
