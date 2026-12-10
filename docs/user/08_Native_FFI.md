# 🔌 Native FFI (Foreign Function Interface)

EZ provides a raw, highly capable Foreign Function Interface (FFI). It allows you to dynamically load system libraries (`.dll`, `.so`, `.dylib`), allocate memory, execute arbitrary C ABI functions, and define C-compatible structs. 

> **Security Note:** The FFI grants raw memory access. It is disabled under
> `--safe` unless `--allow-ffi` is explicitly granted. Crash guards are not a
> sandbox and do not make untrusted native libraries safe.

## Preferred namespaced API

New code should use the `FFI` namespaces rather than top-level `os_*` names.
The old names remain as compatibility aliases and print one deprecation warning
per called alias per process. They are planned for removal in a future release.

| Namespace | Members |
|---|---|
| `FFI.Memory` | `pointer`, `pointerAddress`, `pointerAdd`, `alloc`, `free`, `readUInt64`, `readInt64`, `writeUInt64`, `writeInt64`, `readUInt32`, `readInt32`, `writeUInt32`, `writeInt32`, `readUInt16`, `readInt16`, `writeUInt16`, `writeInt16`, `readFloat32`, `writeFloat32`, `readFloat64`, `writeFloat64`, `readFloat`, `writeFloat`, `readDouble`, `writeDouble`, `readByte`, `writeByte`, `readString`, `readStringN`, `writeString` |
| `FFI.Library` | `load`, `free`, `getFunction` |
| `FFI.Call` | `call`, `callTyped`, `callTypedArray` |
| `FFI.Struct` | `alloc`, `pack`, `unpack` |
| `FFI.Callback` | `proxyWndProc`, `create`, `free`, `isCallback` |
| `FFI.Diagnostics` | `resourceStats` |
| `Buffer` | `fromPointer`, `address` |

```ez
library = FFI.Library.load("user32.dll")
symbol = FFI.Library.getFunction(library, "MessageBoxA")
result = FFI.Call.callTyped(symbol, "i32", ["ptr", "string", "string", "u32"],
                            0, "Hello", "Title", 0)
FFI.Library.free(library)
```

The namespaced functions preserve the existing signatures and behavior. In
particular, `FFI.Memory.alloc` and `FFI.Library.load` still return numeric
addresses for compatibility; use `FFI.Memory.pointer(...)` for an opaque handle.

## Declaration attributes

EZ declarations can opt into call-time metadata using the existing decorator
syntax:

```ez
@deprecated("Use replacementTask instead")
task oldTask() { give replacementTask() }

@unsafe("reads raw process memory")
task readNativeMemory() { ... }

@unstable("signature may change")
task experimentalApi() { ... }

@platform("windows")
task windowsOnlyApi() { ... }
```

`@deprecated`, `@unsafe`, and `@unstable` emit a warning once when the
decorated declaration is first called. `@platform(name)` warns on calls made
from a different platform but does not block execution. Supported platform
names match `os()` (`windows`, `macos`, `linux`, or `posix`). These annotations
are warnings, not security boundaries.

---

## 1. Loading Libraries & Finding Functions

Use `FFI.Library.load` to dynamically load a shared library into the VM process, and `FFI.Library.getFunction` to locate a function pointer.

```ez
// 1. Load the library (Windows example)
user32 = FFI.Library.load("user32.dll")

// Use opaque handles instead of passing raw numeric addresses
user32Ptr = FFI.Memory.pointer(user32)
msgBox = FFI.Memory.pointer(FFI.Library.getFunction(user32Ptr, "MessageBoxA"))

// 3. Free the library when done
FFI.Library.free(user32Ptr)
```

`FFI.Library.load`, `FFI.Library.getFunction`, and `FFI.Memory.alloc` keep returning numeric addresses
for compatibility. `FFI.Memory.pointer(address)` wraps one as an opaque pointer handle;
FFI functions that accept pointer arguments accept either form.
`FFI.Memory.pointerAddress(ptr)` explicitly converts a handle back to its numeric
address. `FFI.Memory.pointerAdd(ptr, byteOffset)` returns a handle adjusted by a signed
byte offset and reports address overflow or underflow.
Memory accessors, struct unpacking, `Buffer.fromPointer`, library/function
handles, and native function pointers accept opaque handles as well as legacy
numeric addresses. `FFI.Struct.pack` accepts a handle for a `ptr` field. Handles
do not own or validate the pointed-to memory; invalid addresses remain unsafe.
A handle whose address is `0` is falsy, so `when ptr { ... }` tests for a null
pointer; any other handle is truthy.

Every successful `FFI.Library.load` call owns one loader reference and must be paired
with `FFI.Library.free`. Releasing a handle not returned by `FFI.Library.load`, or
releasing the same reference twice, reports a runtime error. Multiple loads of
the same library are tracked as separate references. Unload only after native
calls using the library and its function pointers have finished.

`FFI.Diagnostics.resourceStats()` returns a dictionary with `allocations`,
`allocated_bytes`, `libraries`, `library_references`, `callbacks`, and
`active_callbacks` counts. Allocation values cover tracked `FFI.Memory.alloc` blocks;
library values cover successful `FFI.Library.load` calls. The counters are diagnostic
only: resources are not automatically freed, and native pointers not created by
these FFI APIs are not included. Each registry is read under its own lock, so
concurrent resource changes may occur between fields.

### Where `FFI.Library.load` looks

For a bare name such as `"mylib.dll"` the search order is:

1. `--dll-path <dir>` (repeatable; also `--dll-path=<dir>`), in the order given
2. `EZ_DLL_PATH` (`;`-separated on Windows, `:` elsewhere)
3. libraries embedded in the executable by `ez bundle --static`
4. the script's directory and its `dlls/` folder
5. the `ez` executable's directory and its `dlls/` folder
6. the name unchanged, so the OS rules apply (System32, `PATH`, `ld.so`)

The current directory is intentionally not searched. An absolute path is used
as written. A name with no library extension gets `.dll` / `.so` / `.dylib`.

```
ez --dll-path C:\libs app.ez
set EZ_DLL_PATH=C:\libs;D:\more && ez app.ez
```

### Bundling and native libraries

`ez bundle` offers two modes for the libraries a program loads:

| Flag | Behaviour |
|------|-----------|
| `--dynamic` (default) | Nothing is embedded. The exe finds libraries at run time using the order above. |
| `--static` | Every library the program names that exists on disk is embedded in the exe. |

```
ez bundle app.ez app.exe --static                       # embed what is found
ez bundle app.ez app.exe --static --dll extra.dll       # also embed extra.dll
ez bundle app.ez app.exe --dll-path C:\libs --static    # look in C:\libs while bundling
ez bundle app.ez app.exe --dynamic --dll-path libs      # ship libs\ beside the exe
```

Libraries are discovered by scanning every string literal in the program and
its packed dependencies that ends in `.dll`, `.so` or `.dylib` (this also
catches fallback lists like `["sqlite3.dll", "winsqlite3.dll"]`). Names found
nowhere are treated as system libraries (`user32.dll`) and left to the OS.
Libraries whose names are built at run time are not detected; add them with
`--dll <file>`, which implies `--static`.

Embedded libraries are extracted on first use to
`<temp>/ez-dll-<content hash>/` and reused by later runs. They are extracted
together, so an embedded DLL can depend on another embedded DLL.

`--dll-path` given to `ez bundle` is also stored in the exe as a run-time
search directory; relative entries are resolved against the exe's own folder.
A bundled program owns its whole command line, so `--dll-path` cannot be
passed to it at run time: use `EZ_DLL_PATH`.

---

## 2. Calling Functions (`FFI.Call.call` & `FFI.Call.callTyped`)

The FFI cannot infer a C function's signature from an address. `FFI.Call.call` preserves
the legacy integer/pointer-slot calling convention; use `FFI.Call.callTyped` or
`FFI.Call.callTypedArray` when the native function has typed parameters.

### Basic Inference (`FFI.Call.call`)
```ez
// Signature: FFI.Call.call(funcPtr, returnType, ...args)
result = FFI.Call.call(msgBox, "int", 0, "Hello from EZ!", "FFI Dialog", 0)
```

### Explicit Signatures (`FFI.Call.callTyped`)

The signature array must contain one recognized type name per argument, and the
number of values must match it exactly. Integer types are range-checked instead
of silently truncated, and a float is accepted for an integer type only when it
is a whole number (`2.0` is accepted, `1.5` is rejected). `int` in an argument signature means a C signed 32-bit
integer; use `i64` for a signed 64-bit integer. `float`/`double`/`f64` mean a
64-bit double, and `f32` means a 32-bit float. `ptr` accepts an opaque pointer
handle, numeric address (negative integers wrap to the matching address, so
`-1` passes `(void*)-1`), string, buffer, or `nil`; `string` requires a string
and passes its temporary NUL-terminated storage for the duration of the call.

Return types support `void`, `i8`, `u8`, `i16`, `u16`, `i32`, `u32`, `i64`,
`u64`, `ptr`, `string`, `f32`, `float`, `double`, and `f64`. For backwards
compatibility, return type `int` continues to mean a signed 64-bit result;
declare a C `int` return as `i32`.

```ez
// Signature: FFI.Call.callTyped(funcPtr, returnType, [argTypes...], ...args)
result = FFI.Call.callTyped(msgBox, "i32", ["ptr", "string", "string", "u32"], 0, "Hello", "Title", 0)
```

Prefer the actual C widths in typed signatures, for example
`["ptr", "i32", "i64"]` for `(void*, int32_t, int64_t)`. Unsupported type names,
wrong argument counts, incompatible values, and values outside the declared
integer range are reported as runtime errors before the native function is
called.

---

## 3. Raw Memory Allocation (`FFI.Memory.alloc` & `FFI.Memory.free`)

You can allocate raw bytes on the C-heap. EZ will return the memory address as
an integer; wrap it with `FFI.Memory.pointer()` to use an opaque handle. Memory allocated
this way is **not** garbage collected—you must manually free it.

```ez
// Allocate 1024 bytes
address = FFI.Memory.alloc(1024)
ptr = FFI.Memory.pointer(address)

// ... use the memory ...

// Free it
FFI.Memory.free(ptr)
```

---

## 4. Reading and Writing Memory

EZ provides a complete suite of typed memory access functions. 
The memory operations use platform crash guards (`SAFE_MEMORY_OP`) and report
an access fault as a catchable `FFI memory access violation` when the guard can
recover.

### Protection boundaries

- `FFI.Memory.alloc` blocks are bounds-checked when an access starts inside a tracked
  block. An access that crosses that block's end is rejected. Other addresses,
  including pointers returned by native libraries, are not bounds-checked.
- Crash guards can recover from access violations or memory faults that occur
  during guarded FFI calls and memory operations. They cannot detect writes
  that corrupt memory without faulting, nor contain a native function that
  exits, hangs, deadlocks, corrupts unrelated state, or otherwise damages the
  process.
- POSIX builds install process-wide `SIGSEGV` and `SIGBUS` handlers for these
  guards. A fault outside an active guarded operation is re-raised with the
  default handler; this is not process isolation and may affect embedders that
  manage those signals themselves.
- The FFI runs in the interpreter process. Use only trusted native libraries;
  isolating untrusted native code requires a separate process.

### Integer Access
*   `FFI.Memory.readUInt64(ptr, offset)` / `FFI.Memory.writeUInt64(ptr, offset, val)`
*   `FFI.Memory.readInt64(ptr, offset)` / `FFI.Memory.writeInt64(ptr, offset, val)`
*   `FFI.Memory.readUInt32(ptr, offset)` / `FFI.Memory.writeUInt32(ptr, offset, val)`
*   `FFI.Memory.readInt32(ptr, offset)` / `FFI.Memory.writeInt32(ptr, offset, val)`
*   `FFI.Memory.readUInt16(ptr, offset)` / `FFI.Memory.writeUInt16(ptr, offset, val)`
*   `FFI.Memory.readInt16(ptr, offset)` / `FFI.Memory.writeInt16(ptr, offset, val)`
*   `FFI.Memory.readByte(ptr, offset)` / `FFI.Memory.writeByte(ptr, offset, val)`

### Floating Point Access
*   `FFI.Memory.readFloat(ptr, offset)` / `FFI.Memory.writeFloat(ptr, offset, val)`
*   `FFI.Memory.readDouble(ptr, offset)` / `FFI.Memory.writeDouble(ptr, offset, val)`

### String Access
*   `FFI.Memory.readString(ptr)`: Reads a null-terminated UTF-8 string starting at `ptr`.
*   `FFI.Memory.readStringN(ptr, length)`: Reads up to `length` bytes (stops at NUL).
*   `FFI.Memory.writeString(ptr, offset, "text")`: Writes string bytes (plus null terminator).

---

## 5. C Structs

Working with raw offsets is tedious. EZ provides a struct packer/unpacker using
arrays of field type names (`i8`, `u8`, `i16`, `u16`, `i32`, `u32`, `f32`,
`i64`, `u64`, `f64`, `ptr`). Field sizes and alignments use the running
platform's native C types (`ptr` uses `sizeof(void*)` / `alignof(void*)`), and
the layout applies the host's natural C padding rules. This matches the target
ABI rather than assuming every pointer and 64-bit integer has eight-byte
alignment. Field access uses byte copies, so a struct at an unaligned base
address can be unpacked without alignment-dependent typed loads. Custom packed
layouts (`#pragma pack`, `__attribute__((packed)`) are not modeled.

```ez
// Pack values into a byte buffer
layout = ["i32", "f32", "i64"]
buffer = FFI.Struct.pack(layout, [42, 3.14, 9000000])

// Unpack bytes back into an array
values = FFI.Struct.unpack(layout, buffer)
out values[0] // 42
```

Use `FFI.Struct.alloc(layout)` to allocate a zeroed byte `Buffer` sized for that exact struct layout.

---

## 6. FFI Callbacks

Sometimes C code needs to execute an EZ task (e.g., GUI event loops, hooks). You can wrap an EZ task into a raw C function pointer.

```ez
task myCallback(hwnd, msg, wparam, lparam) {
    out "Received message: " + msg
    give 0
}

// Wrap the task: FFI.Callback.create(sigArray, returnType, fn)
c_ptr = FFI.Callback.create(["ptr", "u32", "ptr", "ptr"], "int", myCallback)

// Pass c_ptr to C libraries...

// Clean up when done to prevent memory leaks
FFI.Callback.free(c_ptr)
```

Callback signatures must use recognized types: `void` (return only),
`i8`/`u8`, `i16`/`u16`,
`i32`/`u32`, `i64`/`u64`, `f32`/`f64` (`float`/`double` aliases), `ptr`, or
`string`; `int` is a C signed 32-bit integer. Pointer arguments received by the
EZ callback remain numeric for compatibility, while a callback returning `ptr`
may return either a numeric address or an opaque pointer handle.

Before freeing a callback, first unregister it from the native library and
ensure no native thread can start another invocation. Freeing while a callback
is executing reports an error instead of releasing the live closure; after the
invocation finishes, retry `FFI.Callback.free`. The callback cannot free
itself while running.
