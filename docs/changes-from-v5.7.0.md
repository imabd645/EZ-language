# Changes from EZ 5.7.0 to 5.7.1

[Release notes and upgrade advice](release-notes-v5.7.1.md) | [Benchmark comparison](../benchmarks/comparison-v5.7.1.md) | [Changelog](../CHANGELOG.md)

The 22 development commits between `v5.7.0` (`467dc4d`) and `103515f`
changed 34 files. They cover eight runtime source files, 14 handwritten
tests, ten benchmark files, the README and the roadmap. The release
preparation changes are listed separately below.

## Development history

The entries follow `git log --reverse v5.7.0..103515f`. The MinGW lock
went through two implementations. The final build uses the Windows slim
reader/writer lock.

| Commit | Change |
| --- | --- |
| [`a1fe354`](https://github.com/imabd645/EZ-language/commit/a1fe354fdd66a07293749e3913dcfef4c02e8c8a) | Established the 5.7.0 baseline and added a runner that checks results for each timed launch. |
| [`e6c3528`](https://github.com/imabd645/EZ-language/commit/e6c35284f3a6b6b641a923a719d39aa12299ce56) | Checked array bounds and read the element under one shared lock. |
| [`7133b19`](https://github.com/imabd645/EZ-language/commit/7133b1918d3719478803768412f5f16e62c815ba) | Added a regression test that reads an array while a worker repeatedly fills and empties it. |
| [`5ae5fbf`](https://github.com/imabd645/EZ-language/commit/5ae5fbf67fc3416de3a5b4ab370ea7a6906e3f13) | Reused stored strings for dictionary keys while preserving conversions for other key types. |
| [`9630407`](https://github.com/imabd645/EZ-language/commit/963040735f14892187eab046f2937b4a06c2be7b) | Recorded measurements for array reads, short and long dictionary keys and a local variable control. |
| [`ab556c3`](https://github.com/imabd645/EZ-language/commit/ab556c36ab4cfb19dc69265f78c7fd06edf87253) | Reduced locking and temporary strings in `join()`. Formatting a nested value releases the outer array lock first. |
| [`3069e97`](https://github.com/imabd645/EZ-language/commit/3069e97815bcb6071649157ea43453abbb17b375) | Reused builtin argument storage within a VM and kept nested callback arguments separate. |
| [`879e59b`](https://github.com/imabd645/EZ-language/commit/879e59b882246364f2822b280d3de4af1d1d9a33) | Measured integer conversion, appends and joins separately to identify where the time changed. |
| [`db926ca`](https://github.com/imabd645/EZ-language/commit/db926ca513d30785448bfcdbe27110efe573f35d) | Dropped temporary collector references before counting survivors so expired entries disappear in one pass. |
| [`6d41477`](https://github.com/imabd645/EZ-language/commit/6d4147777714b4ee16215b64b74444dd7c041185) | Limited the main thread’s string cache to 4,096 weak references and removed retained string keys. Workers still allocate independently. |
| [`04cd971`](https://github.com/imabd645/EZ-language/commit/04cd971474745616776bcaf43b72a36d081449ec) | Moved the prepared function and captured variables into synchronous call frames. Async tasks still prepare frames in their own VMs. |
| [`7d249d7`](https://github.com/imabd645/EZ-language/commit/7d249d798a9bebe3cc724da768d89cc1aec1c408) | Recorded cycle collection, temporary string memory, recursion and closure measurements. |
| [`b04b6f1`](https://github.com/imabd645/EZ-language/commit/b04b6f1bfde20c95e01d40ffae7b1a3c12b093af) | Checked the method argument count before inserting `self`. A call with 255 explicit arguments now raises a catchable error. |
| [`9ce7f43`](https://github.com/imabd645/EZ-language/commit/9ce7f4335faa514cd29d3deab2881c39485c8353) | Borrowed the receiver during method lookup and moved the callable into its stack slot. Added dispatch tests and controls. |
| [`8784468`](https://github.com/imabd645/EZ-language/commit/8784468e926ffd773f61606ad1e3548deff98931) | Made `pop()` read and remove the last element under one lock. The last removal frees buffers with capacity for at least 4,096 elements and preserves lazy ranges. |
| [`287a9af`](https://github.com/imabd645/EZ-language/commit/287a9af7ea77e3b4586d65cfba78f4bd0533ba47) | Made `remove()` validate the index, retrieve the element and erase it under the same writer lock. |
| [`e554041`](https://github.com/imabd645/EZ-language/commit/e5540419356ec045675b46458c981c5e0626373f) | Initialized the MinGW array lock before sharing the array. Concurrent first access had exposed a separate race in the removal test. |
| [`8d489ec`](https://github.com/imabd645/EZ-language/commit/8d489ece21fb718325c09bfed05319ffce596bec) | Replaced the initial MinGW workaround with an inline Windows slim reader/writer lock. Other builds keep `std::shared_mutex`. |
| [`62d4357`](https://github.com/imabd645/EZ-language/commit/62d4357a4220296e886b5bf9d287379a8affa68f) | Isolated Windows lock declarations in `Runtime.cpp` to resolve macro conflicts in shared headers. |
| [`9cfc84e`](https://github.com/imabd645/EZ-language/commit/9cfc84e63be560e59f47db24048710280ca0b56d) | Moved `MAKE_ARRAY` operands directly into the tracked array, preserving evaluation order, aliases and the EZC6 encoding. |
| [`21b95b1`](https://github.com/imabd645/EZ-language/commit/21b95b1f039ecefa58333d86eca34f235bb8ce9d) | Validated `insert()` positions under the writer lock so an intervening resize cannot silently discard the insertion. |
| [`103515f`](https://github.com/imabd645/EZ-language/commit/103515f9dca5a6bd54cc6185aaa2aa5772cc0bf1) | Documented direct calls, shared arrays, array construction and worker startup costs. The worker measurements include both small and large jobs. |

## Regression coverage

The [handwritten tests](../Test/HandwrittenTests/) include 14 new cases.

| Cases | What they check |
| --- | --- |
| `arr_68` through `arr_70` | Indexed reads, concurrent resizing and dictionary key handling |
| `arr_71`, `arr_72`, `arr_74` | Concurrent removal from the end and front, and insertion while the length changes |
| `arr_73` | Array literal order, aliasing and lifetime |
| `string_56`, `string_57` | Joining mixed values and preserving live strings across cache eviction |
| `core_216` through `core_218` | Nested builtin arguments, unreachable cycles and captured values across call frames |
| `core_219`, `core_220` | Method argument limits, dispatch and recovery after errors |

## Release preparation

The patch updates [the interpreter version](../src/cli/Version.h) to 5.7.1,
adds the release notes and the full-version benchmark comparison, and updates
the README, changelog, [roadmap](roadmap.md) and [benchmark guide](../benchmarks/README.md).
The [syntax guide](../SYNTAX.md) explains the method limit. The
[builtin reference](../BUILTINS.md) and [concurrency guide](user/06_Concurrency_and_Async.md)
describe the guarantees for individual operations and when workers need a
shared mutex.

## Verification on Windows

- The CMake Release executable reported `EZ 5.7.1`. All 59 CTest cases passed.
- The PowerShell suite passed 495 tests with zero failures. The local run
  skipped `net_19_http.ez` and `test_os.ez` to avoid external HTTP and clipboard changes.
- The bytecode verifier passed the current-format round trip, EZC4 and EZC5
  compatibility checks and six malformed-input checks.
- Both mutex examples in the concurrency guide printed the expected values
  from source and from bytecode compiled by 5.7.0.
- Both versions returned the expected answers for all 20 benchmark cases
  from source and saved bytecode.

The test suites overlap. The measurements and checks above cover Windows x64.
