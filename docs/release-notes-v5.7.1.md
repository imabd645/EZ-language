# EZ 5.7.1

[Changes since 5.7.0](https://github.com/imabd645/EZ-language/compare/v5.7.0...v5.7.1) | [Commit history](https://github.com/imabd645/EZ-language/blob/v5.7.1/docs/changes-from-v5.7.0.md) | [Benchmark results](https://github.com/imabd645/EZ-language/blob/v5.7.1/benchmarks/comparison-v5.7.1.md)

EZ 5.7.1 fixes races in shared arrays and reduces the time and memory used
by common VM operations. Programs that build many small arrays, join strings
or create large numbers of temporary strings saw the largest improvements
in our Windows benchmarks.

## Upgrading from 5.7.0

- **Existing bytecode works.** Both versions use EZC6. You can run existing
  5.7.0 bytecode without recompiling it. Rebuild standalone executables to
  include the updated interpreter.
- **Check exact version pins.** A requirement of `#ez-version =5.7.0`
  excludes this patch. Use `#ez-version ~5.7` to allow patches in the 5.7
  series. An existing `^5.7` requirement also accepts 5.7.1.
- **Check unusually large method calls.** Direct and saved instance methods
  accept up to 254 explicit arguments because `self` occupies one slot.
  Passing 255 now raises a catchable error. For larger inputs, consider
  passing an array.

After upgrading, check that `ez --version` prints `EZ 5.7.1`.

## Shared arrays

An indexed read now checks bounds and fetches its element under one lock.
Previously a resize between those steps could produce an unexpected `nil`.
Concurrent `pop()` and `remove()` calls now return the exact element each
call removed. If the array shrinks before `insert()` can use a position,
the call reports an invalid index instead of silently dropping the value.
The Windows MinGW build also fixes a race on the first use of a shared array.

Multiple calls can still interleave. If two workers must check the length
and then remove an element as one operation, both should use the same
[mutex](https://github.com/imabd645/EZ-language/blob/v5.7.1/docs/user/06_Concurrency_and_Async.md).

## Memory and performance

The VM copies fewer values during calls, dictionary lookups and string
joins. Array literals move directly from the stack into their final
storage. The last `pop()` frees large buffers, which can require a fresh
allocation if the array fills up again. The main thread limits the string
cache to 4,096 weak references, and cycle collection clears expired
tracking entries in the same pass.

| Source workload | 5.7.0 | 5.7.1 | Less elapsed time |
| --- | ---: | ---: | ---: |
| Build 200,000 ten-element arrays | 453.70 ms | 139.41 ms | 69% |
| Join 10,000 short strings 100 times | 184.69 ms | 57.97 ms | 69% |
| Read one million array elements | 227.33 ms | 104.59 ms | 54% |
| Call a simple instance method 500,000 times | 111.68 ms | 85.14 ms | 24% |

These are medians of five timed launches after one warmup on one Windows 11
x64 machine. Timings include startup and shutdown. In a separate launch,
peak working set for the array literal workload fell from 82.36 MiB to
20.89 MiB. Results vary by program and platform.

## Local verification

The Windows Release build passed all 59 CTest cases. The PowerShell runner
passed 495 tests with zero failures and skipped two tests that use external
HTTP and the system clipboard. The bytecode verifier passed the EZC6 round
trip, EZC4 and EZC5 compatibility checks and six malformed-input checks.
Both versions produced the expected results for all 20 comparison workloads
from source and saved bytecode.
