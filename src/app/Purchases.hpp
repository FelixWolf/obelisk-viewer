#pragma once

// Paying objects and buying them: one at a time, each through its stages,
// and nothing sent until it's confirmed.
//
//   Loading     what it takes is being asked for: a payment, the amounts
//               the object offers (PayPriceReply) and its owner; a sale,
//               its price and owner, asked afresh (prices change)
//   Choosing    a payment: an amount picked (or typed)
//   Confirming  the amount, to whom and the balance after, shown; Confirm
//               counts only a moment after this shows (kArmSeconds), so the
//               press that chose can't also confirm
//   Sent        sent, waiting for the outcome: the transaction (the next
//               MoneyBalanceReply with its amount), the region's refusal
//               (an alert), or no answer for kAnswerSeconds
//   Done/Failed what happened, until it's closed
//
// Times are seconds on any one clock.

#include "viewer/core/Uuid.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace viewer
{

// What's paid or bought.
struct PurchaseTarget
{
    uint64_t region = 0;
    Uuid object;          // a payment: the prim clicked; a sale: the root
    uint32_t localId = 0; // a sale: the root's
};

class Purchases
{
public:
    static constexpr double kArmSeconds = 0.75;
    static constexpr double kAnswerSeconds = 15.0;
    // llSetPayPrice's: no such button (or field), and the default amounts.
    static constexpr int32_t kPriceHide = -1;
    static constexpr int32_t kPriceDefault = -2;
    static constexpr int32_t kDefaultButtons[4] = {1, 5, 10, 20};

    enum class Kind : uint8_t
    {
        Pay,
        Buy,
    };
    enum class Stage : uint8_t
    {
        Loading,
        Choosing,
        Confirming,
        Sent,
        Done,
        Failed,
    };
    // Sale types (llsaleinfo.h): a copy, the object itself, what's in it.
    static constexpr uint8_t kSaleOriginal = 1;
    static constexpr uint8_t kSaleCopy = 2;
    static constexpr uint8_t kSaleContents = 3;

    struct Purchase
    {
        uint64_t serial = 0;
        Kind kind = Kind::Pay;
        PurchaseTarget target;
        Stage stage = Stage::Loading;
        // The object's (from its properties): its name, its owner (whom the
        // money goes to) and whether that's a group.
        std::string name;
        Uuid owner;
        bool groupOwned = false;
        bool propertiesKnown = false;
        // A payment: the amounts offered (buttons), whether another may be
        // typed, and the amount it suggests for that.
        bool pricesKnown = false;
        std::vector<int32_t> amounts;
        bool otherAmount = true;
        std::optional<int32_t> suggested;
        // A sale: its type.
        uint8_t saleType = 0;
        // Chosen (a payment) or the price (a sale).
        int32_t amount = 0;
        double confirmFrom = 0.0; // Confirming: when Confirm counts
        double sentAt = 0.0;
        // Choosing: why the amount picked can't be. Done or Failed: what
        // happened.
        std::string problem;
        std::string outcome;
    };

    // The purchase under way (or just ended), if any.
    const Purchase* current() const { return current_ ? &*current_ : nullptr; }
    // Counts changes (to show them again).
    uint64_t version() const { return version_; }

    // Starts one, in place of one not yet sent; false (nothing started)
    // while one's sent and its outcome's not in.
    bool pay(const PurchaseTarget& target, double now);
    bool buy(const PurchaseTarget& target, double now);

    // A payment's amounts (PayPriceReply) for `object`.
    void payPrices(const Uuid& object, int32_t defaultPrice, std::span<const int32_t> buttons,
                   double now);
    // `object`'s properties, received since the purchase started.
    void properties(const Uuid& object, std::string_view name, const Uuid& owner, const Uuid& group,
                    uint8_t saleType, int32_t salePrice, double now);

    // A payment's amount picked (a button's) or typed; then it's to be
    // confirmed. False, and `problem` says why, if it can't be (not a
    // whole positive number, more than `balance` if that's known, or a
    // typed one where the object takes only its buttons').
    bool choose(int32_t amount, std::optional<int32_t> balance, double now);
    bool chooseTyped(std::string_view text, std::optional<int32_t> balance, double now);
    // From Confirming back to choosing (a payment).
    void back();
    // Gone without sending (not once it's sent).
    void cancel();

    // Confirm pressed: what to send, if it's confirmable now (armed, all
    // known, the amount still within `balance`). It's then Sent.
    struct Request
    {
        Kind kind = Kind::Pay;
        PurchaseTarget target;
        int32_t amount = 0;
        uint8_t saleType = 0;
        std::string name;
    };
    std::optional<Request> confirm(std::optional<int32_t> balance, double now);

    // After it's sent: a transaction's outcome (MoneyBalanceReply), counted
    // if its amount is this one's; the region's alert; time passing.
    void transaction(bool success, int32_t amount, std::string_view description);
    void alert(std::string_view message);
    void update(double now);
    // Done or Failed: closed.
    void dismiss();

private:
    void changed() { version_++; }
    // Loading: on to Choosing or Confirming once all it needs is in.
    void loaded(double now);
    void confirming(double now);

    std::optional<Purchase> current_;
    uint64_t nextSerial_ = 1;
    uint64_t version_ = 0;
};

} // namespace viewer
