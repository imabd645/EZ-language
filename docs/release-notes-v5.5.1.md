# EZ v5.5.1 — Release Notes

**Release date:** 2026-12-08

**Release tag:** [`v5.5.1`](https://github.com/imabd645/EZ-language/tree/v5.5.1)

**Version source:** [`src/cli/Version.h`](../src/cli/Version.h)

**Comparison:** [`v5.5.0...v5.5.1`](https://github.com/imabd645/EZ-language/compare/v5.5.0...v5.5.1)

This patch release addresses runtime performance, cancellation ordering, and
diagnostic clarity discovered after v5.5.0.

## Fixed and improved

- **Global-slot performance.** Single-threaded VM execution now uses an
  unlocked global-slot fast path. Slot synchronization is enabled before
  concurrent VM work is started or scheduled, including spawned tasks, timers,
  async tasks, awaited resumptions, and FFI callbacks.
- **Cancellation completion ordering.** Cancelling a VM-backed task requests
  cooperative unwinding but does not complete its future immediately. Awaiters
  are resumed only after the task finishes unwinding and its `finally` cleanup
  has run. Non-VM operation futures retain immediate cancellation behavior.
- **Removed `@persist` diagnostic.** Legacy uses now explain that the decorator
  was removed in EZ 5.5.0 and recommend explicit persistence code. A
  user-defined decorator named `persist` can still replace the diagnostic
  fallback.
- **Breaking-change documentation.** The v5.5.0 notes now explicitly identify
  `0`, `0.0`, and `""` becoming falsy, along with stricter module-scope name
  resolution, as breaking changes.

## Compatibility

No additional source-level breaking changes are introduced by v5.5.1.
