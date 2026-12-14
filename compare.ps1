param(
    [ValidateRange(1000,5000000)][int]$Operations = 1000000,
    [ValidateRange(3,20)][int]$Repeats = 5,
    [ValidateSet("mixed","wide","cancel-heavy")][string]$Scenario = "mixed"
)
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
$targets = @("order_book_benchmark_v1","order_book_benchmark_compat","order_book_benchmark")
$names = @("V1","V2 value","V2 reuse")
$rows = @()
for ($run=0; $run -lt $Repeats; $run++) {
    for ($offset=0; $offset -lt 3; $offset++) {
        $i = ($run+$offset)%3
        $exe = Join-Path (Join-Path $PSScriptRoot "build") ($targets[$i] + ".exe")
        $lines = & $exe $Operations $Scenario
        if ($LASTEXITCODE -ne 0) { throw "Benchmark failed: $($names[$i])" }
        $throughput = ($lines | Select-String '^Throughput \(operations/s\): ([0-9.]+)$').Matches
        $latency = ($lines | Select-String '^Latency p50/p95/p99 \(ns\): ([0-9.]+) / ([0-9.]+) / ([0-9.]+)$').Matches
        $trades = ($lines | Select-String '^Trades: (\d+)$').Matches
        $volume = ($lines | Select-String '^Matched volume: (\d+)$').Matches
        $cancel = ($lines | Select-String '^Successful cancellations: (\d+)$').Matches
        $residual = ($lines | Select-String '^Market residual cancelled volume: (\d+)$').Matches
        $active = ($lines | Select-String '^Active orders at end: (\d+)$').Matches
        if (!$throughput -or !$latency -or !$trades -or !$volume -or !$cancel -or !$residual -or !$active) { throw "Unexpected benchmark output" }
        $row = [pscustomobject]@{
            Variant=$names[$i]; Run=($run+1); Scenario=$Scenario; Operations=$Operations
            Throughput=[double]$throughput[0].Groups[1].Value
            P50_ns=[double]$latency[0].Groups[1].Value
            P95_ns=[double]$latency[0].Groups[2].Value
            P99_ns=[double]$latency[0].Groups[3].Value
            Trades=[long]$trades[0].Groups[1].Value
            MatchedVolume=[long]$volume[0].Groups[1].Value
            Cancels=[long]$cancel[0].Groups[1].Value
            CancelledResidual=[long]$residual[0].Groups[1].Value
            Active=[long]$active[0].Groups[1].Value
        }
        $rows += $row
        $row | Format-Table -AutoSize
    }
}
foreach ($row in $rows) {
    foreach ($name in @("Trades","MatchedVolume","Cancels","CancelledResidual","Active")) {
        if ($row.$name -ne $rows[0].$name) { throw "Replay divergence in $name" }
    }
}
$rows | Export-Csv -NoTypeInformation "comparison_$Scenario.csv"
function Median($values) {
    $sorted = @($values | Sort-Object)
    $mid = [math]::Floor($sorted.Count / 2)
    if ($sorted.Count % 2) { return $sorted[$mid] }
    return ($sorted[$mid-1] + $sorted[$mid])/2
}
$summary = foreach ($name in $names) {
    $subset = @($rows | Where-Object Variant -eq $name)
    [pscustomobject]@{
        Variant=$name
        OpsPerSecond=[math]::Round((Median $subset.Throughput),2)
        P50_ns=(Median $subset.P50_ns)
        P95_ns=(Median $subset.P95_ns)
        P99_ns=(Median $subset.P99_ns)
    }
}
$summary | Format-Table -AutoSize
$summary | Export-Csv -NoTypeInformation "comparison_${Scenario}_medians.csv"
