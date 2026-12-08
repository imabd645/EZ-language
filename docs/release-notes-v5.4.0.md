# EZ v5.4.0 — Release Notes

**Release date:** 2026-11-16

**Release tag:** [`v5.4.0`](https://github.com/imabd645/EZ-language/tree/v5.4.0)

**Tag commit:** [`f5e69ce`](https://github.com/imabd645/EZ-language/commit/f5e69ce955dcb63e8969b18b0ffb5904147220af)

**Comparison:** [`v5.3.0...v5.4.0`](https://github.com/imabd645/EZ-language/compare/v5.3.0...v5.4.0)

This document summarizes the user-visible language, runtime, builtin, build,
and documentation changes included in the v5.4.0 release. It is based on the
published [GitHub release notes](https://github.com/imabd645/EZ-language/releases/tag/v5.4.0)
and the commit/file changes between the v5.3.0 and v5.4.0 tags. Changes made
after the v5.4.0 tag are not included. The tag comparison covers 67 commits
and 119 changed paths, including implementation, documentation, build, and test
changes.

## Highlights

- Added explicit module exports, selective imports, and import/export aliases,
  while retaining the historical behavior for direct `.ez` file imports.
- Added Unicode escapes and expanded UTF-8-aware string operations.
- Added spread arguments, user-defined decorators on model methods, and
  optional daemon workers.
- Fixed compiler and VM defects affecting empty constructors, stack cleanup,
  exceptions, and `finally` blocks.
- Improved async/concurrent execution, VM diagnostics, decorator behavior,
  regex safety, and builtin error reporting.
- Reorganized builtin implementation files and made CMake the common build
  configuration for both Windows build scripts.

## Language and module system

### Added

- **Explicit exports and selective imports.** Modules can mark declarations
  with `export`; callers can import selected names and optionally give them
  local aliases. Exported names and module imports can also use aliases.
- **Spread arguments.** Calls can expand an argument collection into positional
  arguments, including when invoking tasks.
- **Custom decorators on model methods.** User-defined decorators can now be
  applied to methods declared in models.
- **Unicode string escapes.** String literals support `\uNNNN` escapes,
  including valid surrogate pairs.
- **Daemon worker option.** `spawn` accepts a final `true` argument or an
  options dictionary such as `{"daemon": true}`. A daemon worker does not keep
  the event loop alive at shutdown; the default remains non-daemon.

### Compatibility and semantics

- Direct imports of `.ez` files keep the legacy behavior of exposing their
  top-level declarations. Explicit exports govern imports resolved as packages
  or non-`.ez` module paths.
- UTF-8 string length, indexing, slicing, `substring`, and `indexOf` use
  character offsets for valid UTF-8 text rather than treating each byte as a
  character. ASCII behavior is unchanged.
- String case-conversion operations were extended to handle UTF-8 characters.
- Loop-control documentation now explains `escape` and `skip`, including how
  they interact with nested loops and `finally`.
- Documentation was expanded for static and dynamic model construction,
  nil-coalescing, optional chaining, enum iteration, logical propagation,
  functors, and module caching.
- Enum diagnostics were improved, and iteration over classes with static
  members was corrected.

## Compiler, runtime, and concurrency

### Fixed

- Fixed compiler handling of empty constructors.
- Fixed stack cleanup with a double-pop that could corrupt execution, cause
  `std::bad_alloc`, and prevent `finally` blocks from running.
- Improved exception handling and error stringification, including errors
  propagated across worker-thread and asynchronous execution boundaries.
- Fixed async task execution on macOS/Clang.
- Routed timer-related work through the event loop task queue and corrected
  worker-thread context tracking.
- Improved cycle-collector coordination and VM frame handling during
  multithreaded execution.
- Corrected global-variable handling so name-addressed runtime state and
  compiler-addressed global slots are treated as separate storage paths.
  Static model state now remains stable across repeated calls and recompilation
  within a running process; this is not disk persistence.

### Added and improved

- Added VM diagnostics and controls for recursion depth, call depth,
  instruction counts, instruction limits, and stack traces:
  `__vm_get_max_recursion_depth`, `__vm_set_max_recursion_depth`,
  `__vm_current_depth`, `__vm_instruction_count`,
  `__vm_reset_instruction_count`, `__vm_get_max_instructions`,
  `__vm_set_max_instructions`, `__stack_trace`, and `__engine_info` (engine,
  platform, architecture, pointer-size, endianness, and compiler information).
- Improved rollback/auditing of model properties and invalidation of cached
  methods.
- `@ratelimit` now requires literal arguments, making its configuration
  statically recognizable.

## Builtins, safety, and diagnostics

- Restored the `to_csv` builtin.
- Improved JSON parsing diagnostics and file-operation errors based on the
  file's open mode.
- Added protection against nested regex quantifiers that can trigger excessive
  backtracking.
- Added bounds checks to string concatenation.
- Expanded FFI documentation for library loading, native calls, callbacks,
  memory operations, and struct handling.

## Build, source layout, documentation, and tests

- Unified `build.bat` and `build_cmake.bat` around the CMake build
  configuration.
- Linked MinGW's Synchronization import library to support newer static libuv
  builds on Windows.
- Reorganized builtin implementations into subsystem directories and
  standardized the GC, FFI, and VM source layout.
- Expanded documentation across syntax, control flow, functions, OOP,
  exceptions, modules, concurrency, decorators, builtins, and deployment.
- Added or expanded regression tests for UTF-8 and malformed strings, closures,
  exceptions and `finally`, concurrency, modules, dictionary keys, decorators,
  JSON, math, file I/O, and VM edge cases.

## Removed and renamed

- No user-facing EZ language construct or builtin is identified as removed in
  the v5.4.0 release notes or the v5.3.0-to-v5.4.0 comparison.
- Removed the repository-root `file.ez` artifact and the temporary
  `Test/HandwrittenTests/tempCodeRunnerFile.ez` file.
- Replaced the previous top-level builtin implementation layout with
  subsystem-specific files. For example, the old `Builtins_Data.cpp`,
  `Builtins_GC.cpp`, and `Builtins_String.cpp` implementations were
  reorganized under `src/builtins/data/`, `src/builtins/core/`, and
  `src/builtins/string/`.
- Renamed/moved internal FFI and VM implementation files to the standardized
  layout. These are source-file organization changes, not removals of EZ APIs.

## Compatibility notes

- Existing `.ez` file imports remain compatible; the explicit export boundary
  applies to package and non-`.ez` module imports.
- The new daemon behavior is opt-in. Existing `spawn` calls remain
  non-daemon by default.
- UTF-8 string operations now count characters rather than bytes for valid
  UTF-8 input. Programs relying on byte offsets for multibyte text should
  review those operations.
- Calls to `@ratelimit` using non-literal configuration values must be changed
  to literal arguments.
- `argv`, `scriptName`, and core enum syntax were already present in v5.3.0;
  v5.4.0 improves enum diagnostics and iteration behavior rather than
  introducing those features.

## References

- [Published v5.4.0 release](https://github.com/imabd645/EZ-language/releases/tag/v5.4.0)
- [Changes from v5.3.0 to v5.4.0](https://github.com/imabd645/EZ-language/compare/v5.3.0...v5.4.0)
- [Repository changelog](../CHANGELOG.md)
