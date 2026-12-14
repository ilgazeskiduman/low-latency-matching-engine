# Evidence provenance

## Windows laptop — 14 December 2026

- GCC / MinGW 14.2, C++20, -O3 -DNDEBUG; exact CPU model, OS build and
  power/thermal settings were not captured in the provided logs.
- windows_benchmark_runs.csv: transcribed from the developer's terminal
  output. Mixed: all 15 throughput/latency records provided in a compact
  excerpt. Wide and cancellation-heavy: all 30 records extracted from full
  command output. All run identifiers are unique.
- windows_benchmark_medians.csv: ordinary median across the five observations
  for each scenario/implementation, computed independently for throughput
  and run-level p50/p95/p99. These are not pooled percentiles.
- Mixed aggregate fields were not present in every submitted excerpt, so
  complete per-run mixed aggregate verification is not claimed in this
  evidence file. All submitted complete mixed records agreed.
- All 15 wide runs agree on 337021 trades, 4387811 volume, 9580 successful
  cancellations, 30 cancelled residual quantity and 46240 active orders.
- All 15 cancellation-heavy runs agree on 172972 trades, 2253816 volume,
  15919 successful cancellations, 165 cancelled residual quantity and
  7770 active orders.
- Median p50 of 0 ns in cancellation-heavy V2 reuse is an observed timing
  artefact. No claim of zero latency.
- Replay: user terminal evidence for 100000 and 1000000 synthetic events.
  Both versions completed with invariant checks. The 100000 journal
  comparison and the million-event journal and metric comparisons reported
  no differences. The dashboard was opened with 1000 sampled observations
  and the final million-event values.
- 12/12 test groups were reported by the user's terminal.

## Linux development environment

The linux_comparison_*.csv files preserve the previously recorded separate
Linux measurements. They are not laptop results and are not mixed with the
Windows statistics. See the validation notes at the repository root.

## Raw audit scope

Windows data was supplied through terminal output/screenshots rather than
an independent profiling service. Only the documented synthetic workloads
and replay seeds are covered. No real trading, predictive edge, deployment
performance, or production exchange readiness is claimed.

The file linux_replay_1m_metrics.csv was generated in the consolidated
release validation run with seed 99 and a sample interval of 1000 events;
it can be opened in the dashboard as a larger reproducible example.
