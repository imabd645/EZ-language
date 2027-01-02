# EZ VM benchmarks

Run from the repository root using Python 3.9+ and an existing EZ build.

```powershell
python benchmarks/run.py --runs 7 --warmups 1
```

The runner uses `build/ez.exe` on Windows and `build/ez` elsewhere. Use
`--ez PATH` to select another build. It compiles a temporary copy of the
workload to EZC once, outside the timed runs. Both EZ columns use the same VM.

- The Python column uses the interpreter running the driver.
- Use standard Lua 5.4+ via `--lua PATH`. Discovery checks
  `build/bench-tools/mingw64/bin/lua.exe`, then `lua` and `lua5.4` on PATH.
- The JavaScript column uses `node --jitless` on PATH. Use a recent Node
  release with worker threads.
- Missing Lua or Node executables are reported and skipped. Install the
  optional Python package `psutil` for process memory measurements.

Results go to `build/benchmarks/results.md` and `results.json`. For comparisons,
use separate output directories such as `--output build/before` and
`--output build/after`. JSON includes every timed sample. To check correctness
quickly, use `--runs 1 --warmups 0`.

## Workloads

| Case | Work per launch |
| --- | --- |
| startup | Load the workload program, select a case and print zero. |
| arithmetic | Sum integers from 1 through 1,000,000. |
| recursion | Compute Fibonacci(26) recursively without memoization. |
| arrays | Append 100,000 integers and sum them by index. |
| dictionaries | Insert 1,000 string keys and read them cyclically 200,000 times. |
| strings | Convert 100,000 integers to decimal, join with commas and measure length. |
| methods | Call a counter's addition method 100,000 times. |
| serial | Sum 1 through 250,000 four times in sequence. |
| workers | Run the same four sums in separate threads and collect the results. |

## Indexed read controls

Save the baseline executable alongside the new one before rebuilding. For
example, with two compatible EZ builds sharing the same bytecode format, run

```powershell
python benchmarks/run.py --index-reads 500000 --compare-ez build/ez-before-index.exe --output build/benchmarks/index
```

Each loop adds 7 from a local variable, an array, a short dictionary key or
a long dictionary key. The runner interleaves both executables and checks the
sum against seven times the iteration count. Both use the same saved bytecode.
Omit `--compare-ez` for a single build. Repeat with different iteration counts
to distinguish launch overhead from the cost of each read.

### Results after the 5.7.0 release

The table compares the original 5.7.0 executable with commit `5ae5fbf` on
Windows 11 x64. Both were CMake Release builds. To reproduce the comparison,
use the command above with `--index-reads 1000000 --runs 9`. Times are medians
in milliseconds for a fresh process, including startup, after one warmup.

| One million iterations | Source before | Source after | EZC before | EZC after |
| --- | ---: | ---: | ---: | ---: |
| Local variable | 53.59 | 50.66 | 52.50 | 50.51 |
| Array element | 241.38 | 171.66 | 247.36 | 163.59 |
| Short dictionary key | 182.09 | 171.59 | 181.97 | 171.23 |
| Long dictionary key | 238.31 | 189.74 | 230.86 | 182.45 |

Array reads took 29% less time from source and 34% less from EZC. Long-key
reads took 20% and 21% less. The short-key differences were close to the
variation in the local control. Sampled process memory stayed within 0.1 MiB
of the original build in each case.

The broader workloads include setup and other operations. Across nine
interleaved measurements of each build, the array workload took 8% less time
from source and 12% less from EZC. The dictionary workload took 16% less in
both modes. It reads an array of short keys on each iteration, so both
operations contribute to its timing.

## String and array controls

Save the original executable before rebuilding, then run

```powershell
python benchmarks/run.py --strings --compare-ez build/ez-before-strings.exe --runs 7 --output build/benchmarks/strings
```

`convert` converts 300,000 integers to decimal. `append` pushes 300,000
integers into an empty array. `parts` combines conversion and append.
`join_short` and `join_long` each join the same 10,000 strings 100 times,
with a comma delimiter and a length check on every result. The strings
contain 5 and 20 ASCII characters respectively. Both builds must read the
same bytecode format. Omit `--compare-ez` to run a single build.

## Reading the results

Each round shuffles runtime and workload pairs with a reproducible seed.
Each launch must finish within 30 seconds, exit successfully and print the
expected checksum. A warmup primes filesystem caches. Every measured process
starts fresh. Median time includes startup, workload loading, execution, output
and shutdown. The startup row provides context and stays in the other timings.
Use larger workloads or profiling to investigate small differences.

Compare workers with serial within the same runtime. The worker case includes
thread startup. EZ uses `spawn` and `awaitAll`, Python uses `threading.Thread`,
and Node uses worker threads. Standard Lua has no equivalent thread API.
The default CPython build serializes Python execution under its global
interpreter lock. Scheduling, worker setup and runtime differences all affect
the result.

Memory comes from one extra process per case, sampled approximately every
millisecond. The runner reads the peak working set on Windows and resident
size elsewhere. Measurements include the interpreter and all its threads.
Short-lived peaks can be missed. A dash means no measurement was available.

See the [5.7.0 baseline](baseline-v5.7.0.md) and the [VM roadmap](../docs/roadmap.md).
