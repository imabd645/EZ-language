# Changelog

All notable changes to EZ will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/) once a stable 1.0 API is declared.
Until then, minor versions may include breaking changes.

## [Unreleased]

### Added
- `--dll-path <dir>` (repeatable) and the `EZ_DLL_PATH` environment variable:
  extra directories searched by `os_load_lib` before the system loader
- `os_load_lib` now also searches the script's directory, the interpreter's
  directory, and a `dlls/` folder in each; a missing extension is completed
- `ez bundle --static` embeds the native libraries a program loads (found by
  scanning string literals, plus any `--dll <file>`) in the executable;
  `--dynamic` (the default) leaves them to be found at run time
- `ez bundle --dll-path <dir>` searches `<dir>` at bundle time and bakes it
  into the executable as a run-time search directory

### Changed
- On Windows a resolved library path is loaded with
  `LOAD_WITH_ALTERED_SEARCH_PATH`, so its sibling DLLs are found

## [5.4.0] - 2026-11-16

### Added
- `argv` and `scriptName` globals for command-line argument access
- Enum support with auto-numbering, explicit values, and decorators
- Comprehensive fault-handling tests in the VM

### Changed
- Improved cross-platform support and error handling in `src/`
- Enhanced database library symbol resolution
- Unified `build.bat` and `build_cmake.bat` around the canonical CMake
  configuration and documented the current deployment layout

### Fixed
- SQLite FFI probe step no longer causes CI job failures on some environments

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

[Unreleased]: https://github.com/imabd645/EZ-language/compare/v5.4.0...main
[5.4.0]: https://github.com/imabd645/EZ-language/compare/v5.3.0...v5.4.0
[5.3.0]: https://github.com/imabd645/EZ-language/releases/tag/v5.3.0
[4.0.0]: https://github.com/imabd645/EZ-language/releases/tag/v4.0.0
