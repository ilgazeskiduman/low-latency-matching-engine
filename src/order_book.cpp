#include "order_book.hpp"

#include <algorithm>
#include <stdexcept>

namespace matching {
namespace {
bool valid(const Order& order) noexcept {
    if (order.id == 0 || order.quantity <= 0) return false;
    if (order.side != Side::Buy && order.side != Side::Sell) return false;
    if (order.type == Type::Limit) return order.price > 0;
    if (order.type == Type::Market) return order.price == 0;
    return false;
}
} // namespace

std::size_t OrderBook::Index::hash(OrderId id) noexcept {
    // Mix arbitrary 64-bit external IDs, not just sequential benchmark IDs.
    id ^= id >> 33;
    id *= 0xff51afd7ed558ccdULL;
    id ^= id >> 33;
    id *= 0xc4ceb9fe1a85ec53ULL;
    id ^= id >> 33;
    return static_cast<std::size_t>(id);
}
OrderBook::Index::Index(std::size_t expected) {
    std::size_t capacity = 16;
    while (expected > capacity - capacity/4) {
        if (capacity > std::numeric_limits<std::size_t>::max()/2)
            throw std::length_error("index capacity overflow");
        capacity *= 2;
    }
    table_.resize(capacity);
}
OrderBook::Slot OrderBook::Index::find(OrderId id) const noexcept {
    if (id == 0) return nil;
    const auto mask = table_.size()-1;
    auto pos = hash(id)&mask;
    while (table_[pos].id != 0) {
        if (table_[pos].id == id) return table_[pos].slot;
        pos=(pos+1)&mask;
    }
    return nil;
}
void OrderBook::Index::place(Entry entry) noexcept {
    const auto mask = table_.size()-1;
    auto pos = hash(entry.id)&mask;
    while (table_[pos].id != 0) pos=(pos+1)&mask;
    table_[pos]=entry;
}
void OrderBook::Index::grow(std::size_t capacity) {
    std::vector<Entry> next(capacity);
    table_.swap(next);
    for (const auto& entry : next) if (entry.id) place(entry);
}
void OrderBook::Index::insert(OrderId id, Slot slot) {
    if (size_ >= table_.size()-table_.size()/4) {
        if (table_.size() > std::numeric_limits<std::size_t>::max()/2)
            throw std::length_error("index capacity overflow");
        grow(table_.size()*2);
    }
    place({id,slot});
    ++size_;
}
void OrderBook::Index::erase(OrderId id) noexcept {
    if (!id) return;
    const auto mask=table_.size()-1;
    auto hole=hash(id)&mask;
    while (table_[hole].id && table_[hole].id!=id) hole=(hole+1)&mask;
    if (!table_[hole].id) return;
    // Backward-shift deletion: preserve probe chains without tombstones.
    auto pos=(hole+1)&mask;
    while (table_[pos].id) {
        const auto home=hash(table_[pos].id)&mask;
        if (((hole-home)&mask) < ((pos-home)&mask)) {
            table_[hole]=table_[pos];
            hole=pos;
        }
        pos=(pos+1)&mask;
    }
    table_[hole]={};
    --size_;
}

OrderBook::OrderBook(std::size_t expected_active) : index_(expected_active) {
    if (expected_active >= std::numeric_limits<Slot>::max())
        throw std::length_error("too many slots");
    if (expected_active) nodes_.reserve(expected_active+1);
    nodes_.emplace_back(); // slot zero is the null sentinel
}
OrderBook::Slot OrderBook::allocate(Node node) {
    if (free_head_) {
        const Slot slot=free_head_;
        free_head_=nodes_[slot].next;
        nodes_[slot]=node;
        return slot;
    }
    if (nodes_.size() >= std::numeric_limits<Slot>::max())
        throw std::length_error("order slot capacity overflow");
    nodes_.push_back(node);
    return static_cast<Slot>(nodes_.size()-1);
}
void OrderBook::release(Slot slot) noexcept {
    nodes_[slot].id=0;
    nodes_[slot].next=free_head_;
    free_head_=slot;
}

template <Side S, bool IsMarket, typename Book>
void OrderBook::match(const Order& incoming, Book& opposite,
                      Quantity& remaining, Result& result) {
    while (remaining > 0 && !opposite.empty()) {
        auto level = opposite.begin();
        const Price price = level->first;
        if constexpr (!IsMarket) {
            if constexpr (S == Side::Buy) {
                if (incoming.price < price) break;
            } else {
                if (incoming.price > price) break;
            }
        }
        auto& queue = level->second;
        while (remaining > 0 && queue.head) {
            const Slot slot=queue.head;
            Node& maker=nodes_[slot];
            const Quantity quantity=std::min(remaining,maker.remaining);
            result.trades.push_back({maker.id,incoming.id,price,quantity});
            remaining-=quantity;
            maker.remaining-=quantity;
            if (maker.remaining != 0) break;
            queue.head=maker.next;
            if (queue.head) nodes_[queue.head].prev=0;
            else queue.tail=0;
            index_.erase(maker.id);
            release(slot);
        }
        if (!queue.head) opposite.erase(level);
    }
}

template <typename Book>
void OrderBook::rest(const Order& incoming, Book& own, Quantity remaining) {
    auto [level, new_level] =
        own.try_emplace(incoming.price, Queue{incoming.price,incoming.side});
    auto& queue=level->second;
    Slot slot=0;
    try {
        slot=allocate(Node{incoming.id,remaining,&queue,queue.tail,0});
        index_.insert(incoming.id,slot);
    } catch (...) {
        if (slot) release(slot);
        if (new_level) own.erase(level);
        throw;
    }
    if (queue.tail) nodes_[queue.tail].next=slot;
    else queue.head=slot;
    queue.tail=slot;
}

template <Side S, bool IsMarket, typename Own, typename Opposite>
void OrderBook::process(const Order& incoming, Own& own, Opposite& opposite,
                        Result& result) {
    Quantity remaining=incoming.quantity;
    match<S,IsMarket>(incoming,opposite,remaining,result);
    result.filled=incoming.quantity-remaining;
    if constexpr (IsMarket) result.unfilled_cancelled=remaining;
    else if (remaining>0) {
        rest(incoming,own,remaining);
        result.resting=remaining;
    }
}

Result OrderBook::submit(const Order& order) {
    Result result;
    submit_into(order,result);
    return result;
}
void OrderBook::submit_into(const Order& order, Result& result) {
    result.status=Status::Rejected;
    result.reason=RejectReason::None;
    result.filled=result.resting=result.unfilled_cancelled=0;
    result.trades.clear();
    if (!valid(order)) { result.reason=RejectReason::InvalidOrder; return; }
    if (index_.find(order.id)) {
        result.reason=RejectReason::DuplicateActiveId;
        return;
    }
    result.status=Status::Accepted;
    if (order.side==Side::Buy) {
        if (order.type==Type::Market) process<Side::Buy,true>(order,bids_,asks_,result);
        else process<Side::Buy,false>(order,bids_,asks_,result);
    } else {
        if (order.type==Type::Market) process<Side::Sell,true>(order,asks_,bids_,result);
        else process<Side::Sell,false>(order,asks_,bids_,result);
    }
}
bool OrderBook::cancel(OrderId id) {
    const Slot slot=index_.find(id);
    if (!slot) return false;
    const Node node=nodes_[slot];
    Queue& queue=*node.level;
    if (node.prev) nodes_[node.prev].next=node.next;
    else queue.head=node.next;
    if (node.next) nodes_[node.next].prev=node.prev;
    else queue.tail=node.prev;
    index_.erase(id);
    release(slot);
    if (!queue.head) {
        if (queue.side==Side::Buy) bids_.erase(queue.price);
        else asks_.erase(queue.price);
    }
    return true;
}

std::optional<Price> OrderBook::best_bid() const {
    return bids_.empty() ? std::nullopt : std::optional<Price>{bids_.begin()->first};
}
std::optional<Price> OrderBook::best_ask() const {
    return asks_.empty() ? std::nullopt : std::optional<Price>{asks_.begin()->first};
}
std::size_t OrderBook::active_count() const noexcept { return index_.size(); }
std::vector<Level> OrderBook::snapshot(Side side) const {
    std::vector<Level> levels;
    const auto append=[&](const auto& book) {
        levels.reserve(book.size());
        for (const auto& [price,queue] : book) {
            auto& level=levels.emplace_back(Level{price,{}});
            for (Slot slot=queue.head;slot;slot=nodes_[slot].next)
                level.orders.push_back({nodes_[slot].id,nodes_[slot].remaining});
        }
    };
    if (side==Side::Buy) append(bids_);
    else append(asks_);
    return levels;
}
bool OrderBook::check_invariants() const {
    const auto bid=best_bid(),ask=best_ask();
    if (bid && ask && *bid>=*ask) return false;
    std::vector<bool> seen(nodes_.size(),false);
    std::size_t count=0;
    const auto check=[&](const auto& book,Side side) {
        for (const auto& [price,queue] : book) {
            if (price<=0 || !queue.head || !queue.tail ||
                queue.price!=price || queue.side!=side) return false;
            Slot previous=0;
            for (Slot slot=queue.head;slot;) {
                if (slot>=nodes_.size() || seen[slot]) return false;
                seen[slot]=true;
                const Node& node=nodes_[slot];
                if (!node.id || node.remaining<=0 || node.level!=&queue ||
                    node.prev!=previous || index_.find(node.id)!=slot) return false;
                previous=slot;
                slot=node.next;
                ++count;
            }
            if (previous!=queue.tail) return false;
        }
        return true;
    };
    if (!check(bids_,Side::Buy) || !check(asks_,Side::Sell) ||
        count!=index_.size()) return false;
    std::size_t free_count=0;
    for (Slot slot=free_head_;slot;) {
        if (slot>=nodes_.size() || seen[slot] || nodes_[slot].id) return false;
        seen[slot]=true;
        ++free_count;
        slot=nodes_[slot].next;
    }
    return count+free_count+1==nodes_.size();
}
std::string_view to_string(RejectReason reason) noexcept {
    switch (reason) {
        case RejectReason::None:return "none";
        case RejectReason::InvalidOrder:return "invalid order";
        case RejectReason::DuplicateActiveId:return "duplicate active ID";
    }
    return "unknown";
}
} // namespace matching
