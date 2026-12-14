#include "order_book.hpp"

#include <iostream>
#include <sstream>
#include <string>

using namespace matching;

namespace {
void print_book(const OrderBook& book) {
    for (Side side : {Side::Sell, Side::Buy}) {
        std::cout << (side == Side::Sell ? "ASKS (lowest first)" : "BIDS (highest first)") << '\n';
        for (const auto& level : book.snapshot(side)) {
            std::cout << "  " << level.price << ":";
            for (const auto& order : level.orders)
                std::cout << " #" << order.id << "(" << order.remaining << ")";
            std::cout << '\n';
        }
    }
}

void print_result(const Result& r) {
    if (r.status == Status::Rejected) {
        std::cout << "REJECTED: " << to_string(r.reason) << '\n';
        return;
    }
    for (const auto& t : r.trades)
        std::cout << "TRADE maker=" << t.maker << " taker=" << t.taker
                  << " price=" << t.price << " qty=" << t.quantity << '\n';
    std::cout << "FILLED=" << r.filled << " RESTING=" << r.resting
              << " CANCELLED=" << r.unfilled_cancelled << '\n';
}

void help() {
    std::cout << "limit <id> <buy|sell> <price_ticks> <qty>\n"
              << "market <id> <buy|sell> <qty>\n"
              << "cancel <id>\nbook\nhelp\nquit\n";
}
bool parse_id(const std::string& s, OrderId& id) {
    if (s.empty() || s.find_first_not_of("0123456789") != std::string::npos)
        return false;
    try { id = std::stoull(s); return id != 0; }
    catch (...) { return false; }
}
} // namespace

int main() {
    OrderBook book;
    Result reusable;
    std::cout << "Matching engine | single instrument | simulation only\n";
    help();
    std::string line;
    while (std::cout << "> " && std::getline(std::cin, line)) {
        std::istringstream input(line);
        std::string command, extra;
        if (!(input >> command)) continue;
        if (command == "quit") break;
        if (command == "help") { help(); continue; }
        if (command == "book") { print_book(book); continue; }
        if (command == "cancel") {
            std::string id_text;
            OrderId id{};
            if (!(input >> id_text) || !parse_id(id_text, id) || input >> extra) {
                std::cout << "Invalid cancel command\n"; continue;
            }
            std::cout << (book.cancel(id) ? "CANCELLED" : "NOT FOUND") << '\n';
            continue;
        }
        if (command == "limit" || command == "market") {
            Order order;
            std::string id_text, side;
            order.type = command == "limit" ? Type::Limit : Type::Market;
            if (!(input >> id_text >> side) || !parse_id(id_text, order.id) ||
                (side != "buy" && side != "sell")) {
                std::cout << "Invalid order ID or side\n"; continue;
            }
            order.side = side == "buy" ? Side::Buy : Side::Sell;
            if (order.type == Type::Limit && !(input >> order.price)) {
                std::cout << "Invalid price\n"; continue;
            }
            if (!(input >> order.quantity) || input >> extra) {
                std::cout << "Invalid quantity or extra input\n"; continue;
            }
            book.submit_into(order, reusable);
            print_result(reusable);
            continue;
        }
        std::cout << "Unknown command: type help\n";
    }
}
