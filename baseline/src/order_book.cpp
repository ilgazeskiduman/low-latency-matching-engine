#include "order_book.hpp"

#include <algorithm>
#include <iterator>

namespace matching {

namespace {
bool valid(const Order& order) {
    if (order.id == 0 || order.quantity <= 0) return false;
    if (order.side != Side::Buy && order.side != Side::Sell) return false;
    if (order.type == Type::Limit) return order.price > 0;
    if (order.type == Type::Market) return order.price == 0;
    return false;
}

bool crosses(const Order& incoming, Price maker_price) {
    if (incoming.type == Type::Market) return true;
    return incoming.side == Side::Buy
        ? incoming.price >= maker_price
        : incoming.price <= maker_price;
}
} // namespace

template <typename Book>
void OrderBook::match(const Order& incoming, Book& opposite,
                      Quantity& remaining, Result& result) {
    while (remaining > 0 && !opposite.empty()) {
        auto level = opposite.begin(); // best price due to map ordering
        if (!crosses(incoming, level->first)) break;
        auto& queue = level->second;
        auto& maker = queue.front(); // FIFO within the best price
        const auto quantity = std::min(remaining, maker.remaining);

        // Execute at the resting (maker) order's price.
        result.trades.push_back({maker.id, incoming.id, level->first, quantity});
        remaining -= quantity;
        maker.remaining -= quantity;

        if (maker.remaining == 0) {
            index_.erase(maker.id);
            queue.pop_front();
            if (queue.empty()) opposite.erase(level);
        }
    }
}

template <typename Book>
void OrderBook::rest(const Order& incoming, Book& own, Quantity remaining) {
    auto [level, new_level] = own.try_emplace(incoming.price);
    try {
        level->second.push_back({incoming.id, remaining});
    } catch (...) {
        if (new_level) own.erase(level);
        throw;
    }
    const auto position = std::prev(level->second.end());
    try {
        index_.emplace(incoming.id, Location{incoming.side, incoming.price, position});
    } catch (...) {
        level->second.erase(position);
        if (level->second.empty()) own.erase(level);
        throw;
    }
}

Result OrderBook::submit(const Order& order) {
    if (!valid(order)) {
        Result r; r.reason = RejectReason::InvalidOrder; return r;
    }
    if (index_.contains(order.id)) {
        Result r; r.reason = RejectReason::DuplicateActiveId; return r;
    }
    Result result;
    result.status = Status::Accepted;
    Quantity remaining = order.quantity;

    if (order.side == Side::Buy) match(order, asks_, remaining, result);
    else match(order, bids_, remaining, result);
    result.filled = order.quantity - remaining;

    if (remaining > 0 && order.type == Type::Limit) {
        if (order.side == Side::Buy) rest(order, bids_, remaining);
        else rest(order, asks_, remaining);
        result.resting = remaining;
    } else {
        // Market orders never rest: unfilled volume is cancelled (IOC).
        result.unfilled_cancelled = remaining;
    }
    return result;
}

bool OrderBook::cancel(OrderId id) {
    auto found = index_.find(id);
    if (found == index_.end()) return false;
    const Location loc = found->second;
    auto remove = [&](auto& book) {
        auto level = book.find(loc.price);
        level->second.erase(loc.position); // constant-time list removal
        if (level->second.empty()) book.erase(level);
    };
    if (loc.side == Side::Buy) remove(bids_);
    else remove(asks_);
    index_.erase(found);
    return true;
}

std::optional<Price> OrderBook::best_bid() const {
    if (bids_.empty()) return std::nullopt;
    return bids_.begin()->first;
}
std::optional<Price> OrderBook::best_ask() const {
    if (asks_.empty()) return std::nullopt;
    return asks_.begin()->first;
}
std::size_t OrderBook::active_count() const noexcept { return index_.size(); }

std::vector<Level> OrderBook::snapshot(Side side) const {
    std::vector<Level> levels;
    const auto append = [&](const auto& book) {
        for (const auto& [price, queue] : book) {
            levels.push_back({price, {queue.begin(), queue.end()}});
        }
    };
    if (side == Side::Buy) append(bids_);
    else append(asks_);
    return levels;
}

bool OrderBook::check_invariants() const {
    if (best_bid() && best_ask() && *best_bid() >= *best_ask()) return false;
    std::size_t count = 0;
    const auto check = [&](const auto& book, Side side) {
        for (const auto& [price, queue] : book) {
            if (price <= 0 || queue.empty()) return false;
            for (auto it = queue.begin(); it != queue.end(); ++it) {
                if (it->remaining <= 0) return false;
                const auto found = index_.find(it->id);
                if (found == index_.end() || found->second.side != side ||
                    found->second.price != price ||
                    &*found->second.position != &*it) return false;
                ++count;
            }
        }
        return true;
    };
    return check(bids_, Side::Buy) && check(asks_, Side::Sell) &&
           count == index_.size();
}

std::string_view to_string(RejectReason reason) noexcept {
    switch (reason) {
        case RejectReason::None: return "none";
        case RejectReason::InvalidOrder: return "invalid order";
        case RejectReason::DuplicateActiveId: return "duplicate active ID";
    }
    return "unknown";
}

} // namespace matching
