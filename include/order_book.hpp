#pragma once

#include <cstdint>
#include <functional>
#include <limits>
#include <cstddef>
#include <map>
#include <optional>
#include <string_view>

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
    explicit OrderBook(std::size_t expected_active = 0);
    // Intrusive links point into the ID index and price levels; non-copyable.
    OrderBook(const OrderBook&) = delete;
    OrderBook& operator=(const OrderBook&) = delete;
    OrderBook(OrderBook&&) = delete;
    OrderBook& operator=(OrderBook&&) = delete;

    [[nodiscard]] Result submit(const Order& order);
    // Caller-owned buffer: clear trades but retain capacity between submissions.
    void submit_into(const Order& order, Result& result);
    [[nodiscard]] bool cancel(OrderId id);
    [[nodiscard]] std::optional<Price> best_bid() const;
    [[nodiscard]] std::optional<Price> best_ask() const;
    [[nodiscard]] std::size_t active_count() const noexcept;
    [[nodiscard]] std::vector<Level> snapshot(Side side) const;
    [[nodiscard]] bool check_invariants() const;

private:
    using Slot = std::uint32_t;
    static constexpr Slot nil = 0;
    struct Queue;
    struct Node {
        OrderId id{};
        Quantity remaining{};
        Queue* level{};
        Slot prev{};
        Slot next{};
    };
    struct Queue {
        Price price;
        Side side;
        Slot head{};
        Slot tail{};
    };
    struct Entry { OrderId id{}; Slot slot{}; };
    class Index {
    public:
        explicit Index(std::size_t expected);
        [[nodiscard]] Slot find(OrderId id) const noexcept;
        void insert(OrderId id, Slot slot);
        void erase(OrderId id) noexcept;
        [[nodiscard]] std::size_t size() const noexcept { return size_; }
    private:
        std::vector<Entry> table_;
        std::size_t size_{};
        static std::size_t hash(OrderId id) noexcept;
        void grow(std::size_t capacity);
        void place(Entry entry) noexcept;
    };
    using Bids = std::map<Price, Queue, std::greater<Price>>;
    using Asks = std::map<Price, Queue, std::less<Price>>;

    // Compact stable slot indices survive vector reallocation.
    // Freed slots are linked through Node::next and reused.
    Index index_;
    std::vector<Node> nodes_;
    Slot free_head_{};
    Bids bids_;
    Asks asks_;
    Slot allocate(Node node);
    void release(Slot slot) noexcept;

    template <Side S, bool IsMarket, typename Book>
    void match(const Order& incoming, Book& opposite, Quantity& remaining,
               Result& result);

    template <Side S, bool IsMarket, typename Own, typename Opposite>
    void process(const Order& incoming, Own& own, Opposite& opposite,
                 Result& result);

    template <typename Book>
    void rest(const Order& incoming, Book& own, Quantity remaining);
};

std::string_view to_string(RejectReason reason) noexcept;

} // namespace matching
