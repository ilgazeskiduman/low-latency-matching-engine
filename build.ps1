param([switch]$DebugBuild)
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
if (-not (Get-Command g++ -ErrorAction SilentlyContinue)) {
    throw "g++ is not on PATH. Open the same terminal you use for your C++ coursework."
}
New-Item -ItemType Directory -Force build | Out-Null
$flags = @("-std=c++20", "-Wall", "-Wextra", "-Wpedantic", "-Iinclude")
if ($DebugBuild) { $flags += @("-g", "-O0") } else { $flags += @("-O3", "-DNDEBUG") }
function Compile([string]$source, [string]$target) {
    & g++ @flags src/order_book.cpp $source -o $target
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $source" }
}
Compile "src/main.cpp" "build/matching_engine.exe"
Compile "tests/order_book_tests.cpp" "build/order_book_tests.exe"
& g++ @flags -DMATCHING_REUSE_RESULT src/order_book.cpp benchmarks/order_book_benchmark.cpp -o build/order_book_benchmark.exe
if ($LASTEXITCODE -ne 0) { throw "Benchmark compilation failed" }
& g++ @flags src/order_book.cpp benchmarks/order_book_benchmark.cpp -o build/order_book_benchmark_compat.exe
if ($LASTEXITCODE -ne 0) { throw "Compatibility benchmark compilation failed" }
$baselineFlags = @($flags | Where-Object { $_ -ne "-Iinclude" })
& g++ @baselineFlags -Ibaseline/include baseline/src/order_book.cpp benchmarks/order_book_benchmark.cpp -o build/order_book_benchmark_v1.exe
if ($LASTEXITCODE -ne 0) { throw "Baseline benchmark compilation failed" }
& g++ @flags -DMATCHING_REUSE_RESULT src/order_book.cpp replay-lab/market_replay.cpp -o build/replay_v2.exe
if ($LASTEXITCODE -ne 0) { throw "V2 replay compilation failed" }
& g++ @baselineFlags -Ibaseline/include baseline/src/order_book.cpp replay-lab/market_replay.cpp -o build/replay_v1.exe
if ($LASTEXITCODE -ne 0) { throw "V1 replay compilation failed" }
Write-Host "Built 7 executables. Run: .\build\order_book_tests.exe"
