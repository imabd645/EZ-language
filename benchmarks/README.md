# EZ VM benchmarks

See the [5.7.0 to 5.7.1 comparison](comparison-v5.7.1.md) for measurements
of both versions on the same workloads. The tables below compare individual
development builds to isolate the effects of specific changes.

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

### Results for string handling and builtin calls

The table compares `9630407` with `3069e97` on Windows 11 x64 using CMake
Release builds. The measurements include `ab556c3` (joining values) and
`3069e97` (reusing argument storage). Each cell is the median elapsed time
in milliseconds across nine interleaved runs after one warmup. Use the
command above with `--runs 9` to repeat the comparison.

| Workload | Source before | Source after | EZC before | EZC after |
| --- | ---: | ---: | ---: | ---: |
| Convert integers | 95.00 | 79.79 | 98.54 | 76.18 |
| Append integers | 129.92 | 124.27 | 138.82 | 121.62 |
| Append decimal strings | 177.48 | 164.30 | 192.81 | 162.66 |
| Join short strings | 205.40 | 127.74 | 212.02 | 143.29 |
| Join long strings | 287.58 | 171.05 | 299.47 | 190.15 |

The separate memory samples differed by less than 0.2 MiB for every control.
Reusing an argument buffer reduces repeated allocations, but the samples
show no clear reduction in peak process memory.

In the original `strings` workload, which converts, appends and joins 100,000
integers, median time fell from 111.1 to 89.1 ms for source and from 108.6 to
91.4 ms for EZC. The broader `arrays` workload includes a second loop that
sums all the elements. Its time fell 6.4% for source and rose 0.6% for EZC.

## Runtime controls

Save the baseline executable before rebuilding. Both interpreters must read
the same bytecode format. Run the controls from the repository root.

```powershell
python benchmarks/run.py --runtime --compare-ez build/ez-before-memory.exe --runs 7 --output build/benchmarks/runtime
```

| Case | Work per launch |
| --- | --- |
| cycles | Discard 50 batches of 2,000 self-referencing arrays. Collect after each batch and check that 100,000 cycles were broken. |
| transient | Create 150,000 distinct strings by joining a prefix and a number. Keep only the latest result. |
| recursion | Compute Fibonacci(28) recursively. |
| captured | Call a closure that adds a captured offset 300,000 times. |
| methods | Call a counter's addition method 500,000 times. |
| direct | Call an instance method that returns its argument 500,000 times. |
| bound | Save the same method once, then call it 500,000 times. |
| plain | Call a local reference to a plain identity function 500,000 times. |
| four | Pass four positional arguments to a method that returns the last one 500,000 times. |
| drain | Fill and drain 24 arrays of 25,000 integers. Retain all empty arrays and check the sum. |
| literals | Build 200,000 arrays of ten elements including four references to a shared array, four long strings and two integers. |

### Memory and collection results

On Windows 11 x64, the cycle test in `core_217_gc_cycle_purge.ez` exposed
80 expired entries that stayed in the tracking lists until a second collection.
After `db926ca`, one collection returned the list to its starting size and kept
the reachable cycle intact. The 100,000-cycle workload showed no consistent
change in elapsed time.

The following table isolates `6d41477` against `db926ca`. Each value is the
median sampled peak process memory in MiB from three source launches. To
repeat the size sweep, vary the loop limit in `transientStrings()` and the
numeric suffix of its expected result in `run.py` together.

| Distinct temporary strings | Before | After |
| ---: | ---: | ---: |
| 50,000 | 29.45 | 20.43 |
| 150,000 | 47.02 | 20.43 |
| 300,000 | 73.67 | 20.43 |

The main thread now caches at most 4,096 weak references. It compares the
full string before reusing an entry. Collisions can reduce sharing among
live strings. The limit applies only to the cache.

### Call frame results

The table compares `6d41477` with `04cd971` on Windows 11 x64 using CMake
Release builds. After one warmup pair, each workload ran nine times per
build. The two executables ran back-to-back with alternating order. Times
are medians in milliseconds and include process startup.

| Workload | Source before | Source after | EZC before | EZC after |
| --- | ---: | ---: | ---: | ---: |
| Recursion | 733.34 | 657.82 | 714.78 | 603.27 |
| Captured calls | 433.59 | 347.28 | 432.16 | 372.30 |
| Methods | 623.94 | 606.53 | 623.47 | 578.78 |

The optimized build finished first in 7 of 9 source runs and 8 of 9 EZC
runs for recursion. Captured calls improved in 9 of 9 and 7 of 9 runs,
respectively. Methods improved in only 5 of 9 and 6 of 9 runs. Those
results are inconclusive for method dispatch.

### Direct method dispatch

The next comparison isolates `9ce7f43` against `b04b6f1`. The VM borrows
the receiver from the stack during lookup and moves the selected callable
into its stack slot. It still performs visibility checks on lookup and
honors instance fields that shadow a method.

Each row gives median elapsed milliseconds over nine interleaved launches
per build on Windows 11 x64, with one warmup and a CMake Release build.

| Workload | Source before | Source after | EZC before | EZC after |
| --- | ---: | ---: | ---: | ---: |
| Direct method | 102.63 | 85.65 | 104.82 | 84.37 |
| Four arguments | 114.57 | 99.05 | 111.43 | 99.22 |
| Counter update | 125.67 | 107.65 | 126.04 | 116.81 |
| Saved bound method | 104.76 | 98.85 | 102.37 | 98.83 |
| Plain function | 80.37 | 81.25 | 79.48 | 76.67 |

The direct method workload took 17% less time from source and 20% less
from EZC. The four-argument case includes the cost of loading three extra
constants. The saved method and plain function serve as controls.

### Draining arrays

The `drain` workload compares `8784468` with `9ce7f43` on Windows 11 x64.
The program keeps the empty arrays alive. After five measured launches and
one warmup, median elapsed time fell from 380.57 to 299.27 ms for source and
from 385.19 to 288.34 ms for EZC. Across three separate source launches,
median sampled peak process memory fell from 36.20 to 21.83 MiB.

The final `pop()` releases the buffer when its capacity reaches at least 4,096
slots. Smaller arrays retain the buffer for reuse. A large array that is
repeatedly drained and refilled may need more allocations under this policy.

### Concurrent array access on MinGW

Four workers removing the first element of a newly created range exposed
two separate races. Reading and erasing needed a single writer lock.
The first acquisition of the lock also had to work when multiple workers
reached a new array together. The test checks the total and the final size.

After the read and erase operations were combined in `287a9af`, six of 48
stress runs still failed. Initializing the lock eagerly fixed those failures
in the next 200 runs. The final MinGW implementation in `62d4357` uses an
inline Windows slim reader-writer lock. It passed 100 source and 100 EZC
runs. Other toolchains keep the standard C++ shared mutex.

With five timed launches per build, the cycle workload took 142.51 ms
from source and 141.43 ms from EZC with the inline lock. The earlier
explicitly initialized winpthreads lock in `e554041` took 395.37 and
359.91 ms respectively. These timings include allocation and teardown.

### Worker startup and workload size

These measurements use `62d4357` and the `serial` and `workers` cases in
`workloads.ez` on Windows 11 x64 with eight logical CPUs. Each case sums
the integers from 1 to N four times. The table gives median milliseconds
over seven source launches after one warmup, plus peak MiB sampled in a
separate launch. Each worker runs its own VM.

| N per sum | Serial ms | Four workers ms | Serial MiB | Four workers MiB |
| ---: | ---: | ---: | ---: | ---: |
| 25,000 | 38.40 | 43.52 | 20.41 | 44.57 |
| 250,000 | 56.35 | 49.83 | 20.39 | 44.59 |
| 2,500,000 | 279.24 | 138.40 | 20.39 | 44.58 |

The smallest workload took longer with workers. At the largest size,
four workers took about half the time and used about 24 MiB more memory.

### Array literal construction

The `literals` control compares `9cfc84e` against `62d4357` with one warmup
and seven timed launches per build. On Windows 11 x64 the median fell from
189.94 to 152.20 ms for source and from 186.63 to 148.49 ms for EZC.
`MAKE_ARRAY` now moves the consumed operands into the tracked array. The
instruction encoding and the order of expression evaluation are unchanged.

### Combined results for methods and arrays

The following measurements compare the starting build at `7d249d7` with
`21b95b1` after all method and array changes. Each case had one warmup and
five timed launches per build. Memory columns show one separate source run
per build on this Windows 11 x64 machine. These combined results include
the change in lock implementation as well as the individual optimizations.

| Workload | Source ms before | Source ms after | EZC ms before | EZC ms after | Source MiB before | Source MiB after |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Direct method | 107.30 | 84.00 | 104.31 | 90.77 | 20.62 | 20.66 |
| Array literals | 459.94 | 151.15 | 452.11 | 140.40 | 82.46 | 20.89 |
| Drain arrays | 377.65 | 229.84 | 370.44 | 236.83 | 36.33 | 21.99 |
| Collect cycles | 267.08 | 127.20 | 268.80 | 127.62 | 52.10 | 21.02 |

The final insertion fix also passed a separate single-thread check. In
13 alternating pairs of runs, 500,000 insertions and removals at index one
took a median 204.55 ms before and 203.13 ms after the fix. The difference
was smaller than the variation between runs.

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
