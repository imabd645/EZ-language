# Changelog

All notable changes to EZ will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/) once a stable 1.0 API is declared.
Until then, minor versions may include breaking changes.

## [Unreleased]

## [5.7.1] - 2027-01-02

Read the [release notes](docs/release-notes-v5.7.1.md), the
[history since v5.7.0](docs/changes-from-v5.7.0.md) and the
[comparison with 5.7.0](benchmarks/comparison-v5.7.1.md).

### Fixed
- Array reads check bounds and fetch the value under one lock. Concurrent
  `pop()` and `remove()` calls return the element each call removed. An
  `insert()` at a position invalidated by a resize now reports an error.
- Fixed a race when MinGW workers first accessed a shared array.
- Direct and bound methods reject 255 explicit arguments. Previously,
  adding `self` could wrap the argument count to zero.
- Cycle collection drops expired entries in the same pass. The main thread
  bounds its string cache and releases the keys of expired strings.

### Changed
- The VM reuses storage for builtin arguments and avoids unnecessary copies
  in closures, method calls, dictionary lookups and `join()`.
- Array literals take their elements directly from the VM stack. The last
  `pop()` releases buffers with capacity for at least 4,096 elements.

### Added
- Added 14 regression tests and a benchmark runner for source and saved
  bytecode. The bytecode format remains EZC6.

## [5.7.0] - 2027-01-02

Read the [release notes](docs/release-notes-v5.7.0.md) and
[complete history since v5.6.0](docs/changes-from-v5.6.0.md).

### Added
- Bundled `args`, `color`, `csv`, `decimal`, `ini`, `math`, `semver`, `text`,
  `toml`, `validate`, `xml` and `yaml`.
- Added `DateTime(timestampMs)` and static checks for DateTime calls and constructors.
- Added `#ez-version` requirements for scripts and modules. The bundler checks
  dependencies before writing an executable.
- Added source and bytecode comparisons, verifier checks and expanded CI coverage.

### Changed
- The compiler writes EZC6 bytecode with version requirements, default argument counts
  and cached method flags. Recompile older EZC4 and EZC5 files to restore missing metadata.
- Type checking now covers imported modules. Execution, compilation and disassembly
  honor `--no-typecheck`.
- Larger constant pools use indexed lookups. Shared VMs bypass mutable inline caches.

### Fixed
- Fixed tail calls with spread, keyword, default and variadic arguments.
- Corrected method lookup after field replacement, temporary value leaks, property
  and line disassembly, and timestamp precision and validation.
- Corrected OS error constructors, a builtin name collision in `randInt`, and
  missed test failures in the PowerShell runner.

## [5.6.0] - 2026-12-17

See the [v5.6.0 release notes](docs/release-notes-v5.6.0.md) for the full
feature, fix, compatibility, and testing summary.

### Fixed
- An empty UDP datagram is delivered by `UdpSocket.recv()`; it used to be dropped,
  leaving `recv()` waiting forever.
- `net_select` returns an integer index (the docs say `int`; it returned a float) and
  unregisters from the futures it did not wait on, so selecting repeatedly over a
  long-lived pending future no longer grows memory (about 330 bytes per call).
- Build: `ezGetFileStream` compiled against the old `std::mutex` file lock after the
  `FileIoOrder` change, so streaming `fetch()` to a `File` broke the build.
- Docs: loop control is `escape` and `skip`; `docs/user` still said `break`/`continue`.
- Floats print with round-trip precision in `str()`, `out`, constant folding and
  `to_json` (`str(1/3)` was `0.333333`, `1234567.891` printed as `1.23457e+06`).
  `to_json` no longer turns integers above 2^31 into `3e+09`.
- `parse_json` keeps quoted strings as strings (`"123"`, `"true"`, `"null"` were
  coerced to a number, a boolean and nil), accepts top-level scalars, keeps
  64-bit integers exact, and rejects invalid bare tokens such as `[nul]`, `[1.2.3]`
  and `{"a": yes}`.
- `min` and `max` accept any number of arguments or one array, `round(x, digits)`
  honours its second argument, and `sort(array, compare)` honours its comparator;
  all three used to ignore the extra arguments silently.
- A user-defined decorator named `deprecated`, `unsafe`, `unstable`, `platform`,
  `experimental`, `since`, `nodiscard`, `throws` or `removed` is no longer replaced
  by the built-in attribute when the program declares a task of that name.
- Compiled `.ezc` files keep `@experimental`.
- `FFI.Memory` accessors reject an offset that leaves the managed block the base
  pointer belongs to.
- The `FFI.*` namespace members and deprecated `os_*` aliases no longer add a
  dispatch layer, restoring memory-accessor speed.
- `sync()`, `awaitAll`, `awaitAny`, `race` and `awaitTimeout` no longer deadlock on
  futures that the event loop completes (async `File` I/O); the waiting thread runs
  the loop while it waits. `awaitTimeout` rounds fractional milliseconds up.
- Async `File` operations run in the order they were issued; unawaited
  `writeLine` calls used to land out of order.
- `File.read(n)` rejects a negative count and reads in 1 MiB steps instead of
  allocating `n` bytes up front.
- `flat` no longer crashes (SIGSEGV) on deeply nested arrays or an array that
  contains itself (it reports an error), and a huge depth flattens everything.
- `unique` is linear for numbers, strings, booleans and nil (30,000 distinct numbers
  took 2.3 s), `padStart`/`padEnd` are linear instead of quadratic, and
  `padStart`, `padEnd` and `repeatStr` report an error for absurd sizes instead of
  hanging or throwing `bad_alloc`.
- Docs: arrays have no methods, so the example uses `push(numbers, 6)`.

### Changed (FFI, compatibility notes)
- `os_call_sig` and `os_call_sig_arr` (`FFI.Call.callTyped`/`callTypedArray`) reject
  unknown type names (such as `str`, `long` and `bool`, which used to fall back to
  `ptr`), argument-count mismatches and out-of-range integers before the native
  call. A fractional float is rejected for an integer parameter.
- An `int` argument in a signature is now a C 32-bit `int`; use `i64` for 64-bit
  values. Callback `int` arguments and returns are 32-bit as well. The `int`
  return type of `FFI.Call.call` still means a signed 64-bit result.
- `FFI.Library.free` and `FFI.Callback.free` now report errors (unknown or
  already-released handle, callback still running) instead of failing silently.
- A null (`0`) opaque pointer handle is falsy.
- `FFI.Struct.pack` rejects values that fit neither the signed nor the unsigned
  range of an 8, 16 or 32-bit integer field.
- Negative integers are accepted for `ptr` arguments in typed calls.
- The `.ezc` format is now `EZC4`; recompile files produced by earlier versions.

## [5.5.1] - 2026-12-08

See the [v5.5.1 release notes](docs/release-notes-v5.5.1.md) for the fixes,
performance improvements, and compatibility notes.

## [5.5.0] - 2026-12-08

See the [v5.5.0 release notes](docs/release-notes-v5.5.0.md) for the complete
feature, fix, compatibility, security, and removal summary.

## [5.4.0] - 2026-11-16

See the [v5.4.0 release notes](docs/release-notes-v5.4.0.md) for the complete
feature, fix, compatibility, build, and removal summary.

## [4.0.0] - 2026-08-14

### Added
- Full modularization refactor of the interpreter/VM codebase
- libffi-based FFI callbacks
- Flask-style expression decorators (`@app.get("/route")`)
- Go-style Channels and `finally` block support
- `ARCHITECTURE.md`, `AGENTS.md`, `BUILD.md`, `BUILTINS.md`, `SYNTAX.md` documentation

### Changed
- Migrated the event loop to libuv, replacing thread-per-request HTTP handling with
  single-threaded epoll/IOCP multiplexing
- Thread-safety improvements to `EZArray`
- Standard library and documentation moved out of `.gitignore` and into the tracked repo

### Fixed
- Various GUI crashing bugs and GUI function fixes

## [3.x and earlier]

Pre-4.0 history predates this changelog and is not fully itemized here. Highlights:

- Migrated from a tree-walk interpreter to a bytecode VM with computed gotos (~40x speedup)
- Replaced hash-map global variable lookup with a global slot array
- Added a `LOOP_LESS_EQ_LOCAL` superinstruction
- Replaced stop-the-world mark-sweep GC with a Bacon-Rajan cycle-collecting GC
- Refactored `ezffi` with a proper exception hierarchy (`DoubleFree`, `UseAfterFree`, etc.)
- Designed and iterated on an SQLAlchemy-style ORM for EZ, targeting SQLite via FFI
- Moved the `ezlib` package ecosystem from GitHub to a dedicated registry at packages.ez-lang.site

For full commit-level detail on any version, see the [commit history](https://github.com/imabd645/EZ-language/commits/main).

[Unreleased]: https://github.com/imabd645/EZ-language/compare/v5.7.1...main
[5.7.1]: https://github.com/imabd645/EZ-language/compare/v5.7.0...v5.7.1
[5.7.0]: https://github.com/imabd645/EZ-language/compare/v5.6.0...v5.7.0
[5.6.0]: https://github.com/imabd645/EZ-language/compare/v5.5.1...v5.6.0
[5.5.1]: https://github.com/imabd645/EZ-language/compare/v5.5.0...v5.5.1
[5.5.0]: https://github.com/imabd645/EZ-language/compare/v5.4.0...v5.5.0
[5.4.0]: https://github.com/imabd645/EZ-language/compare/v5.3.0...v5.4.0
[5.3.0]: https://github.com/imabd645/EZ-language/releases/tag/v5.3.0
[4.0.0]: https://github.com/imabd645/EZ-language/releases/tag/v4.0.0
