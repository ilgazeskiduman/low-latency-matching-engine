# Low-Latency C++20 Matching Engine & Market Replay

A single-instrument exchange matching-engine simulator designed to explore
the trade-off between execution performance and correctness. The project
includes a deliberately simpler V1 baseline, an optimized V2, a differential
test suite, reproducible benchmarks, deterministic event replay, and an
offline market analytics dashboard.

**Highlights:** 16.04 million operations/s (mixed workload), 25.73 million
operations/s (cancellation-heavy workload), 12/12 test groups, and
byte-identical V1/V2 journals on a one-million-event replay.
These are synthetic, in-process measurements, not live-exchange performance.

## Architecture

```mermaid
flowchart LR
    A["Order input / event tape"] --> B["Validation + side/type dispatch"]
    B --> C["Best opposite price level"]
    C --> D["Intrusive FIFO slot pool"]
    D --> E["Caller-owned trade result buffer"]
    C --> F["Rest remaining limit quantity"]
    F --> D
    G["Cancel by ID"] --> H["Flat hash index"]
    H <--> D
    E --> I["Replay journal"]
    D --> J["Sampled market metrics"]
    J --> K["Offline HTML dashboard"]
```

- Price-time priority: best price first, then FIFO within a price level.
- Limit/market orders, partial fills, market IOC residual cancellation, maker
  pricing, duplicate active-ID rejection, and cancellation by order ID.
- Single-owner-thread design; no locks in the matching path. Ordered maps
  retain support for arbitrary positive integer tick prices.
- Index-based intrusive FIFO links survive pool vector reallocations.
- Flat open-addressed ID index uses linear probing, a mixed 64-bit hash,
  backward-shift deletion, and growth at a maximum 75% load factor.
- Optional caller-owned result buffer reuses allocated trade storage.
- Deterministic tape replay checks acceptance, rejection, execution order,
  quantities, top of book, and the full final FIFO order book.

### Optimization experiment

| Component | V1 | V2 |
|---|---|---|
| FIFO order storage | Individually allocated list nodes | Recyclable contiguous slot pool |
| Active ID index | Node-based unordered map | Open-addressed flat hash table |
| Cancel | ID lookup and list erase | Direct slot unlink |
| Matching dispatch | Repeated runtime side/type branching | Compile-time specialization |
| Output ownership | Return a new result by value | Optional reusable caller-owned buffer |

A/B/C testing separates structural optimization from API-level buffer reuse.
V2 retains a return-by-value compatibility mode for an apples-to-apples
comparison with V1. Conditional branches necessary for correctness remain;
removing all branches is not an engineering objective.

## Performance

Five runs per implementation per scenario, rotating benchmark execution order.
All three builds use the same pre-generated synthetic seed-42 workload, GCC
14.2 MinGW on Windows, C++20, and `-O3 -DNDEBUG`. Values are medians of run-level
measurements, not pooled latency percentiles.

| Workload | Operations/run | V1 ops/s | V2 value ops/s | V2 reuse ops/s | V2 reuse vs V1 | Median p99 V1 → V2 reuse |
|---|---:|---:|---:|---:|---:|---:|
| Mixed | 1,000,000 | 8,463,087 | 11,377,004 | 16,035,072 | +89.47% | 500 → 300 ns |
| Wide prices | 500,000 | 6,518,114 | 9,686,769 | 12,000,077 | +84.10% | 500 → 300 ns |
| Cancellation-heavy | 500,000 | 16,799,720 | 22,096,713 | 25,727,443 | +53.14% | 300 → 200 ns |

The mixed workload illustrates a 34.43% median-throughput gain from V2
architecture with the compatible API, followed by a 40.94% gain relative
to V2 value when using the reusable-buffer API.

[All 45 Windows runs](evidence/windows_benchmark_runs.csv) ·
[Run-level medians](evidence/windows_benchmark_medians.csv) ·
[Evidence and methodology](evidence/README.md)

The hardware CPU model was not recorded in the submitted logs, so the exact
machine configuration is incomplete. The cancellation-heavy median p50 for V2
reuse was recorded as 0 ns due to timer resolution; this does not mean execution
takes zero time. Latencies include clock overhead. Throughput uses a separate
timed pass and counts submitted operations (including cancel attempts), not
executed trades. CSV input/output, networking, visualization, market-data
decoding, persistence and pre-trade risk checks are not included in this benchmark.
The generator is not a fitted model of real markets.

## Correctness

| Validation | Result |
|---|---|
| Functional and differential test suite | 12/12 groups passed |
| Randomized reference-model operations | 20,000 |
| 100,000-event replay (seed 42) | Identical journals |
| 1,000,000-event replay (seed 99) | Identical journals and sampled metrics |
| Final book invariant checks | Passed for both versions |

The million-event replay produced 697,420 trades, matched volume 9,080,978,
14,567 successful cancellations, zero rejections, and 73,765 active orders.
Exact journal comparison is stronger than aggregate agreement: each submission,
trade sequence, cancellation result, top-of-book state, and final FIFO sequence
is recorded. It is not formal verification of every possible input.

## Build and run

Requires a C++20 compiler. The matching engine and dashboard have no external
runtime dependencies. Python is optional for the benchmark comparison utility.

### Windows (PowerShell, GCC / MinGW)

Open the folder containing this README. Run each command separately.

```powershell
mkdir build -Force
g++ -std=c++20 -O3 "-Iinclude" src/order_book.cpp tests/order_book_tests.cpp -o build/order_book_tests.exe
.\build\order_book_tests.exe
g++ -std=c++20 -O3 "-Iinclude" src/order_book.cpp src/main.cpp -o build/matching_engine.exe
.\build\matching_engine.exe
```

Interactive example:

```text
limit 1 sell 100 10
limit 2 sell 100 5
market 3 buy 12
book
quit
```

Expect two trades: 10 units against order 1 and 2 units against order 2,
leaving 3 units on order 2.

Compile the three benchmark variants:

```powershell
g++ -std=c++20 -O3 -DNDEBUG "-Ibaseline/include" baseline/src/order_book.cpp benchmarks/order_book_benchmark.cpp -o build/order_book_benchmark_v1.exe
g++ -std=c++20 -O3 -DNDEBUG "-Iinclude" src/order_book.cpp benchmarks/order_book_benchmark.cpp -o build/order_book_benchmark_compat.exe
g++ -std=c++20 -O3 -DNDEBUG -DMATCHING_REUSE_RESULT "-Iinclude" src/order_book.cpp benchmarks/order_book_benchmark.cpp -o build/order_book_benchmark.exe
```

For five rotating-order trials per variant (no scripts or Python required),
paste the following block once into PowerShell:

```powershell
$targets = @("order_book_benchmark_v1", "order_book_benchmark_compat", "order_book_benchmark")
foreach ($scenario in @("mixed", "wide", "cancel-heavy")) {
    $n = if ($scenario -eq "mixed") { 1000000 } else { 500000 }
    & {
        for ($r = 0; $r -lt 5; $r++) {
            for ($i = 0; $i -lt 3; $i++) {
                $name = $targets[($r + $i) % 3]
                Write-Output "$scenario - Run $($r + 1) - $name"
                & ".\build\$name.exe" $n $scenario
                if ($LASTEXITCODE -ne 0) { throw "Benchmark failed: $name" }
            }
        }
    } | Tee-Object -FilePath "benchmark_$scenario.txt"
}
```

Alternatively use `build.ps1` and `compare.ps1` if your existing execution
policy permits scripts; do not weaken system policy to run this project.

### Linux

```bash
bash build.sh
./build/order_book_tests
python3 compare.py --scenario mixed --operations 1000000 --repeats 5
python3 compare.py --scenario wide --operations 500000 --repeats 5
python3 compare.py --scenario cancel-heavy --operations 500000 --repeats 5
```

### CMake (optional)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

CMake registers the functional/differential test executable and a cross-version
replay-equivalence test. The repository includes a GitHub Actions workflow for
Linux and Windows; its remote runs are pending publication.

## Market replay and dashboard

The replay lab separates the engine's timed hot path from observability.
It accepts a deterministic synthetic CSV tape, exports full journals, and
periodically samples book state.

Open [market_dashboard.html](replay-lab/market_dashboard.html) locally in a
browser (GitHub's code preview does not execute the HTML). It includes a built-in
100,000-event demonstration. You can load any metrics file produced by the
replay runner with **Open metrics CSV**.

Reproduce the one-million-event replay on Windows:

```powershell
g++ -std=c++20 -O3 "-Ibaseline/include" baseline/src/order_book.cpp replay-lab/market_replay.cpp -o build/replay_v1.exe
g++ -std=c++20 -O3 -DMATCHING_REUSE_RESULT "-Iinclude" src/order_book.cpp replay-lab/market_replay.cpp -o build/replay_v2.exe
.\build\replay_v2.exe generate replay_events_large.csv 1000000 99
.\build\replay_v1.exe replay replay_events_large.csv journal_large_v1.txt metrics_large_v1.csv 1000
.\build\replay_v2.exe replay replay_events_large.csv journal_large_v2.txt metrics_large_v2.csv 1000
fc.exe /b journal_large_v1.txt journal_large_v2.txt
fc.exe /b metrics_large_v1.csv metrics_large_v2.csv
Invoke-Item .\replay-lab\market_dashboard.html
```

Load `metrics_large_v2.csv` in the dashboard. A sample is collected every
1,000 events, so the graph has 1,000 event-indexed observations rather than
one million individual plotted orders. See the [replay lab documentation](replay-lab/README.md).

## Engineering trade-offs

- With P occupied price levels, resting an order requires O(log P) lookup,
  with average/amortized O(1) pool/index operations. Cancel is average O(1)
  for hash lookup and unlink, plus O(log P) when a price level becomes empty.
- Flat hashing can degrade under adversarial clustering; no hard worst-case
  O(1) guarantee. Dynamic pool/index growth can produce latency spikes.
- Storage is reused and retains peak capacity. The engine is not bounded
  allocation-free and does not guarantee hard real-time latency.
- Price- and quantity-tick arithmetic is integral. There is no multi-instrument
  matching, auction logic, self-trade prevention, persistence, live market
  connection, networking, production risk management, or transactional
  recovery after allocation failure.
- The application is an educational simulator. The ML research project is
  intentionally separate; this repository does not contain a trained model.

## Repository layout

```text
include/       Public V2 engine interface
src/           V2 engine and interactive CLI
baseline/      Preserved V1 engine
benchmarks/    Shared synthetic benchmark harness
tests/         Functional, differential and replay-equivalence tests
replay-lab/    Deterministic replay, example tape and offline dashboard
evidence/      Local benchmark runs, medians and validation notes
.github/       Continuous integration workflow
```

## Development disclosure

Initial design, code and documentation were developed with AI assistance.
The Windows results were reproduced and the dashboard was opened on the
project developer's own laptop; a separate Linux environment provided
additional testing. All results should be interpreted within their
documented experimental boundaries.
