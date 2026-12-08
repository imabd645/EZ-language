# 🔌 Native FFI (Foreign Function Interface)

EZ provides a raw, highly capable Foreign Function Interface (FFI). It allows you to dynamically load system libraries (`.dll`, `.so`, `.dylib`), allocate memory, execute arbitrary C ABI functions, and define C-compatible structs. 

> **Security Note:** The FFI grants raw memory access. It is disabled under
> `--safe` unless `--allow-ffi` is explicitly granted. Crash guards are not a
> sandbox and do not make untrusted native libraries safe.

---

## 1. Loading Libraries & Finding Functions

Use `os_load_lib` to dynamically load a shared library into the VM process, and `os_get_func` to locate a function pointer.

```ez
// 1. Load the library (Windows example)
user32 = os_load_lib("user32.dll")

// Use opaque handles instead of passing raw numeric addresses
user32Ptr = os_pointer(user32)
msgBox = os_pointer(os_get_func(user32Ptr, "MessageBoxA"))

// 3. Free the library when done
os_free_lib(user32Ptr)
```

`os_load_lib`, `os_get_func`, and `os_alloc` keep returning numeric addresses
for compatibility. `os_pointer(address)` wraps one as an opaque pointer handle;
FFI functions that accept pointer arguments accept either form.
`os_pointer_address(ptr)` explicitly converts a handle back to its numeric
address. `os_pointer_add(ptr, byteOffset)` returns a handle adjusted by a signed
byte offset and reports address overflow or underflow.
Memory accessors, struct unpacking, `os_buffer_from_ptr`, library/function
handles, and native function pointers accept opaque handles as well as legacy
numeric addresses. `os_struct_pack` accepts a handle for a `ptr` field. Handles
do not own or validate the pointed-to memory; invalid addresses remain unsafe.

Every successful `os_load_lib` call owns one loader reference and must be paired
with `os_free_lib`. Releasing a handle not returned by `os_load_lib`, or
releasing the same reference twice, reports a runtime error. Multiple loads of
the same library are tracked as separate references. Unload only after native
calls using the library and its function pointers have finished.

`os_ffi_resource_stats()` returns a dictionary with `allocations`,
`allocated_bytes`, `libraries`, `library_references`, `callbacks`, and
`active_callbacks` counts. Allocation values cover tracked `os_alloc` blocks;
library values cover successful `os_load_lib` calls. The counters are diagnostic
only: resources are not automatically freed, and native pointers not created by
these FFI APIs are not included. Each registry is read under its own lock, so
concurrent resource changes may occur between fields.

### Where `os_load_lib` looks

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

## 2. Calling Functions (`os_call` & `os_call_sig`)

The FFI cannot infer a C function's signature from an address. `os_call` preserves
the legacy integer/pointer-slot calling convention; use `os_call_sig` or
`os_call_sig_arr` when the native function has typed parameters.

### Basic Inference (`os_call`)
```ez
// Signature: os_call(funcPtr, returnType, ...args)
result = os_call(msgBox, "int", 0, "Hello from EZ!", "FFI Dialog", 0)
```

### Explicit Signatures (`os_call_sig`)

The signature array must contain one recognized type name per argument, and the
number of values must match it exactly. Integer types are range-checked instead
of silently truncated. `int` in an argument signature means a C signed 32-bit
integer; use `i64` for a signed 64-bit integer. `float`/`double`/`f64` mean a
64-bit double, and `f32` means a 32-bit float. `ptr` accepts an opaque pointer
handle, numeric address, string, buffer, or `nil`; `string` requires a string
and passes its temporary NUL-terminated storage for the duration of the call.

Return types support `void`, `i8`, `u8`, `i16`, `u16`, `i32`, `u32`, `i64`,
`u64`, `ptr`, `string`, `f32`, `float`, `double`, and `f64`. For backwards
compatibility, return type `int` continues to mean a signed 64-bit result;
declare a C `int` return as `i32`.

```ez
// Signature: os_call_sig(funcPtr, returnType, [argTypes...], ...args)
result = os_call_sig(msgBox, "i32", ["ptr", "string", "string", "u32"], 0, "Hello", "Title", 0)
```

Prefer the actual C widths in typed signatures, for example
`["ptr", "i32", "i64"]` for `(void*, int32_t, int64_t)`. Unsupported type names,
wrong argument counts, incompatible values, and values outside the declared
integer range are reported as runtime errors before the native function is
called.

---

## 3. Raw Memory Allocation (`os_alloc` & `os_free`)

You can allocate raw bytes on the C-heap. EZ will return the memory address as
an integer; wrap it with `os_pointer()` to use an opaque handle. Memory allocated
this way is **not** garbage collected—you must manually free it.

```ez
// Allocate 1024 bytes
address = os_alloc(1024)
ptr = os_pointer(address)

// ... use the memory ...

// Free it
os_free(ptr)
```

---

## 4. Reading and Writing Memory

EZ provides a complete suite of typed memory access functions. 
The memory operations use platform crash guards (`SAFE_MEMORY_OP`) and report
an access fault as a catchable `FFI memory access violation` when the guard can
recover.

### Protection boundaries

- `os_alloc` blocks are bounds-checked when an access starts inside a tracked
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
*   `os_read_uint64(ptr, offset)` / `os_write_uint64(ptr, offset, val)`
*   `os_read_int64(ptr, offset)` / `os_write_int64(ptr, offset, val)`
*   `os_read_uint32(ptr, offset)` / `os_write_uint32(ptr, offset, val)`
*   `os_read_int32(ptr, offset)` / `os_write_int32(ptr, offset, val)`
*   `os_read_uint16(ptr, offset)` / `os_write_uint16(ptr, offset, val)`
*   `os_read_int16(ptr, offset)` / `os_write_int16(ptr, offset, val)`
*   `os_read_byte(ptr, offset)` / `os_write_byte(ptr, offset, val)`

### Floating Point Access
*   `os_read_float(ptr, offset)` / `os_write_float(ptr, offset, val)`
*   `os_read_double(ptr, offset)` / `os_write_double(ptr, offset, val)`

### String Access
*   `os_read_string_ptr(ptr)`: Reads a null-terminated UTF-8 string starting at `ptr`.
*   `os_read_string_ptr_n(ptr, length)`: Reads up to `length` bytes (stops at NUL).
*   `os_write_string(ptr, offset, "text")`: Writes string bytes (plus null terminator).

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
buffer = os_struct_pack(layout, [42, 3.14, 9000000])

// Unpack bytes back into an array
values = os_struct_unpack(layout, buffer)
out values[0] // 42
```

Use `os_struct_alloc(layout)` to allocate a zeroed byte `Buffer` sized for that exact struct layout.

---

## 6. FFI Callbacks

Sometimes C code needs to execute an EZ task (e.g., GUI event loops, hooks). You can wrap an EZ task into a raw C function pointer.

```ez
task myCallback(hwnd, msg, wparam, lparam) {
    out "Received message: " + msg
    give 0
}

// Wrap the task: os_ffi_create_callback(sigArray, returnType, fn)
c_ptr = os_ffi_create_callback(["ptr", "u32", "ptr", "ptr"], "int", myCallback)

// Pass c_ptr to C libraries...

// Clean up when done to prevent memory leaks
os_ffi_free_callback(c_ptr)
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
invocation finishes, retry `os_ffi_free_callback`. The callback cannot free
itself while running.
