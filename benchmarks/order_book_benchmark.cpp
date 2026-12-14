#include "order_book.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace matching;
using Clock = std::chrono::steady_clock;
struct Operation { bool cancel; Order order; };

std::vector<Operation> workload(std::size_t count, unsigned seed, const std::string& scenario) {
    std::mt19937 rng(seed);
    std::vector<Operation> ops;
    ops.reserve(count);
    for (std::size_t i=0; i<count; ++i) {
        const OrderId id = i+1;
        if (i > 0 && rng()%5 < (scenario == "cancel-heavy" ? 3u : 1u)) {
            const auto range = scenario == "cancel-heavy" ? std::min<std::size_t>(i, 1024) : i;
            ops.push_back({true,{scenario == "cancel-heavy" ? id-1-rng()%range : 1+rng()%i}});
            continue;
        }
        Side side = rng()%2 ? Side::Buy : Side::Sell;
        Quantity qty = 1+static_cast<Quantity>(rng()%50);
        Price price = scenario == "wide" ? 1+static_cast<Price>(rng()%10001) : 95+static_cast<Price>(rng()%11);
        Type type = rng()%10 == 0 ? Type::Market : Type::Limit;
        ops.push_back({false,{id,side,type,type==Type::Market ? 0 : price,qty}});
    }
    return ops;
}
struct Summary {
    std::uint64_t trades{}, filled{}, cancelled{}, cancel_hits{}, resting{};
};
void execute(OrderBook& book, const Operation& op, Summary& totals, Result& reusable) {
    if (op.cancel) {
        totals.cancel_hits += book.cancel(op.order.id) ? 1 : 0;
    } else {
#ifdef MATCHING_REUSE_RESULT
        book.submit_into(op.order, reusable);
        const auto& r = reusable;
#else
        (void)reusable;
        const auto r = book.submit(op.order);
#endif
        if (r.status != Status::Accepted) throw std::runtime_error("unexpected rejection");
        totals.trades += r.trades.size(); totals.filled += r.filled;
        totals.cancelled += r.unfilled_cancelled;
    }
}
double percentile(const std::vector<double>& sorted, double p) {
    auto index = static_cast<std::size_t>(std::ceil(p * sorted.size()))-1;
    return sorted[index];
}
int main(int argc, char** argv) {
    try {
        std::size_t n = 200000;
        if (argc > 1) {
            std::string s=argv[1];
            if (s.empty() || s.find_first_not_of("0123456789") != std::string::npos)
                throw std::invalid_argument("expected a positive integer");
            n=std::stoull(s);
        }
        if (n<1000 || n>5000000) throw std::invalid_argument("operation count must be 1000..5000000");
        const std::string scenario = argc > 2 ? argv[2] : "mixed";
        if (scenario != "mixed" && scenario != "wide" && scenario != "cancel-heavy")
            throw std::invalid_argument("scenario must be mixed, wide or cancel-heavy");
        const auto ops = workload(n, 42, scenario);
        { OrderBook warm; Summary totals; Result buffer; for (const auto& op : workload(10000,17,scenario)) execute(warm,op,totals,buffer); }
        OrderBook throughput_book;
        Summary throughput_totals;
        Result throughput_buffer;
        auto start=Clock::now();
        for (const auto& op : ops) execute(throughput_book,op,throughput_totals,throughput_buffer);
        auto end=Clock::now();
        const auto seconds=std::chrono::duration<double>(end-start).count();
        if (!throughput_book.check_invariants()) throw std::runtime_error("book invariant failure");

        OrderBook latency_book;
        Summary latency_totals;
        Result latency_buffer;
        std::vector<double> latency;
        latency.reserve(n);
        for (const auto& op : ops) {
            auto t0=Clock::now();
            execute(latency_book,op,latency_totals,latency_buffer);
            auto t1=Clock::now();
            latency.push_back(std::chrono::duration<double,std::nano>(t1-t0).count());
        }
        if (!latency_book.check_invariants() ||
            latency_book.active_count()!=throughput_book.active_count() ||
            latency_totals.trades!=throughput_totals.trades ||
            latency_totals.filled!=throughput_totals.filled ||
            latency_totals.cancel_hits!=throughput_totals.cancel_hits ||
            latency_totals.cancelled!=throughput_totals.cancelled)
            throw std::runtime_error("replay mismatch");
        std::sort(latency.begin(),latency.end());
        std::cout << std::fixed << std::setprecision(2)
                  << "Synthetic single-threaded workload (seed 42)\n"
#ifdef MATCHING_REUSE_RESULT
                  << "API: reusable result buffer\n"
#else
                  << "API: return by value\n"
#endif
                  << "Scenario: " << scenario << "\n"
                  << "Operations: " << n << "\n"
                  << "Throughput (operations/s): " << n/seconds << "\n"
                  << "Latency p50/p95/p99 (ns): " << percentile(latency,0.50) << " / "
                  << percentile(latency,0.95) << " / " << percentile(latency,0.99) << "\n"
                  << "Trades: " << throughput_totals.trades << "\n"
                  << "Matched volume: " << throughput_totals.filled << "\n"
                  << "Successful cancellations: " << throughput_totals.cancel_hits << "\n"
                  << "Market residual cancelled volume: " << throughput_totals.cancelled << "\n"
                  << "Active orders at end: " << throughput_book.active_count() << "\n"
                  << "Latency includes clock overhead; results are machine/workload-specific.\n";
    } catch(const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n'; return 1;
    }
}
