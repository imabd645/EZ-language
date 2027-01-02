# EZ roadmap after 5.7.1

The execution engine for this plan is the bytecode VM. The milestones below
are proposed priorities. Each change needs its own evidence before release.

## VM performance and bytecode reliability

[EZ 5.7.1](release-notes-v5.7.1.md) includes the runtime changes below.
The [version comparison](../benchmarks/comparison-v5.7.1.md) measures their
combined effect. Candidates for 5.8.0 include profiling lock contention,
testing repeated array refills, reducing worker startup costs and expanding
bytecode compatibility checks.

### 1. Establish the baseline (complete)

The [5.7.0 results](../benchmarks/baseline-v5.7.0.md) cover source and saved
bytecode, with Python, Lua and JavaScript for context. The [runner](../benchmarks/README.md)
checks the answer for every launch. Use same-machine EZ comparisons to decide
whether a change helped.

### 2. Indexed reads (first changes complete)

The dictionary workload took 112.09 ms from source and 105.53 ms from saved
bytecode on the baseline machine. It had the highest median in both EZ columns.
Its loop performs `table[keysList[i % 1000]]`. The disassembly shows `MOD`
and two consecutive `INDEX_GET` instructions. Total time alone cannot tell
which operation dominates.

The [indexed read controls](../benchmarks/README.md#indexed-read-controls)
isolate array access and lookup with fixed short and long dictionary keys.
Two changes to [`BytecodeVM::doIndexGet`](../src/vm/BytecodeVMExecute.cpp)
passed regression tests and repeated measurements.

- Array reads check bounds and fetch the element under one shared lock. A
  concurrent resize can no longer turn an in-bounds read into a spurious nil.
- Dictionary reads reuse stored string data and keep the existing shared
  lock. Numeric and boolean keys retain their string conversions.

Before making further changes, profile dispatch, value copies and lock
contention separately. Keep the concurrent resize test and compare source
and saved bytecode on every change.

### 3. String handling and builtin calls (first changes complete)

The [string and array controls](../benchmarks/README.md#string-and-array-controls)
separate decimal conversion, array growth and joining existing strings.
`join()` reads each item under one lock and appends stored strings directly.
It releases the lock before formatting nested containers. Each VM now reuses
one empty argument buffer between builtin calls. Nested callbacks have their
own live arguments, and the buffer retains no values between calls.

### 4. Memory and call frames

The [runtime controls](../benchmarks/README.md#runtime-controls) exercise
collection, temporary strings, recursion, closures and method calls.

- **Cycle collection.** Release the collector's temporary references before
  counting survivors. The regression test keeps a reachable cycle alive
  while verifying that unreachable entries disappear in one collection.
- **Temporary strings.** The CLI main thread now uses a bounded pool of weak
  references. Workers continue to allocate strings independently. Recheck
  sharing on workloads with many repeated long strings.
- **Calls.** Synchronous frames take ownership of the prepared function and
  capture list. An async task prepares its frame in its own VM. Tests cover
  recursive closures, receiver capture, exceptions and worker isolation.

### 5. Method dispatch, shared arrays and bytecode

- **[Direct methods](../benchmarks/README.md#direct-method-dispatch).**
  The VM borrows the receiver during lookup. Direct and bound methods reserve
  one argument slot for `self`, leaving room for 254 explicit arguments.
  Tests exercise overrides, callable fields, defaults and caught errors.
- **[Shared arrays](../benchmarks/README.md#concurrent-array-access-on-mingw).**
  `pop` and `remove` return the element erased under the same lock. `insert`
  rechecks its position while holding the writer lock. MinGW arrays use an
  inline lock ready before the first worker can access the array.
- **[Array memory](../benchmarks/README.md#draining-arrays).** The last
  `pop` releases large backing buffers. Profile repeated refill costs and
  partial shrinkage before adjusting the threshold.
- **[Workers](../benchmarks/README.md#worker-startup-and-workload-size).**
  The four-worker benchmark showed a startup cost on small jobs. Investigate
  per-worker stack allocation while preserving VM ownership, stack safety
  and closure isolation.
- **[Bytecode](../benchmarks/README.md#array-literal-construction).**
  `MAKE_ARRAY` transfers elements straight from the operand stack. Future
  instruction changes should verify jump targets, stack effects, line
  mappings, EZC4 and EZC5 compatibility, and EZC6 round trips.

## 5.9.0 candidate work on predictable type checking

Start with cross-module signature tests, then improve inference and diagnostics
for generic bounds and nullable values. Design an opt-in strict mode around
examples that current projects can migrate incrementally. Check existing
scripts with default settings and with `--no-typecheck`.

## Later priorities for tooling and portability

1. Expose reusable source locations and diagnostics for editor integrations.
2. Test a formatter for stable output, preserved comments and unchanged behavior.
3. Build debugger stepping and profiler views on bytecode source mappings.
4. Repeat the correctness suite and benchmark baseline on Linux and macOS,
   with separate results for each machine and operating system.

## Workflow for each runtime fix

1. Reproduce the issue and record the failing case or the performance baseline.
2. Make one focused change with a regression test and commit it separately.
3. Build that commit with CMake in Release mode. Run the focused case and
   `scripts/run_tests.ps1 -IncludeHandwritten` against the resulting interpreter.
4. Rerun the benchmarks under comparable conditions. Save the raw samples
   and review timing, memory and correctness before moving to the next change.
