#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
CXX="${CXX:-g++}"
flags=(-std=c++20 -O3 -DNDEBUG -Wall -Wextra -Wpedantic -Iinclude)
"$CXX" "${flags[@]}" src/order_book.cpp src/main.cpp -o build/matching_engine
"$CXX" "${flags[@]}" src/order_book.cpp tests/order_book_tests.cpp -o build/order_book_tests
"$CXX" "${flags[@]}" -DMATCHING_REUSE_RESULT src/order_book.cpp benchmarks/order_book_benchmark.cpp -o build/order_book_benchmark
"$CXX" "${flags[@]}" src/order_book.cpp benchmarks/order_book_benchmark.cpp -o build/order_book_benchmark_compat
"$CXX" -std=c++20 -O3 -DNDEBUG -Wall -Wextra -Wpedantic -Ibaseline/include baseline/src/order_book.cpp benchmarks/order_book_benchmark.cpp -o build/order_book_benchmark_v1
"$CXX" "${flags[@]}" -DMATCHING_REUSE_RESULT src/order_book.cpp replay-lab/market_replay.cpp -o build/replay_v2
"$CXX" -std=c++20 -O3 -DNDEBUG -Wall -Wextra -Wpedantic -Ibaseline/include baseline/src/order_book.cpp replay-lab/market_replay.cpp -o build/replay_v1
echo "Built all seven targets. Run: ./build/order_book_tests"
