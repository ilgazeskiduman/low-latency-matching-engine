// Deterministic event replay for the C++20 matching engine.
// CSV input is synthetic or user-supplied; no networking or live trading.
#include "order_book.hpp"
#include <array>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <optional>

using namespace matching;
using U64 = std::uint64_t;
const std::string header = "seq,action,id,side,price,quantity";

template<class T> T integer(std::string_view s) {
    T value{}; auto [end, ec] = std::from_chars(s.data(),s.data()+s.size(),value);
    if (ec != std::errc{} || end != s.data()+s.size()) throw std::runtime_error("invalid integer: "+std::string(s));
    return value;
}
std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> fields; std::stringstream ss(line); std::string f;
    while(std::getline(ss,f,',')) fields.push_back(f);
    if (!line.empty() && line.back()==',') fields.emplace_back();
    return fields;
}
void strip_cr(std::string& s) { if(!s.empty() && s.back()=='\r') s.pop_back(); }
std::string price(std::optional<Price> p) {return p ? std::to_string(*p):"";}
void generate(const char* output,U64 count,U64 seed) {
    if (count<1 || count>5000000) throw std::runtime_error("event count must be 1..5000000");
    std::ofstream out(output); if(!out) throw std::runtime_error("cannot write event tape");
    std::mt19937_64 rng(seed);
    out<<header<<'\n';
    for(U64 i=1;i<=count;++i) {
        if(i>1 && rng()%5==0) {
            const auto id=1+rng()%(i-1);
            out<<i<<",CANCEL,"<<id<<",-,0,0\n";
        } else {
            const auto side=rng()%2?"BUY":"SELL";
            const auto qty=1+rng()%50;
            const bool market=rng()%10==0;
            const auto px=market?0:95+rng()%11;
            out<<i<<','<<(market?"MARKET":"LIMIT")<<','<<i<<','<<side<<','<<px<<','<<qty<<'\n';
        }
    }
    if(!out) throw std::runtime_error("event tape write failed");
    std::cout<<"Generated "<<count<<" synthetic events (seed "<<seed<<")\n";
}

void replay(const char* input,const char* journal_path,const char* metrics_path,U64 step) {
    if(!step) throw std::runtime_error("sample interval must be positive");
    std::ifstream in(input); if(!in) throw std::runtime_error("cannot read event tape");
    std::string line; if(!std::getline(in,line)) throw std::runtime_error("empty event tape");
    strip_cr(line); if(line!=header) throw std::runtime_error("unexpected CSV header");
    std::ofstream journal(journal_path),metrics(metrics_path);
    if(!journal || !metrics) throw std::runtime_error("cannot write replay output");
    journal<<"REPLAY_V1\n";
    metrics<<"event,best_bid,best_ask,spread,active_orders,trades,volume,cancel_hits,rejections\n";
    OrderBook book;
    Result buffer;
    U64 n=0,trades=0,volume=0,cancel_hits=0,rejections=0;
    auto sample=[&] {
        const auto b=book.best_bid(),a=book.best_ask();
        metrics<<n<<','<<price(b)<<','<<price(a)<<',';
        if(b && a) metrics<<(*a-*b);
        metrics<<','<<book.active_count()<<','<<trades<<','<<volume<<','<<cancel_hits<<','<<rejections<<'\n';
    };
    while(std::getline(in,line)) {
        strip_cr(line); if(line.empty()) throw std::runtime_error("blank event row");
        if(n>=5000000) throw std::runtime_error("event tape exceeds 5000000 rows");
        try {
            auto f=split(line);
            if(f.size()!=6) throw std::runtime_error("expected six CSV fields");
            const auto seq=integer<U64>(f[0]); if(seq!=n+1) throw std::runtime_error("sequence is not contiguous");
            const auto id=integer<OrderId>(f[2]);
            const auto px=integer<Price>(f[4]); const auto qty=integer<Quantity>(f[5]);
            if(f[1]=="CANCEL") {
                if(f[3]!="-" || px!=0 || qty!=0) throw std::runtime_error("invalid CANCEL fields");
                const bool hit=book.cancel(id); cancel_hits+=hit;
                journal<<"C,"<<seq<<','<<id<<','<<hit;
            } else {
                if(f[1]!="LIMIT" && f[1]!="MARKET") throw std::runtime_error("invalid action");
                if(f[3]!="BUY" && f[3]!="SELL") throw std::runtime_error("invalid side");
                Order order{id,f[3]=="BUY"?Side::Buy:Side::Sell,f[1]=="LIMIT"?Type::Limit:Type::Market,px,qty};
#ifdef MATCHING_REUSE_RESULT
                book.submit_into(order,buffer); const auto& r=buffer;
#else
                const auto r=book.submit(order);
#endif
                if(r.status==Status::Rejected) ++rejections;
                trades+=r.trades.size(); 
                if(r.filled<0 || U64(r.filled)>UINT64_MAX-volume) throw std::runtime_error("volume overflow");
                volume+=U64(r.filled);
                journal<<"S,"<<seq<<','<<id<<','<<static_cast<int>(r.status)<<','<<to_string(r.reason)<<','<<r.filled<<','<<r.resting<<','<<r.unfilled_cancelled<<','<<r.trades.size();
                for(const auto& t:r.trades) journal<<','<<t.maker<<':'<<t.taker<<':'<<t.price<<':'<<t.quantity;
            }
            journal<<",BOOK,"<<price(book.best_bid())<<','<<price(book.best_ask())<<','<<book.active_count()<<'\n';
            ++n;
            if(n%step==0) sample();
        } catch(const std::exception& e) { throw std::runtime_error("row "+std::to_string(n+2)+": "+e.what()); }
    }
    if(!in.eof()) throw std::runtime_error("event tape read failed");
    if(n==0) throw std::runtime_error("no event rows");
    if(n%step) sample();
    if(!book.check_invariants()) throw std::runtime_error("final book invariant failure");
    for(auto side:{Side::Buy,Side::Sell}) {
        for(const auto& level:book.snapshot(side)) {
            journal<<"LEVEL,"<<(side==Side::Buy?"B":"S")<<','<<level.price;
            for(const auto& order:level.orders) journal<<','<<order.id<<':'<<order.remaining;
            journal<<'\n';
        }
    }
    journal<<"TOTAL,"<<n<<','<<trades<<','<<volume<<','<<cancel_hits<<','<<rejections<<','<<book.active_count()<<'\n';
    journal.flush(); metrics.flush();
    if(!journal || !metrics) throw std::runtime_error("replay output write failed");
    std::cout<<"Replayed "<<n<<" events; trades="<<trades<<"; volume="<<volume<<"; cancellations="<<cancel_hits<<"; rejections="<<rejections<<"; active="<<book.active_count()<<"\n";
    std::cout<<"Final book invariants passed. Compare journals byte-for-byte.\n";
}
int main(int argc,char** argv) {
    try {
        if(argc==5 && std::string_view(argv[1])=="generate") generate(argv[2],integer<U64>(argv[3]),integer<U64>(argv[4]));
        else if(argc==6 && std::string_view(argv[1])=="replay") replay(argv[2],argv[3],argv[4],integer<U64>(argv[5]));
        else throw std::runtime_error("Usage: replay generate events.csv count seed | replay replay events.csv journal.txt metrics.csv interval");
        return 0;
    } catch(const std::exception& e) { std::cerr<<"ERROR: "<<e.what()<<'\n'; return 1; }
}
