# Changes from EZ v5.5.1

**Scope:** The 64 commits reachable from `32ac79d` that are not contained in tag `v5.5.1` (`v5.5.1..32ac79d`).

**Analysis basis:** Git commit history, aggregate diff, source, tests, existing changelog, and release documentation.

**Summary:**

- 64 commits analyzed
- 191 files changed
- 13,976 insertions
- 1,733 deletions
- At the analysis snapshot (`32ac79d`), the repository version source still reported EZ 5.5.1; these commits represented post-5.5.1 development rather than a separately versioned release.

This report describes only committed history. It does not include the uncommitted documentation/workspace changes, if any.

---

## 1. Major feature additions

### 1.1 Modernized and expanded native FFI

The FFI subsystem received the largest post-5.5.1 development effort.

#### Typed native calls

- Added strict typed-signature validation for `os_call_sig` and `os_call_sig_arr`.
- Added argument-count validation.
- Added validation for supported argument and return type names.
- Rejected unknown types, mismatched integer sizes, fractional values passed to integer parameters, and out-of-range integers.
- Changed `int` in a typed signature to a 32-bit C `int`.
- Added `i64` for 64-bit integers.
- Preserved signed 64-bit behavior for the legacy `int` return type of `os_call`/`FFI.Call.call`.

#### Opaque pointers

- Added opaque pointer handles in the EZ value system.
- Added pointer creation, address conversion, and pointer arithmetic helpers.
- Prevented a null opaque pointer handle from being truthy.
- Documented pointer/FFI pointer behavior and negative pointer-sentinel handling.

#### Callback and resource safety

- Hardened callback lifetime and callback signatures.
- Added callback active-call tracking.
- Prevented callback release while native code is still executing.
- Added callback resource diagnostics.
- Retained callback string-return storage for native callers.
- Added callback exception handling and default return values.
- Improved callback argument and return marshalling.

#### Memory safety

- Added allocation tracking for `os_alloc`.
- Rejected `os_free` for unknown or already-freed addresses.
- Added managed-allocation bounds checks for FFI reads and writes.
- Rejected offsets that leave the base pointer's managed allocation.
- Added validated, finite, integral, non-negative FFI memory offsets.
- Added fixed-width and floating-point memory accessor coverage.
- Added struct layout/pack/unpack handling using native ABI alignment.
- Rejected integer values that do not fit signed or unsigned struct fields.
- Added FFI namespace support for documentation, discoverability, and migrations.

#### FFI documentation and tooling

- Embedded `BUILTINS.md` into the executable.
- Added CLI documentation access through `ez doc`.
- Added documentation for builtin namespaces, FFI namespaces, and user tasks.
- Added CLI error explanations and expanded smoke tests.
- Added FFI permission and resource-statistics tooling.

### 1.2 Networking subsystem

Added native networking backed by libuv.

- TCP client/server primitives
- UDP sockets and datagrams
- WebSocket support
- Streaming HTTP response delivery into `File`
- `net_select()` for waiting on multiple futures
- Callback cleanup for future selections
- Empty UDP datagram delivery

Added the EZ `lib/net` package with:

- TCP wrappers
- UDP wrappers
- WebSocket wrappers
- HTTP streaming
- Typed network errors
- Network documentation and examples

The change also added a multi-client console chat example based on `net_select`.

### 1.3 Iteration protocol

Added a lazy collection and model iteration protocol.

- Added `iter()` and `next()` support for model-based iterators.
- Added dedicated iterator bytecode opcodes.
- Added native iteration fast paths.
- Added native iteration completion using jumps instead of `StopIteration` sentinels.
- Added range-backed arrays.
- Added lazy range indexing and iteration.
- Added range materialization limits.
- Added model iterator result validation and normalization.
- Rejected asynchronous `iter()` and `next()` implementations where the protocol requires a synchronous result.
- Serialized shared iterator `next()` calls across tasks.
- Detected dictionary mutation during iteration.
- Added array, tuple, string, range, dictionary, nested, and async iterator edge tests.

### 1.4 Project-local package support

Added project-local EZ libraries:

- `ez install --local`
- `ez uninstall --local`
- `ez list --local`
- Local package installation under `./lib`
- Project-local package lookup before global EZ library lookup
- Bundler support for project-local `lib/`
- Local-package precedence for app execution

The module resolution order now includes:

1. Relative to the importing file
2. Exact typed module path
3. Project-local `lib/`
4. Global EZ library paths

### 1.5 Declaration metadata and attributes

Added and hardened task/model method declaration attributes:

- `@removed`
- `@experimental`
- `@since`
- `@nodiscard`
- `@throws`

Existing attributes remain:

- `@deprecated`
- `@unsafe`
- `@unstable`
- `@platform`

Behavior includes:

- Metadata serialization in compiled bytecode
- `@experimental` warning emission
- `@removed` compile/runtime call rejection
- `@nodiscard` discarded-return warnings
- `@throws` type metadata
- `@since` version metadata
- Unified warning emission with `-W` and warning suppression
- Once-per-declaration warning behavior
- Protection for user-defined decorators with names that match built-in attributes

### 1.6 Async File I/O

- Added async file operations and futures.
- Preserved operation issue order.
- Fixed async file error propagation.
- Fixed awaiting and event-loop integration.
- Added non-blocking POSIX file test coverage.
- Added streamed file fetch support.

### 1.7 Numeric and collection improvements

- Added wrapping integer arithmetic helpers for well-defined overflow.
- Added integer and float helper hardening.
- Improved native builtin arity and method handling.
- Improved `round(x, digits)`.
- Improved `min` and `max` variadic behavior.
- Allowed `min`/`max` to accept one array.
- Improved `sort(array, compare)` comparator handling.
- Improved `flat()`:
  - Deep nesting no longer recurses through native C++ stack
  - Self-referential arrays report an error
  - Very large flatten depths behave as “flatten everything”
- Improved `unique()` performance for primitive values.
- Improved string padding and repetition size limits.
- Added range materialization caps.
- Added UTF-8/string and collection edge tests.

### 1.8 JSON and numeric formatting

- `parse_json` now accepts top-level scalars.
- Quoted JSON strings remain strings.
- JSON integer parsing preserves 64-bit values.
- Invalid bare JSON tokens are rejected.
- Floats use round-trip formatting in `str`, `out`, constant folding, and `to_json`.
- Whole floats and integers are printed consistently.
- `to_json` no longer converts 64-bit integers into scientific notation incorrectly.

---

## 2. VM and runtime fixes

### 2.1 Exception handling

- Fixed stack balance in try/catch/finally/unwind paths.
- Ensured `TryBlock.stackTop` is restored correctly.
- Added comprehensive exception edge tests.
- Fixed reentrant throw propagation.
- Prevented finally/return paths from retaining dead try blocks.
- Improved uncaught exception reporting.
- Fixed FFI callback exceptions.
- Fixed exception handling for async tasks.

### 2.2 Native function dispatch

- Fixed native function arity handling.
- Fixed native method `isMethod` handling.
- Corrected model method dispatch.
- Rejected calls with too few fixed arguments.
- Added variadic and bound-method argument handling.
- Fixed native callbacks invoked from the VM.

### 2.3 Future and cancellation behavior

- Removed unnecessary future synchronization overhead.
- Fixed cancellation state and future completion.
- Deferred VM-backed task cancellation until cooperative unwinding is complete.
- Preserved immediate cancellation for non-VM operations.
- Fixed awaiters being resumed after finally cleanup.

### 2.4 Event loop and concurrency

- Fixed event-loop deadlocks and infinite waits.
- Fixed `sync()`, `awaitAll()`, `awaitAny()`, `race()`, and `awaitTimeout()`.
- Made waiting threads cooperate with the libuv event loop.
- Fixed await-timeout fractional-millisecond rounding.
- Fixed repeated event-loop startup/shutdown.
- Prevented duplicate builtin registration across worker VMs.

### 2.5 Stack and bytecode verification

- Fixed local slot access for wide-local bytecode.
- Added bytecode verifier coverage.
- Preserved declaration metadata in `.ezc` serialization.
- Kept inline cache information out of serialized bytecode while recreating it during verification.
- Added strict opcode, operand, local, upvalue, global, jump, and call-site verification.

### 2.6 Integer and arithmetic safety

- Added explicit wrapping for integer increment, decrement, negate, add, subtract, multiply, and range calculations.
- Removed signed-overflow paths from VM fast arithmetic where identified.
- Added hostile built-in argument tests.
- Added integer casting and overflow hardening.

---

## 3. File, I/O, string, and array fixes

### 3.1 File operations

- Ensured binary mode for file operations where required.
- Normalized CRLF handling.
- Fixed streaming file operations.
- Fixed async file error reporting.
- Fixed `read(n)`:
  - Negative counts are rejected
  - Large reads use 1 MiB chunks instead of allocating the entire request
- Fixed async file-operation ordering.

### 3.2 String operations

- Fixed string padding implementation.
- Made padding linear-time instead of quadratic.
- Added a maximum for absurd padding/repetition sizes.
- Added Unicode and string slicing edge tests.
- Fixed `len()` to count Unicode code points for string literals.

### 3.3 Array operations

- Fixed self-referential array flattening.
- Prevented deep array traversal from crashing the native stack.
- Added lazy range arrays.
- Capped range materialization at 50 million elements.
- Fixed range iteration direction and large-range behavior.
- Added dictionary mutation and collection edge tests.

---

## 4. UDP and network fixes

- Empty UDP datagrams are now delivered instead of being silently dropped.
- `net_select` now returns an integer index.
- `net_select` unregisters callbacks it did not wait on.
- Repeated net selection no longer leaks callback registrations.
- Fixed UDP and WebSocket coverage and documentation.

---

## 5. CLI, build, bundling, and documentation

### CLI additions

- Embedded builtin documentation into the executable.
- Added `ez doc` for builtins, classes, files, tasks, and namespaces.
- Added `ez explain` and `ez explain --list`.
- Added suggested commands for unknown CLI commands.
- Added additional package and bundler CLI help.
- Added piped-REPL smoke tests.
- Improved unknown-option and shifted-global-option handling.

### Build system

- Updated CMake test registration.
- Added iterator smoke-test and edge-test registration.
- Added bytecode verifier and CLI smoke-test integration.
- Updated build documentation for post-5.5.1 capabilities.

### Bundling

- Project-local modules are included in generated bundles.
- Bundled apps preserve the project search path.
- Embedded native libraries and package paths continue to be resolved correctly.

### Documentation

Added or updated documentation for:

- FFI pointer handles and typed calls
- FFI namespaces and crash guard limitations
- Resource ownership and diagnostics
- Iterators
- Networking
- Local package installation
- Async file I/O
- Extended decorators
- String, collection, and control-flow behavior
- Platform compatibility
- Capability security

---

## 6. Removals and compatibility changes

### Removed or deprecated APIs

- Direct built-in SQLite persistence through `@persist` was already removed in the 5.5.0 lineage and remains unsupported.
- Legacy `@persist(...)` usage reports that it was removed in EZ 5.5.0.
- `@persist` can still be declared as a user-defined decorator and is not hijacked when the program deliberately shadows the removed built-in.
- The built-in `@db_*` and `@pdf_*` APIs are not added as native C++ builtins.
- SQLite remains available through EZ `lib/sqlite`/`lib/db` modules.

### Compatibility constraints

- Typed FFI `int` means 32-bit signed integer.
- Use `i64` for 64-bit integer parameters.
- Typed FFI unknown type names are rejected.
- Negative integers are accepted for `ptr` arguments.
- Null opaque pointer handles are falsy.
- `.ezc` bytecode is now verified as the `EZC4` format class; old bytecode must be recompiled.
- Range-backed arrays materialize under a 50-million-element cap.
- Model iteration requires a synchronous `iter()` and `next()` implementation.
- Shared iterators serialize `next()` calls.

---

## 7. Testing and quality coverage

Major test groups added or expanded:

- FFI typed return values
- FFI callback throws
- FFI memory safety
- FFI pointer handles
- FFI struct layouts and resource tracking
- FFI namespace/migration behavior
- TCP and UDP networking
- Streaming fetch
- `net_select`
- Empty UDP datagrams
- Async file operations
- Iterator protocol
- Iterator nested control flow
- Iterator range materialization
- Dictionary mutation during iteration
- Async model iterators
- Exception unwind stack balance
- Unicode string edge cases
- Collection edge cases
- Extended decorators
- User-defined decorator shadowing
- Builtin hostile arguments
- Builtin integer overflow
- JSON round trips
- Bytecode verification
- CLI documentation and smoke tests

---

## 8. Commit index

| Commit | Change |
|---|---|
| `b4e92ae` | Validate typed FFI signatures |
| `6b4f425` | Add opaque FFI pointer handles |
| `81b6ef8` | Use native ABI alignment for FFI structs |
| `e9589cd` | Harden FFI callback lifetime and signatures |
| `42cc1da` | Clarify FFI crash guard limits |
| `89601b1` | Track FFI resource ownership and diagnostics |
| `7d7b6b3` | Embed builtin docs and add CLI documentation commands |
| `5259aba` | Improve documentation and user-task/error CLI support |
| `b0df468` | Add CLI smoke tests and improve documentation rendering |
| `7fa2fcc` | Fix FFI test files |
| `90b4c52` | Refactor FFI/memory handling and declaration metadata |
| `285e1c4` | Correct FFI permissions test input |
| `f7152e0` | Unify declaration warnings and `-W` handling |
| `6da50b6` | Add extended declaration attributes |
| `80b63a6` | Add async File I/O and collection builtins |
| `35d9231` | Add TCP/UDP/WebSocket and streaming fetch builtins |
| `b57ccbe` | Add the `lib/net` networking package |
| `573f9fb` | Document networking builtins and package |
| `f1d2892` | Add networking/core handwritten tests |
| `2106b6b` | Add `net_select` future multiplexer |
| `ab62630` | Add net chat server/client examples |
| `6882cb0` | Fix negative pointer arguments |
| `96d47d7` | Add concurrent multi-client `net_select` test coverage |
| `889c2ec` | Fix null opaque pointer handling |
| `8f0c244` | Fix integer struct-field range validation |
| `ca7dfbe` | Implement native FFI function calls |
| `661350b` | Fix managed-block FFI offset checks |
| `68345c5` | Preserve user decorators that shadow built-in attributes |
| `7580a1b` | Preserve `.ezc` experimental metadata |
| `f6f039a` | Add round-trip float formatting |
| `6c75499` | Fix JSON scalar and string handling |
| `a737831` | Fix `round`, `min`, and `max` behavior |
| `2273f76` | Fix event-loop waits and deadlocks |
| `e651d6f` | Fix async File I/O |
| `fa8b33d` | Fix cyclic/deep array flattening |
| `dc90979` | Fix string padding helpers |
| `721713b` | Update documentation |
| `ceab5cc` | Add tests for new functionality |
| `093ba4e` | Fix async File I/O errors |
| `5d67373` | Fix `@removed` test behavior |
| `b8b5127` | Fix async File I/O FFI operations |
| `a918d52` | Fix future cancellation |
| `4af5727` | Fix event-loop lifecycle and builtin registration |
| `8850a35` | Fix native arity and model method detection |
| `e63aed4` | Harden builtins against overflow and casting |
| `d71db84` | Update documentation |
| `a34a6b0` | Fix empty UDP datagrams and net_select callbacks |
| `90bb3d6` | Add UDP/net_select tests |
| `a203b67` | Add lazy iterators and model iteration |
| `ae3e0f1` | Add project-local package support |
| `98a373b` | Fix File binary mode and CRLF handling |
| `f8a55ba` | Optimize native iteration completion |
| `18c8fab` | Cap lazy range materialization |
| `70b3654` | Validate model iterator results |
| `4a4f630` | Serialize shared iterator `next()` calls |
| `bae27ea` | Add async iterator rejection tests |
| `e18b249` | Fix exception unwind stack balance |
| `2475939` | Add exception unwind edge tests |
| `a292e5e` | Add Unicode and collection edge tests |
| `ff9c16a` | Wrap increment/negate arithmetic |
| `3118b08` | Validate FFI memory offsets |
| `5dc5c29` | Fix FFI offset helper placement |
| `68383f1` | Centralize range wrapping |
| `32ac79d` | Retain callback string return values |

---

## 9. Overall assessment

Development after v5.5.1 is dominated by:

1. FFI hardening and native ABI correctness
2. Networking and async I/O
3. Iterator protocol implementation
4. Package locality and bundling
5. VM exception and future correctness
6. Unicode, collection, JSON, and numeric correctness
7. Expanded test and documentation infrastructure

The period is not limited to bug fixes: it introduces a substantial networking stack, a model iteration protocol, project-local package support, typed FFI safety, and expanded declaration metadata.
