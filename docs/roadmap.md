# EZ roadmap after 5.7.0

The execution engine for this plan is the bytecode VM. The milestones below
are proposed priorities. Each change needs its own evidence before release.

## 5.8.0 candidate work on VM performance and bytecode reliability

### 1. Establish the baseline (complete)

The [5.7.0 results](../benchmarks/baseline-v5.7.0.md) cover source and saved
bytecode, with Python, Lua and JavaScript for context. The [runner](../benchmarks/README.md)
checks the answer for every launch. Use same-machine EZ comparisons to decide
whether a change helped.

### 2. Profile indexed reads first

The dictionary workload took 112.09 ms from source and 105.53 ms from saved
bytecode on the baseline machine. It had the highest median in both EZ columns.
Its loop performs `table[keysList[i % 1000]]`. The disassembly shows `MOD`
and two consecutive `INDEX_GET` instructions. Total time alone cannot tell
which operation dominates.

1. Add control cases for array reads alone and repeated reads of a fixed
   dictionary key. Vary iteration counts to separate setup from loop cost.
2. Profile [`BytecodeVM::doIndexGet`](../src/vm/BytecodeVMExecute.cpp).
   Measure dispatch, value copies, key conversion and dictionary locking.
3. Change one measured bottleneck. Check missing keys, numeric and boolean
   keys, invalid indices, bounds errors and shared dictionary access. Preserve
   error types, source locations and thread safety.
4. Retain the change only if repeated runs show a gain beyond run-to-run
   variation without a material regression elsewhere.

### 3. Follow the next measured cost

- **Strings and arrays.** Separate decimal conversion, append and join costs.
  Measure allocations and peak memory. Check Unicode, empty inputs, aliases
  and garbage collection before changing storage.
- **Calls and methods.** Measure frame setup and lookup in recursion and
  method calls. Check closures, default arguments, overrides and exceptions.
  Keep mutable caches local to each VM.
- **Workers.** Compare serial work with four workers at several input sizes.
  Measure startup and memory per worker. Preserve VM thread ownership and
  close captured upvalues before spawning.
- **Bytecode.** Use instruction counts to choose any simplification. Verify
  jump targets, stack effects, line mappings and source/EZC equivalence.
  Retain EZC4 and EZC5 read coverage alongside EZC6 round trips.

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
