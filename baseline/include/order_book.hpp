#pragma once

#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace matching {

using OrderId = std::uint64_t;
using Price = std::int64_t; // integer ticks, never floating-point money
using Quantity = std::int64_t;

enum class Side { Buy, Sell };
enum class Type { Limit, Market };
enum class Status { Accepted, Rejected };
enum class RejectReason { None, InvalidOrder, DuplicateActiveId };

struct Order {
    OrderId id{};
    Side side{};
    Type type{};
    Price price{}; // market orders must use 0
    Quantity quantity{};
};

struct Trade {
    OrderId maker{};
    OrderId taker{};
    Price price{};
    Quantity quantity{};
    bool operator==(const Trade&) const = default;
};

struct Result {
    Status status{Status::Rejected};
    RejectReason reason{RejectReason::None};
    Quantity filled{};
    Quantity resting{};
    Quantity unfilled_cancelled{};
    std::vector<Trade> trades;
};

struct RestingOrder {
    OrderId id{};
    Quantity remaining{};
};

struct Level {
    Price price{};
    std::vector<RestingOrder> orders;
};

class OrderBook {
public:
    OrderBook() = default;
    // The ID index stores iterators into the book. Do not implicitly copy it.
    OrderBook(const OrderBook&) = delete;
    OrderBook& operator=(const OrderBook&) = delete;
    OrderBook(OrderBook&&) = delete;
    OrderBook& operator=(OrderBook&&) = delete;

    [[nodiscard]] Result submit(const Order& order);
    [[nodiscard]] bool cancel(OrderId id);
    [[nodiscard]] std::optional<Price> best_bid() const;
    [[nodiscard]] std::optional<Price> best_ask() const;
    [[nodiscard]] std::size_t active_count() const noexcept;
    [[nodiscard]] std::vector<Level> snapshot(Side side) const;
    [[nodiscard]] bool check_invariants() const;

private:
    using Queue = std::list<RestingOrder>;
    using Bids = std::map<Price, Queue, std::greater<Price>>;
    using Asks = std::map<Price, Queue, std::less<Price>>;
    struct Location {
        Side side;
        Price price;
        Queue::iterator position;
    };

    Bids bids_;
    Asks asks_;
    std::unordered_map<OrderId, Location> index_;

    template <typename Book>
    void match(const Order& incoming, Book& opposite, Quantity& remaining,
               Result& result);

    template <typename Book>
    void rest(const Order& incoming, Book& own, Quantity remaining);
};

std::string_view to_string(RejectReason reason) noexcept;

} // namespace matching
