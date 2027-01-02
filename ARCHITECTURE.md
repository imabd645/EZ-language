# EZ Language Architecture

## Overview

EZ is a high-level, dynamically-typed programming language with a stack-based bytecode VM, built-in concurrency support, and native FFI capabilities. It compiles source code to bytecode which is executed by a virtual machine with cycle-detecting garbage collection.

## Execution Pipeline

```
Source (.ez) → Lexer → Parser → AST → Optional type checker → Bytecode Compiler → Bytecode → VM Execution → Runtime/Builtins/FFI
```

1. **Lexer** (`src/lexer/Lexer.cpp`): Tokenizes source code into tokens
2. **Parser** (`src/parser/Parser.cpp`): Generates Abstract Syntax Tree (AST) from tokens
3. **Bytecode Compiler** (`src/compiler/BytecodeCompiler.cpp`): Compiles AST to bytecode chunks
4. **VM** (`src/vm/BytecodeVMExecute.cpp`): Stack-based interpreter executing bytecode
5. **Runtime** (`src/runtime/RuntimeContext.h`): Central interface for execution context, error handling, and global state

## Module Breakdown

### Core VM (`src/vm/`)

**BytecodeVM.h/cpp** - Main virtual machine implementation
- Stack-based execution with configurable stack size (default 256KB)
- Call frames with up to 512 nested calls
- Computed goto dispatch (GCC) or switch statement (MSVC)
- Exception handling with try/catch/finally blocks
- Upvalue management for closures

**BytecodeVMExecute.cpp** - Execution loop
- 109 opcodes including: LOAD_CONST, CALL, RETURN, INDEX_GET, MAKE_ARRAY, etc.
- Hot-path optimizations for arithmetic and comparisons
- Thread-local string interning pool

**BytecodeVMObjects.cpp** - Object instantiation and method dispatch
- Class instantiation with inheritance
- Method binding and super calls
- Property access with visibility controls

### Value System (`src/runtime/Value.h`)

The `Value` type is a `std::variant` supporting 23 distinct types:

- **Primitives**: NIL, BOOL, NUMBER (double), INTEGER (long long)
- **Strings**: STRING (std::shared_ptr<std::string>), SHORT_STRING (14-byte inline), CONCAT_STRING (lazy concatenation)
- **Collections**: ARRAY, DICTIONARY, TUPLE
- **Functions**: FUNCTION (EZ bytecode), NATIVE_FUNCTION (C++ lambda), CLOSURE_VAL, BOUND_METHOD
- **OOP**: CLASS, INSTANCE, INTERFACE, SUPER
- **Concurrency**: FUTURE, MUTEX, ATOMIC, CHANNEL
- **FFI**: BUFFER

**Type checking**: O(1) via index lookup table mapping variant index to enum
**String optimization**: Short strings (≤14 chars) stored inline, longer strings use shared_ptr
**Concatenation**: Lazy EZConcatString for efficient string building

### Memory Management (`src/gc/CycleCollector.h`)

**Algorithm**: Bacon & Rajan (2001) reference-count adjustment
- The collector infers reachability from adjusted reference counts without scanning a root set.
- With multiple active VM threads, it requests a cooperative safepoint before inspecting shared objects. If another thread cannot park in time, collection is deferred.
- Works alongside `shared_ptr` refcounting
- Detects and breaks reference cycles that would otherwise leak

**Phases**:
1. Purge expired weak_ptrs (naturally freed objects)
2. Build candidate snapshot with adjusted reference counts
3. Flood-fill from externally-reachable candidates (adjustedRC > 0)
4. Break outgoing references on garbage objects

**Configuration**:
- Minor collection starts at 2,000 young objects by default.
- Major collection starts at 10,000 older objects by default. The threshold grows with the surviving heap.
- Can be disabled/enabled via `gc_disable()`/`gc_enable()`

### Concurrency Model (`src/eventloop/EventLoop.h`, `src/runtime/EZFuture.h`)

**Event Loop**: libuv-based singleton for async I/O
- Cross-thread task queuing via `pushTask()`
- Reference counting to prevent premature exit
- Integrates with libuv timers and async handles

**Futures**: Windows Event-based synchronization
- `EZFuture` wraps Windows `HANDLE` (Event)
- Supports `wait()`, `get()`, `cancel()`
- Used by `spawn()`, `fetch()`, `waitAsync()`

**Threading**:
- `spawn()` creates native C++ threads with isolated VM instances
- Upvalue closure before thread spawn to avoid dangling stack pointers
- Shared `Environment` for global state across threads
- Atomic operations via `std::atomic` for `Atomic` class

**Primitives**:
- `mutex()` / `lock()` - RAII mutex locking
- `wait()` - Synchronous sleep
- `waitAsync()` - Asynchronous timer via libuv
- `Atomic` class - Atomic integer operations
- `Channel` class - Thread-safe queue with condition variables

### FFI Layer (`src/builtins/FFI/`)

**File layout** — split by concern; each group registers its own builtins:

| File | Contents |
|---|---|
| `FFI.cpp` | `registerFFIBuiltins()` — calls the four group registrars |
| `FFI_Internal.h` | Shared plumbing only: allocation registry, bounds check, crash-guard macros, group registrar declarations |
| `FFI_Support.cpp` | Allocation registry, `ffiBoundsCheck`, vectored exception handler |
| `FFI_Memory.cpp` | `os_alloc`/`os_free` and every `os_read_*`/`os_write_*` (27 builtins) |
| `FFI_Call.cpp` | `os_load_lib`, `os_get_func`, `os_call`, `os_call_sig`, `os_call_sig_arr` |
| `FFI_Callback.cpp` | libffi closures for EZ callbacks, proxy WndProc |
| `FFI_Struct.cpp` | Struct layout, pack, unpack |

Anything used by only one file keeps `static` linkage there; `FFI_Internal.h`
carries just what genuinely crosses a file boundary.

**libffi Integration**:
- Dynamic foreign function calls with type signatures
- Support for int, float, double, string, pointer types
- Callback registration from EZ to native code

**Windows-Specific Features**:
- Structured Exception Handling (SEH) for crash protection
- Vectored exception handlers for non-MSVC compilers
- Memory access validation via `SAFE_MEMORY_OP` macro
- Proxy window procedure for GUI interop

**Memory Operations**:
- `os_alloc()` / `os_free()` - Native heap allocation
- `os_read_*` / `os_write_*` - Typed memory access (int8-64, float32-64)
- `os_buffer_from_ptr()` / `os_buffer_addr()` - Buffer/pointer conversion

**DLL Loading**:
- `os_load_lib()` - LoadLibraryA wrapper
- `os_get_func()` - GetProcAddress wrapper
- `os_call()` / `os_call_sig()` - Function invocation

### Parser & Compiler

**Parser** (`src/parser/Parser.cpp`): Recursive descent with precedence climbing
- Supports: if/when, while/repeat, for-each, try/catch, async/task
- OOP: classes, interfaces, structs, inheritance, super calls
- Functions: lambdas, closures, variadic functions, default parameters
- Modules: `use` statements with ezlib path resolution

**Compiler** (`src/compiler/BytecodeCompiler.cpp`): AST to bytecode
- Constant pooling
- Global slot optimization (Issue C)
- Closure upvalue tracking
- Tail call optimization (`TAIL_CALL` opcode)

### Builtin Subsystems

**IO** (`src/builtins/io/IO.cpp`, `src/builtins/io/File.cpp`): File I/O
- `print()`, `input()`, `readFile()`, `writeFile()`, `readLines()`

**Math** (`src/builtins/math/Math.cpp`): Basic math functions
- `floor()`, `ceil()`, `abs()`, `sqrt()`, `pow()`, `rand()`, `randint()`, `round()`, `min()`, `max()`

**String** (`src/builtins/string/String.cpp`, `src/builtins/string/Regex.cpp`): String manipulation
- `substr()`, `split()`, `join()`, `upper()`, `lower()`, `trim()`, `replace()`
- Regex: `reMatch()`, `reSearch()`, `reReplace()`
- Encoding: `hex_to_bytes()`, `b64url_encode()`, `b64url_decode()`

**Data** (`src/builtins/data/Array.cpp`, `src/builtins/data/Dict.cpp`, `src/builtins/data/FP.cpp`, `src/builtins/data/JSON.cpp`): Collection operations
- `len()`, `push()`, `pop()`, `keys()`, `values()`, `map()`, `filter()`, `reduce()`
- JSON: `parse_json()`, `to_json()`

**Concurrency** (`src/builtins/core/Concurrency.cpp`):
- `mutex()`, `lock()`, `wait()`, `waitAsync()`, `spawn()`, `await()`, `cancel()`
- Classes: `Atomic`, `Channel`

**Buffer** (`src/builtins/buffer/Buffer.cpp`):
- `buffer()`, `buf_size()`, `buf_fill()`, `buf_copy()`, `buf_to_str()`

**GC** (`src/builtins/core/GC.cpp`):
- `gc_disable()`, `gc_enable()`, `gc_collect()`, `gc_set_thresholds()`, `exit()`, `clock()`

**Console** (`src/builtins/io/Console.cpp`): Windows console
- `clear()`, `color()`, `reset()`, `gotoxy()`, `getch()`

**Net** (`src/builtins/net/Net.cpp`): HTTP via libcurl
- `url_encode()`, `url_decode()`, `http_get()`, `http_post()`, `fetch()`

**HTTP** (`src/builtins/net/Http.cpp`): HTTP parsing
- `http_parse_request()`

**Core** (`src/builtins/core/Core.cpp`):
- `panic()`

## Object Model

### Classes and Instances

**EZClass** (`src/runtime/objects/EZClass.h`):
- Method dictionary with visibility flags
- Inheritance via parent pointer
- Shape-based property layout optimization

**EZInstance** (`src/runtime/objects/EZInstance.h`):
- Property dictionary
- Class reference
- Method binding via bound methods

**Interfaces** (`src/runtime/objects/EZInterface.h`):
- Contract-only type checking
- No implementation, only method signatures

### Closures and Upvalues

**EZClosure** (`src/runtime/objects/EZClosure.h`):
- Captures function and upvalue chain
- Used for nested functions and lambdas

**UpvalueObj** (`src/runtime/objects/EZUpvalue.h`):
- Represents a captured variable
- Can be open (pointing to stack) or closed (copied value)
- Linked list for efficient closure management

## Platform Constraints

### Windows-Only Features

The GUI framework is the only component of EZ that is currently Windows-only:

1. **GUI**: Native Windows GUI integration requires the Win32 API.

### Platform-Specific Code Locations

- `src/builtins/FFI/`: Extensive `#ifdef _WIN32` and `#ifdef _MSC_VER`
- `src/builtins/net/Net.cpp`: Winsock2 and libcurl integration
- `src/eventloop/EventLoop.h`: Windows macro undefs for libuv compatibility
- `src/vm/BytecodeVM.cpp`: Windows console color support
- `src/compiler/BytecodeCompilerStmt.cpp`: Platform-specific ezlib paths

## Build System

### Canonical Build: CMake

**Commands**: `build.bat` or `build_cmake.bat`

Both batch files are compatibility entry points to the same CMake
configuration. The source list and linker configuration live only in
`CMakeLists.txt`.

- CMake 3.10+ required
- C++17 standard
- Release target baseline: `x86-64-v2`
- Release optimization: `-O3 -funroll-loops -fasynchronous-unwind-tables`
- Output: `build\ez.exe` and `build\lib\`
- Override the compiler prefix with `MSYS2_PREFIX`
- Use `EZ_ARCH=native` only for local, undistributed builds

### Dependencies

**Core Libraries**:
- libffi - Foreign function interface
- libuv - Async I/O event loop
- libcurl - HTTP client
- sqlite3 - Database (linked but usage unclear)

The `dlls/` directory is retained for dynamically linked distributions and
development environments. The current Windows release configuration statically
links the C++ runtime and bundled third-party libraries where available.

## Known Constraints and Tradeoffs

1. **GUI is Windows-Only**: No Unix/Linux support for native GUI features.
2. **Static Linking**: Large executable size due to static linking
3. **No JIT**: Interpreted bytecode only, no JIT compilation
4. **Single-Threaded VM**: Each VM instance must run on its owning thread; cross-thread calls marshal through EventLoop
5. **Cycle collection**: Reference counting is supplemented by Bacon-Rajan
   cycle detection; collection can be disabled and this is not a tracing
   generational collector
6. **SEH Overhead**: FFI crash protection adds runtime overhead on Windows
7. **Ezlib Path**: Hardcoded paths for library location


## Threading Model

**VM Thread Affinity**: Each BytecodeVM instance must execute on a single thread
- VM state is not thread-safe
- Cross-thread communication via EventLoop task queuing
- Spawned threads get isolated VM instances with shared global Environment

**Shared State**:
- Global Environment (shared across threads)
- EventLoop (singleton with mutex-protected task queue)
- CycleCollector (singleton with mutex-protected tracking)

**Thread Safety**:
- Arrays, dictionaries and instances share ownership via `shared_ptr`. Use a mutex for compound updates. VMs bypass inline caches once their environment is shared.
- Mutex class provides explicit synchronization
- Atomic class provides lock-free operations
- Channel class provides thread-safe queue

## Error Handling

**Exceptions**: Try/catch/finally blocks at bytecode level
- `TRY_START`, `TRY_END`, `THROW`, `FINALLY_START`, `FINALLY_END` opcodes
- Exception classes: Exception, FileNotFoundError, NetworkError, TypeError, ValueError, IndexError, KeyError, PermissionError

**Runtime Errors**: Reported via `RuntimeContext::runtimeError()`
- Line numbers and filename tracking
- Source code snippet display on error
- Stack trace printing

**FFI Errors**: Protected by SEH on Windows
- Access violations caught and converted to runtime errors
- Vectored exception handlers for non-MSVC compilers
