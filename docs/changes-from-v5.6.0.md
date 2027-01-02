# Changes from EZ 5.6.0 to 5.7.0

[Release notes and migration guide](release-notes-v5.7.0.md) / [Full tagged comparison](https://github.com/imabd645/EZ-language/compare/v5.6.0...v5.7.0)

The development range [`v5.6.0..1ccc1a6`](https://github.com/imabd645/EZ-language/compare/v5.6.0...1ccc1a66996d0b3a740f1cff46b586bcb90e1b5c) contains **30 commits**, including one merge. The two endpoints differ by **163 files** (130 added and 33 modified), with 14,202 insertions and 292 deletions. The release preparation itself is listed separately below.

## What changed by subsystem

| Area | Files changed | Where to look |
| --- | ---: | --- |
| Standard library | 83 | [Package sources](../lib/) and the [library guide](user/07_Standard_Library.md) |
| Tests and fixtures | 51 | [Regression suite](../Test/), including the [source and bytecode comparison](../Test/bytecode_roundtrip.cmake) |
| Interpreter | 17 | [VM](../src/vm/BytecodeVMExecute.cpp), [compiler](../src/compiler/), [type checker](../src/typechecker/), [bytecode](../src/bytecode/), [CLI](../src/cli/), [DateTime](../src/builtins/time/DateTime.cpp) and [version parser](../src/utils/VersionPragma.h) |
| Documentation | 9 | Six top-level guides and changelogs plus the [builtin library](09_Builtin_Libraries.md), [modules](modules.md) and [standard library](user/07_Standard_Library.md) guides |
| Build and test automation | 3 | [CMake](../CMakeLists.txt), [CI](../.github/workflows/ci.yml) and [PowerShell runner](../scripts/run_tests.ps1) |

## New bundled packages

The math package arrived in `be1aa4b`. The diff for `ba9e337` includes eleven packages, even though its subject mentions only YAML. Each package includes its own API guide and tests.

| Package | Capabilities |
| --- | --- |
| [args](../lib/args/README.md) | Command-line options and positional arguments |
| [color](../lib/color/README.md) | Terminal styling and color codes |
| [csv](../lib/csv/README.md) | Parsing, writing and working with tabular rows |
| [decimal](../lib/decimal/README.md) | Fixed-point decimal operations and formatting |
| [ini](../lib/ini/README.md) | Configuration sections, parsing and serialization |
| [math](../lib/math/README.md) | Trigonometry, number theory, statistics, probability, random sampling, geometry, linear algebra, complex numbers, polynomials and numerical methods |
| [semver](../lib/semver/README.md) | Semantic versions, ordering and range matching |
| [text](../lib/text/README.md) | Text processing and Unicode-aware utilities |
| [toml](../lib/toml/README.md) | TOML parsing and serialization |
| [validate](../lib/validate/README.md) | Composable validation rules and schemas |
| [xml](../lib/xml/README.md) | Parsing, querying and building XML |
| [yaml](../lib/yaml/README.md) | YAML mappings, sequences, scalar types, block strings, file loading and saving |

## Development history

Each commit links to its complete patch. Dates are author dates from Git. The merge integrates the two December 26 changes into the branch that already contained the first four January fixes.

| Date | Commit | Change |
| --- | --- | --- |
| 2026-12-18 | [`ff9a10b`](https://github.com/imabd645/EZ-language/commit/ff9a10b6e4f29deb37aa48625b723676423fc212) | Handle array and tuple expansion in self-tail calls with `TAIL_CALL_SPREAD`. Pack variadic arguments before frame reuse and bind named arguments by name. |
| 2026-12-18 | [`00e0e2e`](https://github.com/imabd645/EZ-language/commit/00e0e2e2ef58f06315e06e6b58e29088165cace0) | Add `TAIL_CALL_KW` for named recursion. Copy ordinary positional arguments directly from the VM stack and reapply omitted defaults. |
| 2026-12-18 | [`cdd029d`](https://github.com/imabd645/EZ-language/commit/cdd029df4fb9093abd0fa8f114a088e97115cbb5) | Stop keyword binding before the variadic slot so an omitted rest argument becomes `[]` in ordinary and tail calls. |
| 2026-12-18 | [`dc5528b`](https://github.com/imabd645/EZ-language/commit/dc5528b55147d3a221ef2363e2e6a567f6479f07) | Validate calendar components during DateTime initialization and reject impossible dates and times. |
| 2026-12-18 | [`a70b2fe`](https://github.com/imabd645/EZ-language/commit/a70b2fe8b19eafba49b0cb4e16ee7dbd5f61b7b2) | Add tests for async recovery and result ordering, bound methods, closures during exception unwinding, collection aliases, dictionary mutation, calendar boundaries, defaults and keyword calls, nested control flow, zero-step ranges, signed integers, UTF-8 and tail calls. Correct JSON escape tests to count code points. |
| 2026-12-18 | [`09ec326`](https://github.com/imabd645/EZ-language/commit/09ec326b6ddf022dd13ab527fc80b27474b407cc) | Support Unix milliseconds in `DateTime`, including pre-epoch and fractional inputs. Check local-time conversions and report unsupported values with typed errors. |
| 2026-12-18 | [`be1aa4b`](https://github.com/imabd645/EZ-language/commit/be1aa4bde7ebe6b6a0249da5b753e8111039c608) | Bundle the math package, documentation, benchmark and tests. Add a smoke test for constants, statistics, polynomials and complex numbers. |
| 2026-12-18 | [`ba9e337`](https://github.com/imabd645/EZ-language/commit/ba9e337bdccc127f33d95f4d71e1aabaaff74929) | Ship the other eleven packages listed above with package metadata and tests. Document direct imports and check all eleven from one script. |
| 2026-12-18 | [`6822b1f`](https://github.com/imabd645/EZ-language/commit/6822b1fe46d73dc112bf6a76041989d72dc524ac) | Add the `#ez-version` header, constraint parsing, `--ignore-version`, checks on script and module load, and an EZC5 version block. Add version fixtures and CTest coverage. |
| 2026-12-18 | [`1e59fb1`](https://github.com/imabd645/EZ-language/commit/1e59fb16730c85203e8cac8a4f812b5a730dc9ae) | Explain header placement, minimum, exact, caret, tilde and multi-clause requirements in the README. |
| 2026-12-19 | [`260b327`](https://github.com/imabd645/EZ-language/commit/260b327000263672ef774007305282cf621a71f7) | Decode the second 16-bit operand on property loads and both store instructions. Display the cache index and keep subsequent disassembly aligned. |
| 2026-12-26 | [`525f54a`](https://github.com/imabd645/EZ-language/commit/525f54a05dd65af212503b43ad2d5dab2b0cddef) | Keep DateTime's internal millisecond value in 64-bit integer form and use a portable out-of-range test. |
| 2026-12-26 | [`a9ad0bd`](https://github.com/imabd645/EZ-language/commit/a9ad0bd04719f053a7c1f343a77c552b213ab28f) | Check DateTime overloads and methods, `new` calls and numeric aliases. Test invalid static calls separately from runtime checks on dynamic inputs. |
| 2027-01-02 | [`cc2d0f1`](https://github.com/imabd645/EZ-language/commit/cc2d0f14a9ad150a31922ac5c5703fe04ff6bf9c) | Introduce EZC6 function metadata for default argument counts and packed flags. Preserve EZC4 and EZC5 loading. Compare source and bytecode behavior for functions, constructors, structs and tail calls. |
| 2027-01-02 | [`bc51d28`](https://github.com/imabd645/EZ-language/commit/bc51d28dd2b79167a157d3e3e0c9f50d22ed6de6) | Persist the cached method flag so field writes invalidate results for direct and inherited methods after bytecode loading. |
| 2027-01-02 | [`0b760bb`](https://github.com/imabd645/EZ-language/commit/0b760bb61bd88a1228ea92daf415afc9f0c47693) | Guard cached methods with the receiver's shape and clear stale method state when caching fields. Test alternating receivers and replacements. |
| 2027-01-02 | [`91479c7`](https://github.com/imabd645/EZ-language/commit/91479c700374f3b22312345760ca91fad492e48a) | Bypass mutable inline caches and direct property-vector access when the VM environment requires synchronization. Exercise shared code with different receiver layouts. |
| 2027-01-02 | [`2bd9e36`](https://github.com/imabd645/EZ-language/commit/2bd9e36afaa601acdd1d6819a3d429e58e7bb2b9) | Merge the upstream DateTime precision and type-checking changes into the VM and bytecode fixes. |
| 2027-01-02 | [`9496722`](https://github.com/imabd645/EZ-language/commit/94967221605b7f8f870595889ad8b3a4de5f47d0) | Validate version requirements while walking bundle dependencies. Reject incompatible transitive imports before writing the executable. |
| 2027-01-02 | [`737bd37`](https://github.com/imabd645/EZ-language/commit/737bd3728f876356e7f8d96eae59259e5bd8d059) | Read both bytes of `LINE` operands in the disassembler, matching the VM and verifier. |
| 2027-01-02 | [`9e9a3a1`](https://github.com/imabd645/EZ-language/commit/9e9a3a1839707eb99a41d83951a3a1ce835848a0) | Exercise overlapping nonblocking timers, report milliseconds, assert returned values and await each background allocation task. |
| 2027-01-02 | [`ad6fe71`](https://github.com/imabd645/EZ-language/commit/ad6fe716b3bdfcacc9619c9af096168ce49d7edc) | Account for ANSI color codes, bracketed failure markers and positive failure counts in the PowerShell runner. |
| 2027-01-02 | [`e1f7fe0`](https://github.com/imabd645/EZ-language/commit/e1f7fe0153b5ab6b901bcd69ef21224f545f5d35) | Correct the legacy test fixture's attribute layout, test valid EZC4 and EZC5 programs and require a specific diagnostic for each invalid bytecode case. |
| 2027-01-02 | [`fa3c0d1`](https://github.com/imabd645/EZ-language/commit/fa3c0d1f7e4816bad197f6d82e3ee6f7d5b94edb) | Run CTest and the Python verifier on all three CI platforms. Add Linux FIFO coverage and document local test commands. |
| 2027-01-02 | [`8a541c9`](https://github.com/imabd645/EZ-language/commit/8a541c9bd215154509d0db2508bb7edfd0594ed5) | Declare `OSError`, `EnvError` and `ProcessError` constructors with the model initializer syntax. |
| 2027-01-02 | [`dc2e5b5`](https://github.com/imabd645/EZ-language/commit/dc2e5b557999500a8a31b8dad1b38b6bd7ba94ab) | Rename a local variable in `SecureRandom.randInt` to avoid shadowing the `range` builtin. |
| 2027-01-02 | [`57752a8`](https://github.com/imabd645/EZ-language/commit/57752a85a9a29be144af4b912ac26254c5526ebb) | Check imported modules in their own scopes, including transitive imports and REPL imports. Honor `--no-typecheck` in compilation and disassembly. |
| 2027-01-02 | [`6b993b7`](https://github.com/imabd645/EZ-language/commit/6b993b791ebc73f182521f4688c704a45c8a7c91) | Index primitive constants in pools of 16 or more entries, check equality on hash collisions and free the index when resolving constants. Preserve stored indices during deserialization. |
| 2027-01-02 | [`ff885ea`](https://github.com/imabd645/EZ-language/commit/ff885eaca4c407be6726096469d21e03630eae3b) | Leave handlers with live C++ temporaries through a normal jump so destructors run before the next computed dispatch. Cover printing, iteration, property hooks and global addition. |
| 2027-01-02 | [`1ccc1a6`](https://github.com/imabd645/EZ-language/commit/1ccc1a66996d0b3a740f1cff46b586bcb90e1b5c) | Update the architecture guide with the optional type-checking stage, instruction count, cooperative GC safepoints and adaptive collection thresholds. |

## Release preparation

The [tagged release](https://github.com/imabd645/EZ-language/tree/v5.7.0) sets the interpreter version to 5.7.0, updates the changelog, README, syntax guide and DateTime API status, and adds both release documents. The release workflow now publishes the tagged Markdown notes alongside the installers.

## Verification on Windows

- The CMake Release build reported `EZ 5.7.0`. All 59 CTest cases passed.
- The PowerShell suite passed 481 tests with zero failures. The local run skipped `net_19_http.ez` and `test_os.ez` to avoid external HTTP and clipboard changes.
- The bytecode verifier passed the current-format round trip, both legacy compatibility checks and all six diagnostic checks.
- The example in the release notes printed `4` and `1234` from both source and compiled bytecode.

These checks overlap. See [GitHub Actions](https://github.com/imabd645/EZ-language/actions/workflows/release.yml) for platform builds and packaging.
