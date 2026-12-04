#include "Purchases.hpp"

#include <doctest/doctest.h>

#include <array>

using namespace viewer;

namespace
{

const Uuid kObject = *Uuid::parse("aaaaaaaa-0000-0000-0000-000000000001");
const Uuid kOther = *Uuid::parse("aaaaaaaa-0000-0000-0000-000000000002");
const Uuid kOwner = *Uuid::parse("bbbbbbbb-0000-0000-0000-000000000001");
const Uuid kGroup = *Uuid::parse("cccccccc-0000-0000-0000-000000000001");

PurchaseTarget target()
{
    return {1, kObject, 42};
}

// A payment loaded: the object's properties and its amounts (llSetPayPrice
// as given).
Purchases loadedPayment(int32_t defaultPrice, std::array<int32_t, 4> buttons)
{
    Purchases p;
    REQUIRE(p.pay(target(), 0.0));
    p.properties(kObject, "Tip jar", kOwner, Uuid(), 0, 0, 0.0);
    CHECK(p.current()->stage == Purchases::Stage::Loading); // amounts still to come
    p.payPrices(kObject, defaultPrice, buttons, 0.0);
    return p;
}

} // namespace

TEST_CASE("Purchases: paying, from the amounts offered to the outcome")
{
    using Stage = Purchases::Stage;
    Purchases p = loadedPayment(Purchases::kPriceDefault,
                                {Purchases::kPriceDefault, 50, Purchases::kPriceHide, 0});
    const auto* pay = p.current();
    REQUIRE(pay);
    CHECK(pay->stage == Stage::Choosing);
    CHECK(pay->name == "Tip jar");
    CHECK(pay->owner == kOwner);
    CHECK_FALSE(pay->groupOwned);
    CHECK(pay->amounts == std::vector<int32_t>{1, 50}); // a default, a set one; hidden and 0 not
    CHECK(pay->otherAmount);
    CHECK_FALSE(pay->suggested);

    // Nothing's confirmable before an amount's chosen.
    CHECK_FALSE(p.confirm(100, 1.0));
    // More than we have: said, still choosing.
    CHECK_FALSE(p.choose(50, 20, 1.0));
    CHECK(p.current()->stage == Stage::Choosing);
    CHECK(p.current()->problem.find("20") != std::string::npos);
    CHECK(p.choose(50, 100, 1.0));
    CHECK(p.current()->stage == Stage::Confirming);
    CHECK(p.current()->problem.empty());

    // Not armed yet: the press that chose doesn't confirm.
    CHECK_FALSE(p.confirm(100, 1.0));
    CHECK_FALSE(p.confirm(100, 1.0 + Purchases::kArmSeconds * 0.5));
    // Back, and choosing again re-arms.
    p.back();
    CHECK(p.current()->stage == Stage::Choosing);
    CHECK(p.chooseTyped(" L$ 7 ", 100, 2.0));
    CHECK(p.current()->amount == 7);
    CHECK_FALSE(p.confirm(100, 2.1));
    // The balance fell meanwhile: not sent.
    CHECK_FALSE(p.confirm(5, 3.0));
    CHECK(p.current()->stage == Stage::Confirming);
    const auto request = p.confirm(100, 3.0);
    REQUIRE(request);
    CHECK(request->kind == Purchases::Kind::Pay);
    CHECK(request->target.object == kObject);
    CHECK(request->amount == 7);
    CHECK(request->name == "Tip jar");
    CHECK(p.current()->stage == Stage::Sent);
    CHECK_FALSE(p.confirm(100, 4.0)); // once only

    // Sent: no new purchase, and it can't be cancelled.
    CHECK_FALSE(p.pay(target(), 4.0));
    p.cancel();
    REQUIRE(p.current());
    // Another transaction's outcome isn't this one's.
    p.transaction(true, 50, "");
    CHECK(p.current()->stage == Stage::Sent);
    p.transaction(true, 7, "");
    CHECK(p.current()->stage == Stage::Done);
    CHECK(p.current()->outcome == "Paid L$7 to Tip jar.");
    p.dismiss();
    CHECK_FALSE(p.current());
}

TEST_CASE("Purchases: typed amounts checked")
{
    Purchases p = loadedPayment(
        25, {10, Purchases::kPriceHide, Purchases::kPriceHide, Purchases::kPriceHide});
    CHECK(p.current()->suggested == 25);
    for(const char* wrong : {"", "abc", "5.5", "-3", "0", "99999999999", "12x"})
    {
        INFO(wrong);
        CHECK_FALSE(p.chooseTyped(wrong, 1000, 0.0));
        CHECK(p.current()->stage == Purchases::Stage::Choosing);
        CHECK_FALSE(p.current()->problem.empty());
    }
    CHECK(p.chooseTyped("1000", 1000, 0.0)); // all of it
    // Unknown balance: the region decides.
    p.back();
    CHECK(p.chooseTyped("5000", std::nullopt, 0.0));
}

TEST_CASE("Purchases: an object taking only its own amounts, or none")
{
    Purchases p =
        loadedPayment(Purchases::kPriceHide,
                      {100, Purchases::kPriceHide, Purchases::kPriceHide, Purchases::kPriceHide});
    CHECK_FALSE(p.current()->otherAmount);
    CHECK_FALSE(p.chooseTyped("3", 1000, 0.0));
    CHECK_FALSE(p.choose(3, 1000, 0.0));
    CHECK(p.choose(100, 1000, 0.0));

    Purchases none =
        loadedPayment(Purchases::kPriceHide, {Purchases::kPriceHide, Purchases::kPriceHide,
                                              Purchases::kPriceHide, Purchases::kPriceHide});
    CHECK(none.current()->stage == Purchases::Stage::Failed);
}

TEST_CASE("Purchases: answers about other objects, or late, are ignored")
{
    Purchases p;
    REQUIRE(p.pay(target(), 0.0));
    p.properties(kOther, "Not it", kOwner, Uuid(), 0, 0, 0.0);
    p.payPrices(kOther, 5, std::array<int32_t, 4>{1, 2, 3, 4}, 0.0);
    CHECK(p.current()->stage == Purchases::Stage::Loading);
    CHECK_FALSE(p.current()->propertiesKnown);
    CHECK_FALSE(p.current()->pricesKnown);
    // An owner that isn't known: nothing to pay to.
    p.properties(kObject, "Jar", Uuid(), Uuid(), 0, 0, 0.0);
    CHECK(p.current()->stage == Purchases::Stage::Failed);
}

TEST_CASE("Purchases: buying, at the price asked for afresh")
{
    using Stage = Purchases::Stage;
    Purchases p;
    REQUIRE(p.buy(target(), 0.0));
    CHECK(p.current()->kind == Purchases::Kind::Buy);
    CHECK_FALSE(p.confirm(1000, 5.0)); // nothing known yet
    // Deeded to a group: its owner is the group.
    p.properties(kObject, "Chair", kGroup, kGroup, Purchases::kSaleCopy, 150, 1.0);
    const auto* buy = p.current();
    CHECK(buy->stage == Stage::Confirming);
    CHECK(buy->groupOwned);
    CHECK(buy->amount == 150);
    CHECK_FALSE(p.confirm(1000, 1.2)); // not armed
    CHECK_FALSE(p.confirm(100, 2.0));  // not enough
    CHECK(p.current()->problem.find("100") != std::string::npos);
    const auto request = p.confirm(1000, 2.0);
    REQUIRE(request);
    CHECK(request->kind == Purchases::Kind::Buy);
    CHECK(request->saleType == Purchases::kSaleCopy);
    CHECK(request->amount == 150);
    CHECK(request->target.localId == 42);
    // Refused by the region (an alert).
    p.alert("  Unable to buy: the price changed. ");
    CHECK(p.current()->stage == Stage::Failed);
    CHECK(p.current()->outcome == "The region said: Unable to buy: the price changed.");
    // A new one may start once it's failed.
    CHECK(p.buy(target(), 3.0));
}

TEST_CASE("Purchases: not for sale; free; no answer")
{
    using Stage = Purchases::Stage;
    Purchases p;
    REQUIRE(p.buy(target(), 0.0));
    p.properties(kObject, "Rock", kOwner, Uuid(), 0, 0, 0.0);
    CHECK(p.current()->stage == Stage::Failed);
    CHECK(p.current()->outcome == "It isn't for sale.");

    REQUIRE(p.buy(target(), 0.0));
    p.properties(kObject, "Freebie", kOwner, Uuid(), Purchases::kSaleContents, 0, 0.0);
    REQUIRE(p.confirm(0, 1.0)); // free: no balance needed
    p.update(2.0);
    CHECK(p.current()->stage == Stage::Sent);
    p.update(5.0);
    CHECK(p.current()->stage == Stage::Done);

    REQUIRE(p.pay(target(), 0.0));
    p.properties(kObject, "Jar", kOwner, Uuid(), 0, 0, 0.0);
    p.payPrices(kObject, Purchases::kPriceDefault, std::array<int32_t, 4>{1, 5, 10, 20}, 0.0);
    REQUIRE(p.choose(5, 100, 0.0));
    REQUIRE(p.confirm(100, 1.0));
    p.update(1.0 + Purchases::kAnswerSeconds - 1.0);
    CHECK(p.current()->stage == Stage::Sent);
    p.update(1.0 + Purchases::kAnswerSeconds + 1.0);
    CHECK(p.current()->stage == Stage::Failed);
    // A refusal coming as the transaction's outcome.
    REQUIRE(p.pay(target(), 20.0));
    p.properties(kObject, "Jar", kOwner, Uuid(), 0, 0, 20.0);
    p.payPrices(kObject, 5, std::array<int32_t, 4>{1, 5, 10, 20}, 20.0);
    REQUIRE(p.choose(10, 100, 20.0));
    REQUIRE(p.confirm(100, 21.0));
    p.transaction(false, 10, "Insufficient funds");
    CHECK(p.current()->stage == Stage::Failed);
    CHECK(p.current()->outcome == "It was refused: Insufficient funds");
}
