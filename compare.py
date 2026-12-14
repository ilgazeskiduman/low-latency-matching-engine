#!/usr/bin/env python3
"""Run the same pre-generated scenario through three builds in rotating order."""
import argparse
import csv
import pathlib
import re
import statistics
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent
NAMES = {
    "V1": "order_book_benchmark_v1",
    "V2 value": "order_book_benchmark_compat",
    "V2 reuse": "order_book_benchmark",
}

def run(variant, count, scenario):
    suffix = ".exe" if sys.platform == "win32" else ""
    exe = ROOT / "build" / (NAMES[variant] + suffix)
    output = subprocess.check_output([str(exe), str(count), scenario], text=True)
    def number(label):
        return float(re.search(r"^" + re.escape(label) + r": ([0-9.]+)$", output, re.M)[1])
    p50, p95, p99 = map(float, re.search(r"Latency p50/p95/p99 \(ns\): ([0-9.]+) / ([0-9.]+) / ([0-9.]+)",output).groups())
    return dict(Variant=variant, Scenario=scenario, Operations=count,
                Throughput=number("Throughput (operations/s)"), P50_ns=p50, P95_ns=p95, P99_ns=p99,
                Trades=int(number("Trades")), MatchedVolume=int(number("Matched volume")),
                Cancels=int(number("Successful cancellations")),
                CancelledResidual=int(number("Market residual cancelled volume")),
                Active=int(number("Active orders at end")))

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--operations",type=int,default=1000000)
    p.add_argument("--repeats",type=int,default=5)
    p.add_argument("--scenario",choices=["mixed","wide","cancel-heavy"],default="mixed")
    a=p.parse_args()
    if a.repeats<3: p.error("use at least three repeats")
    variants=list(NAMES)
    rows=[]
    for repeat in range(a.repeats):
        for i in range(3):
            v=variants[(i+repeat)%3]
            row=run(v,a.operations,a.scenario)
            row["Run"]=repeat+1
            rows.append(row)
            print(v,repeat+1,round(row["Throughput"]),row["P50_ns"],row["P95_ns"],row["P99_ns"],flush=True)
    for row in rows:
        for metric in ("Trades","MatchedVolume","Cancels","CancelledResidual","Active"):
            if row[metric]!=rows[0][metric]: raise RuntimeError(f"Replay divergence: {metric}")
    filename=ROOT / f"comparison_{a.scenario}.csv"
    with filename.open("w",newline="") as f:
        writer=csv.DictWriter(f,fieldnames=rows[0].keys());writer.writeheader();writer.writerows(rows)
    summary={}
    for v in variants:
        summary[v] = {k:statistics.median(r[k] for r in rows if r["Variant"]==v)
                      for k in ("Throughput","P50_ns","P95_ns","P99_ns")}
        print(v,summary[v],flush=True)
    for v in variants[1:]:
        print(v,"throughput change",round((summary[v]["Throughput"]/summary["V1"]["Throughput"]-1)*100,2),"%")
    print("Replay totals identical for all three variants; raw CSV:",filename)
if __name__=="__main__": main()
