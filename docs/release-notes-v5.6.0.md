# EZ v5.6.0 — Release Notes

**Release date:** 2026-12-17

**Release tag:** [`v5.6.0`](https://github.com/imabd645/EZ-language/tree/v5.6.0)

**Version source:** [`src/cli/Version.h`](../src/cli/Version.h)

**Comparison:** [`v5.5.1...v5.6.0`](https://github.com/imabd645/EZ-language/compare/v5.5.1...v5.6.0)

These notes summarize the 64 commits after v5.5.1 through the release-preparation
baseline (`32ac79d`). For a commit-by-commit and subsystem-level account, see
[Changes from v5.5.1](changes-from-v5.5.1.md).

## Highlights

- Added a native networking stack and the EZ `lib/net` package for TCP, UDP,
  WebSockets, streaming HTTP, and future selection.
- Added lazy collection and model iteration, including range-backed arrays and
  iterator validation.
- Added project-local package installation and project-local module resolution.
- Expanded and hardened native FFI with typed calls, opaque pointers, native
  ABI struct layouts, resource tracking, and safer callbacks and memory access.
- Added async file operations, declaration metadata attributes, and extensive
  runtime, CLI, and regression-test coverage.

## Added

### Networking and I/O

- Added libuv-backed TCP, UDP, and WebSocket builtins, streaming fetch into
  files, and `net_select()` for selecting among futures.
- Added the `lib/net` package with TCP, UDP, WebSocket, HTTP-streaming, and
  typed network-error helpers.
- Added async file operations and a multi-client console chat example.

### Iteration and packages

- Added lazy iteration for arrays, tuples, strings, ranges, dictionaries, and
  model-defined iterators.
- Added iterator bytecode operations, range-backed arrays, range materialization
  limits, and validation for model iterator results.
- Added project-local package management through `ez install --local`,
  `ez uninstall --local`, and `ez list --local`; local modules are also
  supported by module resolution and bundling.

### FFI, metadata, and CLI

- Added typed native calls, opaque pointer handles, native ABI-aware struct
  layout, callback resource tracking, and FFI namespaces.
- Added stricter validation for FFI signatures, pointers, memory access, and
  struct values.
- Added declaration attributes `@removed`, `@experimental`, `@since`,
  `@nodiscard`, and `@throws`, with serialized metadata and warnings.
- Embedded builtin documentation in the executable and added `ez doc` and
  `ez explain` commands.

## Fixed and improved

- Fixed event-loop waits, future deadlocks, cancellation ordering, and repeated
  event-loop startup and shutdown.
- Fixed async file error propagation and operation ordering; file reads now
  reject negative sizes and process large requests in chunks.
- Fixed exception-unwind stack balance and hardened VM integer and range
  arithmetic against overflow.
- Improved bytecode verification and preservation of declaration metadata in
  compiled `.ezc` files.
- Improved JSON scalar/string parsing, 64-bit integer handling, and round-trip
  float formatting.
- Fixed deep and cyclic array flattening; improved collection and string
  operations and added limits for oversized allocations.
- Fixed empty UDP datagrams and `net_select()` callback cleanup.
- Expanded documentation and tests for FFI, networking, iterators, async I/O,
  exceptions, collections, strings, and CLI behavior.

## Compatibility notes

- Typed FFI signatures now validate type names, argument counts, and numeric
  ranges. In typed signatures, `int` means a 32-bit C integer; use `i64` for
  64-bit integer parameters. The legacy `os_call`/`FFI.Call.call` `int` return
  remains signed 64-bit.
- The compiled `.ezc` format is `EZC4`; bytecode produced by older versions
  must be recompiled.
- Model iterator `iter()` and `next()` implementations must return
  synchronously. Asynchronous implementations are rejected.
- Materializing a lazy range is capped at 50 million elements.
- No additional user-facing language construct or builtin was identified as
  removed in the v5.5.1-to-v5.6.0 changes.

## References

- [Changes from v5.5.1 to v5.6.0](https://github.com/imabd645/EZ-language/compare/v5.5.1...v5.6.0)
- [Detailed post-v5.5.1 change report](changes-from-v5.5.1.md)
- [Changelog](../CHANGELOG.md)
