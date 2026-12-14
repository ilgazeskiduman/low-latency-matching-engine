#include "order_book.hpp"

#include <algorithm>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace matching;

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error( \
    std::string(__FILE__) + ":" + std::to_string(__LINE__) + ": " #expr); } while (false)

namespace {
Order limit(OrderId id, Side side, Price price, Quantity qty) {
    return {id, side, Type::Limit, price, qty};
}
Order market(OrderId id, Side side, Quantity qty) {
    return {id, side, Type::Market, 0, qty};
}

void empty_and_invalid() {
    OrderBook b;
    CHECK(!b.best_bid() && !b.best_ask() && b.active_count() == 0);
    CHECK(!b.cancel(99));
    CHECK(b.submit(limit(0, Side::Buy, 100, 1)).reason == RejectReason::InvalidOrder);
    CHECK(b.submit(limit(1, Side::Buy, 0, 1)).reason == RejectReason::InvalidOrder);
    CHECK(b.submit(limit(1, Side::Buy, 100, 0)).reason == RejectReason::InvalidOrder);
    CHECK(b.submit(limit(1, Side::Buy, -1, 5)).reason == RejectReason::InvalidOrder);
    CHECK(b.submit(limit(1, Side::Buy, 100, -1)).reason == RejectReason::InvalidOrder);
    CHECK(b.submit({1, Side::Buy, Type::Market, 100, 2}).reason == RejectReason::InvalidOrder);
    CHECK(b.active_count() == 0 && b.check_invariants());
}
void non_crossing() {
    OrderBook b;
    CHECK(b.submit(limit(1, Side::Buy, 99, 12)).resting == 12);
    CHECK(b.submit(limit(2, Side::Sell, 101, 9)).resting == 9);
    CHECK(b.best_bid() == 99 && b.best_ask() == 101);
    CHECK(b.active_count() == 2 && b.check_invariants());
}
void buy_price_time_priority() {
    OrderBook b;
    CHECK(b.submit(limit(1, Side::Sell, 101, 10)).resting == 10);
    CHECK(b.submit(limit(2, Side::Sell, 100, 4)).resting == 4);
    CHECK(b.submit(limit(3, Side::Sell, 100, 6)).resting == 6);
    const auto r = b.submit(limit(4, Side::Buy, 101, 12));
    const std::vector<Trade> expected{{2,4,100,4},{3,4,100,6},{1,4,101,2}};
    CHECK(r.trades == expected && r.filled == 12 && r.resting == 0);
    CHECK(b.snapshot(Side::Sell).front().orders.front().remaining == 8);
    CHECK(b.active_count() == 1 && b.check_invariants());
}
void sell_price_time_priority() {
    OrderBook b;
    CHECK(b.submit(limit(1, Side::Buy, 98, 10)).resting == 10);
    CHECK(b.submit(limit(2, Side::Buy, 100, 4)).resting == 4);
    CHECK(b.submit(limit(3, Side::Buy, 100, 6)).resting == 6);
    auto r = b.submit(limit(4, Side::Sell, 98, 12));
    const std::vector<Trade> expected{{2,4,100,4},{3,4,100,6},{1,4,98,2}};
    CHECK(r.trades == expected && r.filled == 12 && r.resting == 0);
    CHECK(b.snapshot(Side::Buy).front().orders.front().remaining == 8);
    CHECK(b.check_invariants());
}
void limit_residual_and_price_boundary() {
    OrderBook b;
    CHECK(b.submit(limit(1, Side::Sell, 100, 3)).resting == 3);
    CHECK(b.submit(limit(2, Side::Sell, 102, 8)).resting == 8);
    auto r = b.submit(limit(3, Side::Buy, 101, 7));
    CHECK(r.filled == 3 && r.resting == 4 && r.unfilled_cancelled == 0);
    CHECK(b.best_bid() == 101 && b.best_ask() == 102 && b.check_invariants());
}
void partial_fills_keep_fifo() {
    OrderBook b;
    CHECK(b.submit(limit(1, Side::Sell, 100, 10)).resting == 10);
    CHECK(b.submit(limit(2, Side::Sell, 100, 5)).resting == 5);
    CHECK(b.submit(market(3, Side::Buy, 4)).filled == 4);
    auto r = b.submit(market(4, Side::Buy, 7));
    const std::vector<Trade> expected{{1,4,100,6},{2,4,100,1}};
    CHECK(r.trades == expected && b.check_invariants());
}
void market_ioc() {
    OrderBook b;
    auto empty = b.submit(market(1, Side::Buy, 7));
    CHECK(empty.filled == 0 && empty.resting == 0 && empty.unfilled_cancelled == 7);
    CHECK(b.submit(limit(2, Side::Buy, 99, 2)).resting == 2);
    auto r = b.submit(market(3, Side::Sell, 5));
    CHECK(r.filled == 2 && r.resting == 0 && r.unfilled_cancelled == 3);
    CHECK(b.active_count() == 0 && b.check_invariants());
}
void cancellation_and_duplicate() {
    OrderBook b;
    CHECK(b.submit(limit(1, Side::Buy, 100, 2)).resting == 2);
    CHECK(b.submit(limit(2, Side::Buy, 100, 3)).resting == 3);
    CHECK(b.submit(limit(3, Side::Buy, 100, 4)).resting == 4);
    CHECK(b.submit(limit(2, Side::Sell, 100, 1)).reason == RejectReason::DuplicateActiveId);
    CHECK(b.cancel(2) && !b.cancel(2));
    auto r = b.submit(market(4, Side::Sell, 6));
    const std::vector<Trade> expected{{1,4,100,2},{3,4,100,4}};
    CHECK(r.trades == expected && b.active_count() == 0);
    CHECK(b.submit(limit(2, Side::Sell, 102, 1)).resting == 1); // reuse inactive ID
    CHECK(b.cancel(2) && !b.best_ask() && b.check_invariants());
}
void cancel_best_level() {
    OrderBook b;
    CHECK(b.submit(limit(1, Side::Buy, 99, 2)).resting == 2);
    CHECK(b.submit(limit(2, Side::Buy, 100, 3)).resting == 3);
    CHECK(b.cancel(2));
    CHECK(b.best_bid() == 99 && b.check_invariants());
}

// Deliberately simple reference implementation: a flat vector and linear scans.
struct RefOrder { Order order; Quantity remaining; };
struct Reference {
    std::vector<RefOrder> orders;
    Result submit(Order incoming) {
        Result r;
        r.status = Status::Accepted;
        auto remaining = incoming.quantity;
        while (remaining > 0) {
            auto best = orders.end();
            for (auto it = orders.begin(); it != orders.end(); ++it) {
                if (it->order.side == incoming.side) continue;
                if (incoming.type == Type::Limit &&
                    (incoming.side == Side::Buy ? it->order.price > incoming.price
                                                : it->order.price < incoming.price)) continue;
                if (best == orders.end() ||
                    (incoming.side == Side::Buy ? it->order.price < best->order.price
                                               : it->order.price > best->order.price))
                    best = it; // ties keep the earliest insertion
            }
            if (best == orders.end()) break;
            auto qty = std::min(remaining, best->remaining);
            r.trades.push_back({best->order.id, incoming.id, best->order.price, qty});
            remaining -= qty;
            best->remaining -= qty;
            if (!best->remaining) orders.erase(best);
        }
        r.filled = incoming.quantity - remaining;
        if (incoming.type == Type::Limit && remaining) {
            orders.push_back({incoming,remaining}); r.resting = remaining;
        } else r.unfilled_cancelled = remaining;
        return r;
    }
    bool cancel(OrderId id) {
        auto it = std::find_if(orders.begin(), orders.end(),
                               [&](const auto& o){return o.order.id == id;});
        if (it == orders.end()) return false;
        orders.erase(it); return true;
    }
    std::vector<Level> snapshot(Side side) const {
        std::vector<RefOrder> filtered;
        for (const auto& o : orders) if (o.order.side == side) filtered.push_back(o);
        std::stable_sort(filtered.begin(), filtered.end(), [&](const auto& a, const auto& b) {
            return side == Side::Buy ? a.order.price > b.order.price : a.order.price < b.order.price;
        });
        std::vector<Level> result;
        for (const auto& o : filtered) {
            if (result.empty() || result.back().price != o.order.price)
                result.push_back({o.order.price,{}});
            result.back().orders.push_back({o.order.id,o.remaining});
        }
        return result;
    }
};
void compare_levels(const std::vector<Level>& a, const std::vector<Level>& b) {
    CHECK(a.size() == b.size());
    for (std::size_t i=0; i<a.size(); ++i) {
        CHECK(a[i].price == b[i].price && a[i].orders.size() == b[i].orders.size());
        for (std::size_t j=0; j<a[i].orders.size(); ++j) {
            CHECK(a[i].orders[j].id == b[i].orders[j].id);
            CHECK(a[i].orders[j].remaining == b[i].orders[j].remaining);
        }
    }
}
void randomized_differential() {
    for (unsigned seed : {7u, 19u, 42u, 2026u}) {
        std::mt19937 rng(seed);
        OrderBook b;
        Reference ref;
        for (OrderId id=1; id<=5000; ++id) {
            if (rng()%5 == 0 && id > 1) {
                OrderId target = 1 + rng()%(id-1);
                CHECK(b.cancel(target) == ref.cancel(target));
            } else {
                const auto side = rng()%2 ? Side::Buy : Side::Sell;
                const Quantity qty = 1+static_cast<Quantity>(rng()%30);
                const Price price = 95+static_cast<Price>(rng()%11);
                const auto order = rng()%5 == 0 ? market(id,side,qty) : limit(id,side,price,qty);
                auto a = b.submit(order);
                auto expected = ref.submit(order);
                CHECK(a.status == Status::Accepted && a.trades == expected.trades);
                CHECK(a.filled == expected.filled && a.resting == expected.resting);
                CHECK(a.unfilled_cancelled == expected.unfilled_cancelled);
                CHECK(a.filled+a.resting+a.unfilled_cancelled == qty);
            }
            CHECK(b.check_invariants() && b.active_count() == ref.orders.size());
            compare_levels(b.snapshot(Side::Buy), ref.snapshot(Side::Buy));
            compare_levels(b.snapshot(Side::Sell), ref.snapshot(Side::Sell));
        }
    }
}
void arbitrary_ids_and_pool_reuse() {
    OrderBook b;
    std::vector<OrderId> ids;
    for (OrderId i=1;i<=20000;++i) {
        OrderId id=(i<<40)|i; // high bits exercise the hash mixer
        ids.push_back(id);
        CHECK(b.submit(limit(id,Side::Sell,100,1)).resting==1);
    }
    CHECK(b.check_invariants());
    for (std::size_t i=0;i<ids.size();i+=2) CHECK(b.cancel(ids[i]));
    CHECK(b.active_count()==10000 && b.check_invariants());
    const auto r=b.submit(market(1,Side::Buy,10000));
    CHECK(r.filled==10000 && r.trades.size()==10000);
    for (std::size_t i=0;i<r.trades.size();++i) CHECK(r.trades[i].maker==ids[2*i+1]);
    CHECK(b.active_count()==0 && b.check_invariants());
    for (std::size_t i=0;i<ids.size();++i)
        CHECK(b.submit(limit(ids[i],Side::Buy,99,1)).resting==1);
    CHECK(b.active_count()==20000 && b.check_invariants());
}
void reusable_result_reset() {
    OrderBook b(128);
    Result r;
    b.submit_into(limit(1,Side::Sell,100,10),r);
    CHECK(r.status==Status::Accepted && r.resting==10);
    b.submit_into(market(2,Side::Buy,4),r);
    CHECK(r.filled==4 && r.trades.size()==1);
    const auto capacity=r.trades.capacity();
    b.submit_into(limit(3,Side::Buy,0,1),r);
    CHECK(r.status==Status::Rejected && r.reason==RejectReason::InvalidOrder);
    CHECK(r.filled==0 && r.resting==0 && r.unfilled_cancelled==0 && r.trades.empty());
    CHECK(r.trades.capacity()==capacity);
    b.submit_into(limit(1,Side::Sell,101,1),r);
    CHECK(r.reason==RejectReason::DuplicateActiveId && r.trades.empty());
    b.submit_into(market(4,Side::Buy,10),r);
    CHECK(r.status==Status::Accepted && r.reason==RejectReason::None && r.filled==6);
    CHECK(r.unfilled_cancelled==4 && r.resting==0 && r.trades.size()==1);
    CHECK(b.check_invariants());
}
} // namespace

int main() {
    const std::pair<const char*, void(*)()> tests[] = {
        {"empty and invalid orders", empty_and_invalid},
        {"non-crossing orders", non_crossing},
        {"buy price-time priority", buy_price_time_priority},
        {"sell price-time priority", sell_price_time_priority},
        {"limit residual and price boundary", limit_residual_and_price_boundary},
        {"partial fills retain FIFO", partial_fills_keep_fifo},
        {"market IOC", market_ioc},
        {"cancellation and duplicates", cancellation_and_duplicate},
        {"cancel best level", cancel_best_level},
        {"20,000 randomized differential operations", randomized_differential},
        {"large arbitrary IDs and free-slot reuse", arbitrary_ids_and_pool_reuse},
        {"reusable result and rejection reset", reusable_result_reset}
    };
    int failed = 0;
    for (const auto& [name, fn] : tests) {
        try { fn(); std::cout << "PASS: " << name << '\n'; }
        catch (const std::exception& e) { ++failed; std::cerr << "FAIL: " << name << ": " << e.what() << '\n'; }
    }
    std::cout << (std::size(tests)-static_cast<std::size_t>(failed)) << "/" << std::size(tests) << " tests passed\n";
    return failed ? 1 : 0;
}
