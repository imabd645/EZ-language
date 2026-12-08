# EZ v5.5.0 — Release Notes

**Release date:** 2026-12-08

**Release tag:** [`v5.5.0`](https://github.com/imabd645/EZ-language/tree/v5.5.0)

**Version source:** [`src/cli/Version.h`](../src/cli/Version.h)

**Comparison:** [`v5.4.0...v5.5.0`](https://github.com/imabd645/EZ-language/compare/v5.4.0...v5.5.0)

These notes summarize the repository changes included in the v5.5.0 release,
from the v5.4.0 tag through the v5.5.0 release commit.

## Highlights

- Added cooperative cancellation for running tasks and expanded tuple support.
- Added native-library discovery, configurable search paths, and static DLL
  embedding for bundled executables.
- Improved module name resolution, exported-callable checking, inherited
  constructors, and shared global-slot access.
- Improved CLI help and REPL editing, history, completion, reset, and terminal
  behavior.
- Hardened package installation, manifests, lock files, credentials, and
  registry-supplied identifiers.
- Removed the built-in `@persist` decorator and the interpreter's direct
  SQLite link dependency. The EZ `lib/sqlite` module remains available through
  FFI.

## Added

### Language and runtime

- **Tuple interoperability.** Tuples now support `len`, `slice`, `contains`,
  `indexOf`, `join`, `get ... in` iteration, and spread arguments. JSON
  serialization emits tuples as JSON arrays.
- **Stepped ranges.** The range helper accepts a step argument and reports
  invalid step input through the normal error path.
- **Cooperative task cancellation.** `cancel(future)` requests cancellation
  while the worker is running. The VM observes the request at an instruction
  boundary, unwinds the task, runs `finally` cleanup, and reports cancellation
  when the future is awaited.
- **Improved module declarations.** Model and interface names are predeclared
  for module-scope resolution, exported constructors are inherited correctly,
  and exported callable arity is checked.
- **DLL and FFI library search paths.** `os_load_lib` supports repeatable
  `--dll-path` directories and `EZ_DLL_PATH`, plus searching near the script
  and executable. Missing platform extensions can be completed automatically;
  the current working directory is deliberately not searched.
- **Static library bundling.** `ez bundle --static` embeds discoverable native
  libraries in the output executable. `--dll <file>` adds a library
  explicitly, `--dll-path <dir>` adds a discovery directory, and
  `--dynamic` keeps the default runtime-loading behavior.
- **CLI and REPL improvements.** Added command-specific help, clearer usage
  errors and command suggestions, and corrected command-relative arguments
  when global options precede a subcommand. The interactive REPL adds
  line editing, history, completion, terminal-aware prompts/colors,
  `:help`, `:clear`, `:reset`, and `:quit`; legacy `help`, `exit`, and `quit`
  remain supported. `NO_COLOR` disables prompt colors, Ctrl+C cancels the
  current interactive input, and piped sessions do not print prompts or the
  interactive banner.
- **CTest CLI regression coverage.** Added smoke tests for help, shifted
  arguments, errors/suggestions, and piped REPL commands.

### Builtin and value behavior

- Added tuple handling to collection operations and JSON conversion.
- Improved `range` step validation.
- `rand` and `randint` use a 64-bit Mersenne Twister, avoiding Windows
  `RAND_MAX` limitations.
- `min` and `max` preserve integer values and 64-bit precision when their
  inputs are integers.
- Regex match offsets from `re_find` and `re_find_all` are converted from byte
  offsets to UTF-8 character offsets.

## Changed and fixed

### Compiler, VM, and type checking

- Enforced strict module-scope name resolution and fixed latent library
  references that depended on unresolved names.
- Kept local slots on the VM stack so `POP` no longer clears live locals.
- Enabled synchronized shared-global-slot access when concurrent VMs are
  started, while retaining an unlocked fast path before concurrency begins.
- Fixed inherited model constructors and nil default fields.
- Improved type validation for variable declarations and struct defaults.
- Fixed type-checker handling of linked-list-shaped types and arity checking
  for exported callables.
- Prevented invalid constant folding for negative string repetition.
- Aligned runtime truthiness with the language specification for zero and the
  empty string.
- Prevented the signed-integer division/modulo overflow case
  `LLONG_MIN / -1` from causing a `SIGFPE`.
- Added regression checks for malformed `.ezc` bytecode files.

### FFI and package management

- FFI callbacks now preserve return values across threads, and FFI struct
  operations validate types more carefully.
- Registry-supplied identifiers are validated before use in shell operations;
  tar errors are surfaced instead of hidden.
- Package manifests and lock files are written atomically to reduce corruption
  risk.
- Credentials files receive restrictive permissions on Windows and Unix.
- Registration no longer reports a successful login unless the registry
  actually returns a token.
- Lock files record each package's install directory so uninstall removes the
  correct path, including scoped or otherwise remapped packages.
- Package information uses the actual latest version's metadata.
- Tarball creation excludes only the EZ library install directory rather than
  every directory named `lib`.
- Manifest dependency scanning skips JSON string contents and handles nested
  structures; package and bundle dependency discovery share one resolver.
- On Windows, resolved DLLs use `LOAD_WITH_ALTERED_SEARCH_PATH` so sibling
  libraries can be found.

### Diagnostics and docs

- Improved malformed numeric and string-literal diagnostics, including invalid
  exponents, binary/hex digits, integer range, and malformed `\x`/`\u` escapes.
- Expanded documentation for tuple features, native FFI, DLL deployment,
  cancellation, module resolution, and CLI usage.
- Added and expanded regression coverage for tuples, truthiness, string
  repetition, exported constructors/tasks, shared slots, cancellation, range
  steps, malformed bytecode, and runtime edge cases.

## Removed and breaking changes

- **Removed the built-in `@persist` model decorator.** Existing uses of
  `@persist(...)` and the generated `Model.load()` persistence method must be
  replaced with explicit persistence code. Legacy uses now report that the
  decorator was removed in EZ 5.5.0.
- **Truthiness changed.** Integer `0`, float `0.0`, and the empty string `""`
  are now falsy; code that relied on their former truthy behavior must use
  explicit comparisons.
- **Module-scope name resolution is stricter.** Unresolved names in module
  scope that previously passed compilation are now rejected; declare or import
  those names explicitly.
- **Removed SQLite from the interpreter's direct CMake link dependencies.**
  This does not remove SQLite support from EZ programs: the `lib/sqlite`
  module remains and loads a platform SQLite library through FFI; the `lib/db`
  module builds on that library. Applications using those modules must make
  the appropriate SQLite shared library available for their platform.
- Removed the `Test/HandwrittenTests/decorator_60_persist_edge.ez` test that
  covered the deleted decorator.
- No other user-facing language constructs or builtins were identified as
  removed in the v5.4.0-to-v5.5.0 comparison.

## References

- [Changes from v5.4.0 to v5.5.0](https://github.com/imabd645/EZ-language/compare/v5.4.0...v5.5.0)
- [v5.4.0 release notes](release-notes-v5.4.0.md)
- [Changelog](../CHANGELOG.md)
