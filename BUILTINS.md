# BUILTINS.md - EZ Native Function Catalog

## How to Use This File

**CRITICAL**: When writing new `.ez` test files, you MUST use the exact call syntax recorded in this file for every builtin you call.

**Rules:**
1. **Tier 1 (Confirmed) examples take precedence** - Use the exact syntax from real `.ez` files found in the codebase
2. **Tier 2 (Inferred) examples** - If no confirmed example exists, use the inferred syntax from C++ registration
3. **Do not improvise** - Never guess argument order, types, or return value handling
4. **If builtin not documented** - Look up the C++ registration directly, add a correctly-tiered entry to this file first, then write the test

**Confidence Tiers:**
- **Confirmed**: Syntax verified from actual `.ez` test/example files
- **Inferred**: Syntax derived from C++ registration signature (not yet verified in .ez files)

---

## Core Builtins

### panic

**Signature**: `panic(message: string)`

**Return**: nil (never returns, terminates program)

**Tier**: Inferred

**Example**:
```ez
panic("Fatal error occurred")
```

**Source**: `src/builtins/core/Core.cpp`

### os / get_os

**Signature**: `os() -> string`, `get_os() -> string`

**Return**: Current operating system name (`"windows"`, `"macos"`, `"linux"`, or `"posix"`)

**Tier**: Confirmed

**Example**:
```ez
current_platform = os()
when current_platform == "windows" {
    out "Running on Windows"
}
```

**Source**: `src/builtins/core/Core.cpp`

### system

**Signature**: `system(command: string) -> integer`

**Return**: Exit code of the executed shell command

**Tier**: Confirmed

**Example**:
```ez
code = system("echo Hello from EZ")
```

**Source**: `src/builtins/core/Core.cpp`

### eval

**Signature**: `eval(source: string) -> any`

**Return**: The value of the evaluated EZ source.

**Notes**: Evaluates source in the current interpreter context. Treat the
argument as executable code, not as data.

**Tier**: Inferred

**Example**:
```ez
result = eval("1 + 2")
```

**Source**: `src/builtins/core/Core.cpp`

### persist

**Signature**: `persist(...args: any[]) -> nil`

**Status**: Removed in EZ 5.5.0. This compatibility stub raises an error when
called; persistence must be implemented explicitly by the program.

**Tier**: Confirmed

**Source**: `src/builtins/core/Core.cpp`

---

## I/O Builtins

### input / __input__

**Signature**: `input(prompt?: string) -> string`, `__input__() -> string`

**Return**: User input as string

**Tier**: Inferred

**Example**:
```ez
name = input("Enter your name: ")
```

**Source**: `src/builtins/io/IO.cpp`

**Internal alias**: `__input__()` reads one line without displaying a prompt.

### print

**Signature**: `print(...args: any[]) -> nil`

**Return**: nil

**Tier**: Confirmed (found in multiple .ez files)

**Example**:
```ez
print("Hello", "World", 42)
```

**Source**: `src/builtins/io/IO.cpp`

### argv

**Signature**: `argv: string[]`

The arguments passed to the running script, as a list of strings.

Interpreter flags are **not** included: `ez app.ez --trace foo` gives the
script one argument, `"foo"`. Use `--` to pass something through that would
otherwise be read as an interpreter flag.

Always a list, never nil, so `len(argv)` is safe when no arguments are given.

**Example**:
```ez
# ez greet.ez Ali --loud
out len(argv)        # 2
out argv[0]          # Ali
```

**Source**: `src/builtins/core/Core.cpp`

### scriptName

**Signature**: `scriptName: string`

The path the script was invoked as — for usage messages.

**Source**: `src/builtins/core/Core.cpp`

### write

**Signature**: `write(...args: any[]) -> nil`

**Return**: nil

Like `print`, but **without a trailing newline**, and flushed immediately.

This is what makes in-place terminal output possible: write a line, emit a
carriage return, and the next write overwrites it. `print` cannot do this
because every call ends the line.

**Example**:
```ez
# A progress bar that updates in place
repeat i = 0 to 100 {
    write(chr(13) + "Progress: " + str(i) + "%")
}
out ""              # end the line when finished
```

**Source**: `src/builtins/io/IO.cpp`

### readFile

**Signature**: `readFile(path: string) -> string`

**Return**: File contents as string

**Tier**: Inferred

**Example**:
```ez
content = readFile("test.txt")
```

**Source**: `src/builtins/io/IO.cpp`

### writeFile

**Signature**: `writeFile(path: string, content: string) -> bool`

**Return**: true on success

**Tier**: Inferred

**Example**:
```ez
writeFile("output.txt", "Hello World")
```

**Source**: `src/builtins/io/IO.cpp`

### appendFile

**Signature**: `appendFile(path: string, content: string) -> bool`

**Return**: true on success

**Tier**: Inferred

**Example**:
```ez
appendFile("log.txt", "New entry\n")
```

**Source**: `src/builtins/io/IO.cpp`

### readLines

**Signature**: `readLines(path: string) -> array`

**Return**: Array of lines from file

**Tier**: Inferred

**Example**:
```ez
lines = readLines("data.txt")
```

**Source**: `src/builtins/io/IO.cpp`

### writeLine

**Signature**: `writeLine(path: string, content: string) -> bool`

**Return**: true on success

**Tier**: Inferred

**Example**:
```ez
writeLine("log.txt", "Entry with newline")
```

**Source**: `src/builtins/io/IO.cpp`

### appendLine

**Signature**: `appendLine(path: string, content: string) -> bool`

**Return**: true on success

**Tier**: Inferred

**Example**:
```ez
appendLine("log.txt", "Another entry")
```

**Source**: `src/builtins/io/IO.cpp`

### File (class)

**Signature**: `File(path: string, mode: string) -> File`

**Return**: An open file handle

**Tier**: Confirmed

**Notes**: Modes are `"r"`, `"w"`, `"a"`, the binary variants `"rb"`, `"wb"`, `"ab"`, and `"rw"`. **`File()` throws `FileNotFoundError` when the path cannot be opened — it never returns a closed handle**, so wrap the call in `try` rather than testing the result. An invalid mode throws `ValueError`.

**Instance methods**:

| Method | Signature | Notes |
|---|---|---|
| `readLine()` | `-> string\|nil` | Without the trailing newline; `nil` at EOF |
| `read(n)` | `(integer) -> string` | Up to `n` bytes; `""` at EOF |
| `readAll()` | `-> string` | Everything remaining |
| `write(s)` | `(string) -> bool` | |
| `writeLine(s)` | `(string) -> bool` | Appends a newline |
| `flush()` | `-> bool` | Pushes buffered writes to the OS. Without it recent writes stay in the stream buffer and are lost if the process dies |
| `seek(offset)` | `(integer) -> bool` | |
| `tell()` | `-> integer` | |
| `size()` | `-> integer` | Bytes on disk; restores position, safe mid-write |
| `isOpen()` | `-> bool` | |
| `eof()` | `-> bool` | A closed file reports true |
| `close()` | `-> bool` | |

**Static methods** (act on a path, not a handle):

| Static | Signature | Notes |
|---|---|---|
| `File.exists(path)` | `(string) -> bool` | |
| `File.size(path)` | `(string) -> integer` | Throws `IOError` if missing |
| `File.rename(from, to)` | `(string, string) -> bool` | Replaces the destination if present |
| `File.remove(path)` | `(string) -> bool` | **Returns `false` when the path was already absent** so cleanup needs no guard; throws `IOError` on a real failure |
| `File.delete(path)` | `(string) -> bool` | Alias for `File.remove` |

**Example**:
```ez
f = File("app.log", "a")
f.write("a line\n")
f.flush()
f.close()

when File.exists("app.log") {
    File.remove("app.log")
}
```

**Source**: `src/builtins/io/IO.cpp`

---

## Date/Time Builtins

### DateTime (class)

**Signature**: `DateTime()` | `DateTime(timestampMs)` | `DateTime(y, m, d)` | `DateTime(y, m, d, h, min, s) -> DateTime`

**Return**: A point in time; no arguments means now

**Tier**: Confirmed for the 0-, 1-, 3- and 6-argument forms

**Notes**: Accepts 0 arguments for the current time, 1 numeric Unix timestamp in milliseconds, 3 calendar date components, or 6 date/time components. Other argument counts throw `TypeError`; invalid calendar values or unsupported positive timestamps throw `ValueError`. Negative timestamps are retained by `timestamp()`; calendar accessors may throw `ValueError` if the platform cannot convert them to local time. Fractional timestamp milliseconds are truncated toward zero. `format()` renders in **local** time.

**Methods**: `year()` `month()` `day()` `hour()` `minute()` `second()` `weekday()` `timestamp()` (epoch ms) `format(fmt)` (strftime) `diff(other)` (ms) `addMs(n)` `addSeconds(n)` `addDays(n)` `toString()`

**Example**:
```ez
d = DateTime()
d.format("%Y-%m-%d %H:%M:%S")     # "2026-08-07 01:32:51"
d.timestamp()                     # epoch milliseconds

fromTimestamp = DateTime(1797573600000)
fromTimestamp.timestamp()         # 1797573600000

launch = DateTime(2026, 8, 7, 9, 30, 0)
launch.hour()                     # 9
```

**Source**: `src/builtins/time/DateTime.cpp`

### Timer (class)

**Signature**: `Timer(intervalMs: number, repeat: bool = false) -> Timer`

**Return**: A timer that runs a callback on a background thread

**Tier**: Inferred

**Methods**: `onTick(fn)` (chainable) `start()` `stop()` `isRunning()`

**Example**:
```ez
t = Timer(1000, true)
t.onTick(| | { out "tick" })
t.start()
t.stop()
```

**Source**: `src/builtins/time/DateTime.cpp`

---

## Math Builtins

### floor

**Signature**: `floor(x: number) -> integer`

**Return**: Largest integer ≤ x

**Tier**: Inferred

**Example**:
```ez
result = floor(3.7)  // Returns 3
```

**Source**: `src/builtins/math/Math.cpp`

### ceil

**Signature**: `ceil(x: number) -> integer`

**Return**: Smallest integer ≥ x

**Tier**: Inferred

**Example**:
```ez
result = ceil(3.2)  // Returns 4
```

**Source**: `src/builtins/math/Math.cpp`

### abs

**Signature**: `abs(x: number) -> number`

**Return**: Absolute value

**Tier**: Inferred

**Example**:
```ez
result = abs(-5)  // Returns 5
```

**Source**: `src/builtins/math/Math.cpp`

### sqrt

**Signature**: `sqrt(x: number) -> number`

**Return**: Square root

**Tier**: Inferred

**Example**:
```ez
result = sqrt(16)  // Returns 4.0
```

**Source**: `src/builtins/math/Math.cpp`

### pow

**Signature**: `pow(base: number, exp: number) -> number`

**Return**: base raised to exp

**Tier**: Inferred

**Example**:
```ez
result = pow(2, 3)  // Returns 8.0
```

**Source**: `src/builtins/math/Math.cpp`

### rand

**Signature**: `rand() -> number`

**Return**: Random number between 0 and 1

**Tier**: Inferred

**Example**:
```ez
r = rand()  // Returns e.g. 0.723
```

**Source**: `src/builtins/math/Math.cpp`

### randint

**Signature**: `randint(min: integer, max: integer) -> integer`

**Return**: Random integer in range [min, max]

**Tier**: Inferred

**Example**:
```ez
r = randint(1, 10)  // Returns e.g. 7
```

**Source**: `src/builtins/math/Math.cpp`

### round

**Signature**: `round(x: number) -> integer`

**Return**: Nearest integer

**Tier**: Inferred

**Example**:
```ez
result = round(3.7)  // Returns 4
```

**Source**: `src/builtins/math/Math.cpp`

### min

**Signature**: `min(a: number, b: number) -> number`

**Return**: Smaller of two numbers

**Tier**: Inferred

**Example**:
```ez
result = min(5, 3)  // Returns 3
```

**Source**: `src/builtins/math/Math.cpp`

### max

**Signature**: `max(a: number, b: number) -> number`

**Return**: Larger of two numbers

**Tier**: Inferred

**Example**:
```ez
result = max(5, 3)  // Returns 5
```

**Source**: `src/builtins/math/Math.cpp`

---

## String Builtins

### substr

**Signature**: `substr(s: string, start: number, length: number) -> string`

**Return**: Substring of specified length

**Tier**: Inferred

**Example**:
```ez
result = substr("hello", 1, 3)  // Returns "ell"
```

**Source**: `src/builtins/string/String.cpp`

### split

**Signature**: `split(s: string, delimiter: string) -> array`

**Return**: Array of substrings

**Tier**: Inferred

**Example**:
```ez
parts = split("a,b,c", ",")  // Returns ["a", "b", "c"]
```

**Source**: `src/builtins/string/String.cpp`

### join

**Signature**: `join(arr: array, delimiter: string) -> string`

**Return**: Joined string

**Tier**: Inferred

**Example**:
```ez
result = join(["a", "b", "c"], ",")  // Returns "a,b,c"
```

**Source**: `src/builtins/string/String.cpp`

### bytesToString

**Signature**: `bytesToString(arr: array) -> string`

**Return**: String from byte array (each element 0-255)

**Tier**: Inferred

**Example**:
```ez
str = bytesToString([72, 101, 108, 108, 111])  // Returns "Hello"
```

**Source**: `src/builtins/string/String.cpp`

### upper

**Signature**: `upper(s: string) -> string`

**Return**: Uppercase string

**Tier**: Inferred

**Example**:
```ez
result = upper("hello")  // Returns "HELLO"
```

**Source**: `src/builtins/string/String.cpp`

### toUpper

**Signature**: `toUpper(s: string) -> string`

**Return**: Uppercase string (alternative implementation)

**Tier**: Inferred

**Example**:
```ez
result = toUpper("hello")  // Returns "HELLO"
```

**Source**: `src/builtins/string/String.cpp`

### lower

**Signature**: `lower(s: string) -> string`

**Return**: Lowercase string

**Tier**: Inferred

**Example**:
```ez
result = lower("HELLO")  // Returns "hello"
```

**Source**: `src/builtins/string/String.cpp`

### toLower

**Signature**: `toLower(s: string) -> string`

**Return**: Lowercase string (alternative implementation)

**Tier**: Inferred

**Example**:
```ez
result = toLower("HELLO")  // Returns "hello"
```

**Source**: `src/builtins/string/String.cpp`

### trim

**Signature**: `trim(s: string) -> string`

**Return**: String with whitespace trimmed

**Tier**: Inferred

**Example**:
```ez
result = trim("  hello  ")  // Returns "hello"
```

**Source**: `src/builtins/string/String.cpp`

### replace

**Signature**: `replace(s: string, from: string, to: string) -> string`

**Return**: String with replacements

**Tier**: Inferred

**Example**:
```ez
result = replace("hello world", "world", "EZ")  // Returns "hello EZ"
```

**Source**: `src/builtins/string/String.cpp`

### startsWith

**Signature**: `startsWith(s: string, prefix: string) -> bool`

**Return**: True if string starts with prefix

**Tier**: Inferred

**Example**:
```ez
result = startsWith("hello", "he")  // Returns true
```

**Source**: `src/builtins/string/String.cpp`

### endsWith

**Signature**: `endsWith(s: string, suffix: string) -> bool`

**Return**: True if string ends with suffix

**Tier**: Inferred

**Example**:
```ez
result = endsWith("hello", "lo")  // Returns true
```

**Source**: `src/builtins/string/String.cpp`

### ord

**Signature**: `ord(s: string) -> integer`

**Return**: Unicode code point of first character

**Tier**: Inferred

**Example**:
```ez
result = ord("A")  // Returns 65
```

**Source**: `src/builtins/string/String.cpp`

### chr

**Signature**: `chr(code: number) -> string`

**Return**: String from Unicode code point

**Tier**: Inferred

**Example**:
```ez
result = chr(65)  // Returns "A"
```

**Source**: `src/builtins/string/String.cpp`

### substring

**Signature**: `substring(s: string, start: number, length?: number) -> string`

**Return**: Substring (2 or 3 arguments)

**Tier**: Inferred

**Example**:
```ez
result = substring("hello", 1, 3)  // Returns "ell"
result2 = substring("hello", 1)    // Returns "ello"
```

**Source**: `src/builtins/string/String.cpp`

### reMatch

**Signature**: `reMatch(text: string, pattern: string) -> bool`

**Return**: True if entire string matches regex

**Tier**: Inferred

**Example**:
```ez
result = reMatch("hello", "^h.*o$")  // Returns true
```

**Source**: `src/builtins/string/String.cpp`

### reSearch

**Signature**: `reSearch(text: string, pattern: string) -> array`

**Return**: Array of regex match groups

**Tier**: Inferred

**Example**:
```ez
matches = reSearch("hello123", "([a-z]+)([0-9]+)")
```

**Source**: `src/builtins/string/String.cpp`

### reReplace

**Signature**: `reReplace(text: string, pattern: string, replacement: string) -> string`

**Return**: String with regex replacements

**Tier**: Inferred

**Example**:
```ez
result = reReplace("hello123", "[0-9]+", "X")  // Returns "helloX"
```

**Source**: `src/builtins/string/String.cpp`

### hex_to_bytes

**Signature**: `hex_to_bytes(hex: string) -> array`

**Return**: Array of byte values from hex string

**Tier**: Inferred

**Example**:
```ez
bytes = hex_to_bytes("48656C6C6F")  // Returns [72, 101, 108, 108, 111]
```

**Source**: `src/builtins/string/String.cpp`

### b64url_encode

**Signature**: `b64url_encode(data: string|array) -> string`

**Return**: Base64 URL-safe encoded string

**Tier**: Inferred

**Example**:
```ez
encoded = b64url_encode("hello")
```

**Source**: `src/builtins/string/String.cpp`

### b64url_decode

**Signature**: `b64url_decode(encoded: string) -> string`

**Return**: Decoded string from Base64 URL-safe

**Tier**: Inferred

**Example**:
```ez
decoded = b64url_decode(encoded)
```

**Source**: `src/builtins/string/String.cpp`

### re_test

**Signature**: `re_test(text: string, pattern: string, flags: string = "") -> bool`

**Return**: true if the pattern occurs anywhere in `text`

**Tier**: Confirmed

**Notes**: `flags` is a string — `"i"` case-insensitive, `"m"` multiline; they combine (`"im"`). An invalid pattern throws `RegexError`; an unknown flag throws. The engine is ECMAScript: no dotall, no named groups.

**Example**:
```ez
re_test("abc123", "[0-9]+")           # true
re_test("HELLO", "hello", "i")        # true
```

**Source**: `src/builtins/string/String.cpp`

### re_full_match

**Signature**: `re_full_match(text: string, pattern: string, flags: string = "") -> bool`

**Return**: true only if the pattern matches the entire string

**Tier**: Confirmed

**Example**:
```ez
re_full_match("123", "[0-9]+")        # true
re_full_match("abc123", "[0-9]+")     # false
```

**Source**: `src/builtins/string/String.cpp`

### re_find

**Signature**: `re_find(text: string, pattern: string, flags: string = "", start: integer = 0) -> dict|nil`

**Return**: `{"text", "start", "end", "groups"}` for the first match at or after `start`, else `nil`

**Tier**: Confirmed

**Notes**: `groups` holds capture groups 1..n (the whole match is `text`). A group that did not participate is `nil`, not `""` — the only way to distinguish `(a)?` that failed to match from one that matched empty. Positions are reported by the engine, so they are correct even when the matched text also appears earlier as a literal.

**Example**:
```ez
m = re_find("2026-08-07", "([0-9]{4})-([0-9]{2})")
m["text"]         # "2026-08"
m["start"]        # 0
m["groups"][0]    # "2026"
```

**Source**: `src/builtins/string/String.cpp`

### re_find_all

**Signature**: `re_find_all(text: string, pattern: string, flags: string = "", limit: integer = 0) -> array`

**Return**: Array of match dicts (same shape as `re_find`); `limit` 0 means all

**Tier**: Confirmed

**Notes**: Zero-width matches advance by one character, so `a*` terminates.

**Example**:
```ez
ms = re_find_all("a1 b22", "[0-9]+")
len(ms)              # 2
ms[1]["start"]       # 4
```

**Source**: `src/builtins/string/String.cpp`

### re_replace

**Signature**: `re_replace(text: string, pattern: string, replacement: string, flags: string = "", limit: integer = 0) -> string`

**Return**: String with matches replaced; `limit` 0 replaces all, 1 replaces the first

**Tier**: Confirmed

**Notes**: `$1`–`$9` refer to capture groups and `$&` to the whole match.

**Example**:
```ez
re_replace("John Smith", "(\\w+) (\\w+)", "$2, $1")   # "Smith, John"
re_replace("a1b2", "[0-9]", "#", "", 1)               # "a#b2"
```

**Source**: `src/builtins/string/String.cpp`

### re_split

**Signature**: `re_split(text: string, pattern: string, flags: string = "", limit: integer = 0) -> array`

**Return**: Array of pieces; `limit` > 0 caps the count, leaving the remainder in the last

**Tier**: Confirmed

**Example**:
```ez
re_split("a1b22c", "[0-9]+")          # ["a", "b", "c"]
re_split("a1b1c", "[0-9]", "", 2)     # ["a", "b1c"]
```

**Source**: `src/builtins/string/String.cpp`

### re_escape

**Signature**: `re_escape(text: string) -> string`

**Return**: `text` with regex metacharacters escaped, so it matches literally

**Tier**: Confirmed

**Example**:
```ez
re_test("a.b", re_escape("a.b"))      # true
re_test("axb", re_escape("a.b"))      # false
```

**Source**: `src/builtins/string/String.cpp`

### re_valid

**Signature**: `re_valid(pattern: string) -> bool`

**Return**: true if the pattern compiles

**Tier**: Confirmed

**Notes**: Use before accepting a pattern from a user, rather than catching `RegexError` at every call site.

**Example**:
```ez
re_valid("^a+$")      # true
re_valid("((")        # false
```

**Source**: `src/builtins/string/String.cpp`

---

## Data/Collections Builtins

### len

**Signature**: `len(value: string|array|dict|buffer|tuple|nil) -> integer`

**Return**: Length of collection

**Tier**: Confirmed (`Test/test_builtin.ez`)

**Example**:
```ez
out len(5)  // Returns 1 (number of digits)
out len("hello")  // Returns 5
out len([1,2,3])  // Returns 3
```

**Source**: `src/builtins/data/Array.cpp`

### push

**Signature**: `push(arr: array, value: any) -> array`

**Return**: Modified array

**Tier**: Inferred

**Example**:
```ez
arr = push([1,2], 3)  // Returns [1,2,3]
```

**Source**: `src/builtins/data/*.cpp`

### pop

**Signature**: `pop(arr: array) -> any`

**Return**: Last element removed

The empty check and removal happen under one lock. An empty array raises
`pop() on empty array`. When the last element leaves an array with capacity
for at least 4,096 elements, EZ releases its backing storage.

**Tier**: Confirmed ([concurrent pop test](Test/HandwrittenTests/arr_71_concurrent_pop.ez))

**Example**:
```ez
last = pop([1,2,3])  // Returns 3
```

**Source**: `src/builtins/data/*.cpp`

### str

**Signature**: `str(value: any) -> string`

**Return**: String representation

**Tier**: Inferred

**Example**:
```ez
s = str(42)  // Returns "42"
```

**Source**: `src/builtins/data/*.cpp`

### num

**Signature**: `num(value: any) -> number`

**Return**: Numeric conversion

**Tier**: Inferred

**Example**:
```ez
n = num("42")  // Returns 42.0
```

**Source**: `src/builtins/data/*.cpp`

### type

**Signature**: `type(value: any) -> string`

**Return**: Type name as string

**Tier**: Inferred

**Example**:
```ez
t = type(42)  // Returns "integer"
```

**Source**: `src/builtins/data/*.cpp`

### typeOf

**Signature**: `typeOf(value: any) -> string`

**Return**: Type name as string (alias)

**Tier**: Inferred

**Example**:
```ez
t = typeOf(42)  // Returns "integer"
```

**Source**: `src/builtins/data/*.cpp`

### keys

**Signature**: `keys(dict: dict) -> array`

**Return**: Array of dictionary keys

**Tier**: Confirmed (`Test/test_dict.ez`)

**Example**:
```ez
out dict.keys()  // Returns array of keys
```

**Source**: `src/builtins/data/*.cpp`

### properties

**Signature**: `properties(instance: instance) -> array`

**Return**: Array of instance property names

**Tier**: Inferred

**Example**:
```ez
props = properties(myInstance)
```

**Source**: `src/builtins/data/*.cpp`

### values

**Signature**: `values(dict: dict) -> array`

**Return**: Array of dictionary values

**Tier**: Confirmed (`Test/test_dict.ez`)

**Example**:
```ez
out dict.values()  // Returns array of values
```

**Source**: `src/builtins/data/*.cpp`

### has_key

**Signature**: `has_key(dict: dict, key: any) -> bool`

**Return**: True if key exists

**Tier**: Inferred

**Example**:
```ez
exists = has_key(myDict, "name")
```

**Source**: `src/builtins/data/*.cpp`

### remove

**Signature**: `remove(arr: array, index: number) -> any`

**Return**: Removed element

EZ truncates fractional indices toward zero, then checks the index and
removes the element under one lock. The resulting index must be at least
zero and less than the current length. An invalid index raises
`remove() index out of bounds`.

**Tier**: Confirmed ([concurrent removal test](Test/HandwrittenTests/arr_72_concurrent_remove.ez))

**Example**:
```ez
removed = remove([1,2,3], 1)  // Returns 2
```

**Source**: `src/builtins/data/*.cpp`

### dictRemove

**Signature**: `dictRemove(dict: dict, key: any) -> dict`

**Return**: Modified dictionary

**Tier**: Inferred

**Example**:
```ez
result = dictRemove(myDict, "oldKey")
```

**Source**: `src/builtins/data/*.cpp`

### insert

**Signature**: `insert(arr: array, index: number, value: any) -> array`

**Return**: Modified array

EZ truncates fractional indices toward zero and checks the resulting
position under the same lock it uses to insert the value.
An index equal to the current length appends the value. A negative index
or one beyond the end raises `insert() index out of bounds`.

**Tier**: Confirmed ([concurrent insertion test](Test/HandwrittenTests/arr_74_concurrent_insert.ez))

**Example**:
```ez
result = insert([1,3], 1, 2)  // Returns [1,2,3]
```

**Source**: `src/builtins/data/*.cpp`

### slice

**Signature**: `slice(value: string|array, start: number, end: number) -> string|array`

**Return**: Sliced collection

**Tier**: Inferred

**Example**:
```ez
result = slice("hello", 1, 4)  // Returns "ell"
```

**Source**: `src/builtins/data/*.cpp`

### range

**Signature**: `range(end: number) -> array`, `range(start: number, end: number) -> array`, or `range(start: number, end: number, step: number) -> array`

**Return**: A lazy, array-compatible range. `len()` and indexing do not materialize its elements; operations that copy or mutate the array may materialize it.

**Tier**: Inferred

**Example**:
```ez
r1 = range(5)    // Returns [0,1,2,3,4]
r2 = range(1,5)  // Returns [1,2,3,4]
r3 = range(10, 0, -2) // Returns [10,8,6,4,2]
```

**Source**: `src/builtins/data/Array.cpp`

### StopIteration

**Value**: `StopIteration`

**Return**: Unique iterator completion sentinel. A custom iterator's `next()` must return it after its final value; `nil` remains a valid yielded value.

**Example**:
```ez
task next() {
    when done { give StopIteration }
    give nil
}
```

**Source**: `src/builtins/Builtins.cpp`

### map

**Signature**: `map(arr: array, fn: function) -> array`

**Return**: Array with function applied to each element

**Tier**: Inferred

**Example**:
```ez
result = map([1,2,3], || x * 2)  // Returns [2,4,6]
```

**Source**: `src/builtins/data/*.cpp`

### filter

**Signature**: `filter(arr: array, fn: function) -> array`

**Return**: Filtered array

**Tier**: Inferred

**Example**:
```ez
result = filter([1,2,3,4], || x > 2)  // Returns [3,4]
```

**Source**: `src/builtins/data/*.cpp`

### reduce

**Signature**: `reduce(arr: array, fn: function, initial: any) -> any`

**Return**: Reduced value

**Tier**: Inferred

**Example**:
```ez
result = reduce([1,2,3], || acc, x acc + x, 0)  // Returns 6
```

**Source**: `src/builtins/data/*.cpp`

### forEach

**Signature**: `forEach(arr: array, fn: function) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
forEach([1,2,3], || x out x)
```

**Source**: `src/builtins/data/*.cpp`

### find

**Signature**: `find(arr: array, fn: function) -> any`

**Return**: First matching element or nil

**Tier**: Inferred

**Example**:
```ez
result = find([1,2,3,4], || x > 2)  // Returns 3
```

**Source**: `src/builtins/data/*.cpp`

### every

**Signature**: `every(arr: array, fn: function) -> bool`

**Return**: True if all elements pass test

**Tier**: Inferred

**Example**:
```ez
result = every([2,4,6], || x % 2 == 0)  // Returns true
```

**Source**: `src/builtins/data/*.cpp`

### some

**Signature**: `some(arr: array, fn: function) -> bool`

**Return**: True if any element passes test

**Tier**: Inferred

**Example**:
```ez
result = some([1,2,3], || x > 2)  // Returns true
```

**Source**: `src/builtins/data/*.cpp`

### contains

**Signature**: `contains(collection: string|array|dict, value: any) -> bool`

**Return**: True if collection contains value

**Tier**: Inferred

**Example**:
```ez
result = contains("hello", "ell")  // Returns true
```

**Source**: `src/builtins/data/*.cpp`

### indexOf

**Signature**: `indexOf(collection: string|array, value: any, start?: number) -> number`

**Return**: Index of value or -1

**Tier**: Inferred

**Example**:
```ez
idx = indexOf("hello", "l")  // Returns 2
```

**Source**: `src/builtins/data/*.cpp`

### reverse

**Signature**: `reverse(value: string|array) -> string|array`

**Return**: Reversed collection

**Tier**: Inferred

**Example**:
```ez
result = reverse("hello")  // Returns "olleh"
```

**Source**: `src/builtins/data/*.cpp`

### sort

**Signature**: `sort(arr: array) -> array`

**Return**: Sorted array

**Tier**: Inferred

**Example**:
```ez
result = sort([3,1,2])  // Returns [1,2,3]
```

**Source**: `src/builtins/data/*.cpp`

### parse_json

**Signature**: `parse_json(json: string) -> dict|array`

**Return**: Parsed JSON value

**Tier**: Confirmed (`examples/test_json.ez`)

**Example**:
```ez
data = parse_json('{"key": "value"}')
```

**Source**: `src/builtins/data/*.cpp`

### to_json

**Signature**: `to_json(value: any) -> string`

**Return**: JSON string

**Tier**: Confirmed (`examples/test_json.ez`)

**Example**:
```ez
json = to_json({"text": s})
```

**Source**: `src/builtins/data/*.cpp`

### parse_csv

**Signature**: `parse_csv(csv: string) -> dictionary[]`

**Return**: One dictionary per data row. The first CSV row supplies the
dictionary keys; an empty input returns an empty array.

**Notes**: Quoted fields and doubled quotes inside quoted fields are supported.

**Tier**: Inferred

**Example**:
```ez
rows = parse_csv("name,age\nAda,36")
out rows[0]["name"]
```

**Source**: `src/builtins/data/CSV.cpp`

### to_csv

**Signature**: `to_csv(rows: dictionary[]) -> string`

**Return**: CSV text with a header row derived from the first dictionary's
keys. Values containing commas, quotes, or newlines are quoted and escaped.

**Tier**: Inferred

**Example**:
```ez
csv = to_csv([{"name": "Ada", "age": 36}])
```

**Source**: `src/builtins/data/CSV.cpp`

### getattr

**Signature**: `getattr(obj: dict|instance, prop: string) -> any`

**Return**: Property value

**Tier**: Inferred

**Example**:
```ez
value = getattr(myDict, "name")
```

**Source**: `src/builtins/data/*.cpp`

### setattr

**Signature**: `setattr(obj: dict|instance, prop: string, value: any) -> obj`

**Return**: Modified object

**Tier**: Inferred

**Example**:
```ez
result = setattr(myDict, "name", "new value")
```

**Source**: `src/builtins/data/*.cpp`

### hasattr

**Signature**: `hasattr(obj: dict|instance, prop: string) -> bool`

**Return**: True if property exists

**Tier**: Inferred

**Example**:
```ez
exists = hasattr(myDict, "name")
```

**Source**: `src/builtins/data/*.cpp`

---

## FFI Builtins

### FFI

**Members**: `Memory`, `Library`, `Call`, `Struct`, `Callback`, `Diagnostics`

**Return**: Namespace container for native FFI APIs. Prefer namespaced members;
legacy `os_*` globals remain temporarily available and warn once per symbol
when called.

**Example**:
```ez
ptr = FFI.Memory.alloc(16)
FFI.Memory.free(ptr)
```

**Source**: `src/builtins/FFI/FFINamespaces.cpp`

### FFI.Memory

**Members**: Pointer creation/arithmetic, allocation/release, typed memory
reads/writes, and C-string access. See the `FFI.Memory.*` entries below.

**Source**: `src/builtins/FFI/FFINamespaces.cpp`

### FFI.Library

**Members**: `load`, `free`, `getFunction`

**Source**: `src/builtins/FFI/FFINamespaces.cpp`

### FFI.Call

**Members**: `call`, `callTyped`, `callTypedArray`

**Source**: `src/builtins/FFI/FFINamespaces.cpp`

### FFI.Struct

**Members**: `alloc`, `pack`, `unpack`

**Source**: `src/builtins/FFI/FFINamespaces.cpp`

### FFI.Callback

**Members**: `proxyWndProc`, `create`, `free`, `isCallback`

**Source**: `src/builtins/FFI/FFINamespaces.cpp`

### FFI.Diagnostics

**Members**: `resourceStats`

**Source**: `src/builtins/FFI/FFINamespaces.cpp`

### Buffer

**Static methods**: `fromPointer(pointer, size) -> buffer`,
`address(buffer) -> integer`

`Buffer.fromPointer` copies the requested bytes into an EZ buffer;
`Buffer.address` returns the current address of the buffer's storage.

**Source**: `src/builtins/FFI/FFINamespaces.cpp`

### deprecated

**Syntax**: `@deprecated` or `@deprecated("replacement or reason")`

**Example**:
```ez
@deprecated("Use newTask instead")
task oldTask() { give newTask() }
```

The declaration remains callable; its first call in the process prints a
warning. Applies to tasks and model methods.

**Source**: `src/parser/ParserStmt.cpp`, `src/vm/BytecodeVMExecute.cpp`

### unsafe

**Syntax**: `@unsafe` or `@unsafe("reason")`

Marks a declaration as unsafe and prints a warning on its first call.

**Source**: `src/parser/ParserStmt.cpp`, `src/vm/BytecodeVMExecute.cpp`

### unstable

**Syntax**: `@unstable` or `@unstable("reason")`

Marks a declaration as unstable and prints a warning on its first call.

**Source**: `src/parser/ParserStmt.cpp`, `src/vm/BytecodeVMExecute.cpp`

### platform

**Syntax**: `@platform("windows" | "macos" | "linux" | "posix")`

Warns on calls made from a different platform than the named `os()` value.
This is informational; it does not prevent execution.

**Source**: `src/parser/ParserStmt.cpp`, `src/vm/BytecodeVMExecute.cpp`

## FFI Legacy aliases

### os_alloc / FFI.Memory.alloc

**Deprecated alias**: Prefer `FFI.Memory.alloc`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_alloc(size: number) -> integer`

**Return**: Memory address as an integer, for compatibility with existing FFI code

**Tier**: Inferred

**Example**:
```ez
ptr = os_alloc(1024)
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_pointer / FFI.Memory.pointer

**Deprecated alias**: Prefer `FFI.Memory.pointer`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_pointer(address: integer) -> pointer`

**Return**: Opaque pointer handle usable in FFI pointer arguments

**Tier**: Inferred

**Example**:
```ez
ptr = os_pointer(os_alloc(1024))
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_pointer_address / FFI.Memory.pointerAddress

**Deprecated alias**: Prefer `FFI.Memory.pointerAddress`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_pointer_address(ptr: pointer) -> integer`

**Return**: Numeric address for interoperability with legacy APIs

**Tier**: Inferred

**Example**:
```ez
address = os_pointer_address(ptr)
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_pointer_add / FFI.Memory.pointerAdd

**Deprecated alias**: Prefer `FFI.Memory.pointerAdd`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_pointer_add(ptr: pointer, offset: integer) -> pointer`

**Return**: Opaque pointer adjusted by a signed byte offset

**Tier**: Inferred

**Example**:
```ez
field = os_pointer_add(ptr, 8)
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_free / FFI.Memory.free

**Deprecated alias**: Prefer `FFI.Memory.free`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_free(ptr: pointer | integer) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_free(ptr)
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_read_uint64 / FFI.Memory.readUInt64

**Deprecated alias**: Prefer `FFI.Memory.readUInt64`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_uint64(base: integer, offset: number) -> integer`

**Return**: 64-bit unsigned integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_uint64(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_uint64 / FFI.Memory.writeUInt64

**Deprecated alias**: Prefer `FFI.Memory.writeUInt64`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_uint64(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_uint64(ptr, 0, 42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_int64 / FFI.Memory.readInt64

**Deprecated alias**: Prefer `FFI.Memory.readInt64`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_int64(base: integer, offset: number) -> integer`

**Return**: 64-bit signed integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_int64(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_int64 / FFI.Memory.writeInt64

**Deprecated alias**: Prefer `FFI.Memory.writeInt64`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_int64(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_int64(ptr, 0, -42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_uint32 / FFI.Memory.readUInt32

**Deprecated alias**: Prefer `FFI.Memory.readUInt32`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_uint32(base: integer, offset: number) -> integer`

**Return**: 32-bit unsigned integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_uint32(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_uint32 / FFI.Memory.writeUInt32

**Deprecated alias**: Prefer `FFI.Memory.writeUInt32`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_uint32(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_uint32(ptr, 0, 42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_int32 / FFI.Memory.readInt32

**Deprecated alias**: Prefer `FFI.Memory.readInt32`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_int32(base: integer, offset: number) -> integer`

**Return**: 32-bit signed integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_int32(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_int32 / FFI.Memory.writeInt32

**Deprecated alias**: Prefer `FFI.Memory.writeInt32`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_int32(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_int32(ptr, 0, -42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_uint16 / FFI.Memory.readUInt16

**Deprecated alias**: Prefer `FFI.Memory.readUInt16`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_uint16(base: integer, offset: number) -> integer`

**Return**: 16-bit unsigned integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_uint16(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_uint16 / FFI.Memory.writeUInt16

**Deprecated alias**: Prefer `FFI.Memory.writeUInt16`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_uint16(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_uint16(ptr, 0, 42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_int16 / FFI.Memory.readInt16

**Deprecated alias**: Prefer `FFI.Memory.readInt16`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_int16(base: integer, offset: number) -> integer`

**Return**: 16-bit signed integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_int16(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_int16 / FFI.Memory.writeInt16

**Deprecated alias**: Prefer `FFI.Memory.writeInt16`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_int16(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_int16(ptr, 0, -42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_float32 / FFI.Memory.readFloat32

**Deprecated alias**: Prefer `FFI.Memory.readFloat32`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_float32(base: integer, offset: number) -> number`

**Return**: 32-bit float

**Tier**: Inferred

**Example**:
```ez
val = os_read_float32(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_float32 / FFI.Memory.writeFloat32

**Deprecated alias**: Prefer `FFI.Memory.writeFloat32`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_float32(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_float32(ptr, 0, 3.14)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_float64 / FFI.Memory.readFloat64

**Deprecated alias**: Prefer `FFI.Memory.readFloat64`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_float64(base: integer, offset: number) -> number`

**Return**: 64-bit float

**Tier**: Inferred

**Example**:
```ez
val = os_read_float64(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_float64 / FFI.Memory.writeFloat64

**Deprecated alias**: Prefer `FFI.Memory.writeFloat64`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_float64(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_float64(ptr, 0, 3.14159)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_float / FFI.Memory.readFloat

**Deprecated alias**: Prefer `FFI.Memory.readFloat`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_float(base: integer, offset: number) -> number`

**Return**: Float (alias for float64)

**Tier**: Inferred

**Example**:
```ez
val = os_read_float(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_float / FFI.Memory.writeFloat

**Deprecated alias**: Prefer `FFI.Memory.writeFloat`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_float(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_float(ptr, 0, 3.14)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_double / FFI.Memory.readDouble

**Deprecated alias**: Prefer `FFI.Memory.readDouble`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_double(base: integer, offset: number) -> number`

**Return**: Double (alias for float64)

**Tier**: Inferred

**Example**:
```ez
val = os_read_double(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_double / FFI.Memory.writeDouble

**Deprecated alias**: Prefer `FFI.Memory.writeDouble`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_double(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_double(ptr, 0, 3.14159)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_byte / FFI.Memory.readByte

**Deprecated alias**: Prefer `FFI.Memory.readByte`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_byte(base: integer, offset: number) -> integer`

**Return**: 8-bit unsigned integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_byte(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_byte / FFI.Memory.writeByte

**Deprecated alias**: Prefer `FFI.Memory.writeByte`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_byte(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_byte(ptr, 0, 42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_string_ptr / FFI.Memory.readString

**Deprecated alias**: Prefer `FFI.Memory.readString`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_string_ptr(ptr: integer) -> string`

**Return**: String from pointer

**Tier**: Inferred

**Example**:
```ez
str = os_read_string_ptr(ptr)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_string / FFI.Memory.writeString

**Deprecated alias**: Prefer `FFI.Memory.writeString`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_write_string(base: integer, offset: number, text: string) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_string(ptr, 0, "hello")
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_load_lib / FFI.Library.load

**Deprecated alias**: Prefer `FFI.Library.load`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_load_lib(path: string) -> integer`

**Return**: DLL handle as integer

**Tier**: Inferred

**Example**:
```ez
handle = os_load_lib("user32.dll")
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_free_lib / FFI.Library.free

**Deprecated alias**: Prefer `FFI.Library.free`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_free_lib(handle: pointer | integer) -> nil`

**Return**: Releases one library reference created by `os_load_lib`

**Errors**: Reports a runtime error for an untracked or already-released handle,
or when the operating-system loader fails to release it.

**Tier**: Inferred

**Source**: `src/builtins/FFI/FFICall.cpp`

### os_ffi_resource_stats / FFI.Diagnostics.resourceStats

**Deprecated alias**: Prefer `FFI.Diagnostics.resourceStats`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_ffi_resource_stats() -> dictionary`

**Return**: Snapshot with `allocations`, `allocated_bytes`, `libraries`,
`library_references`, `callbacks`, and `active_callbacks` integer fields.
Counts include only resources created and tracked by the FFI APIs.

**Tier**: Inferred

**Source**: `src/builtins/FFI/FFI.cpp`

### os_get_func / FFI.Library.getFunction

**Deprecated alias**: Prefer `FFI.Library.getFunction`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_get_func(handle: pointer | integer, name: string) -> integer`

**Return**: Function pointer as integer

**Tier**: Inferred

**Example**:
```ez
func = os_get_func(handle, "MessageBoxA")
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_call / FFI.Call.call

**Deprecated alias**: Prefer `FFI.Call.call`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_call(func: pointer | integer, retType: string, ...args: any) -> any`

**Return**: Function result

**Tier**: Inferred

**Example**:
```ez
result = os_call(func, "int", arg1, arg2)
```

**Source**: `src/builtins/FFI/FFICall.cpp`

### os_call_sig / FFI.Call.callTyped

**Deprecated alias**: Prefer `FFI.Call.callTyped`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_call_sig(func: pointer | integer, retType: string, sig: array, ...args: any) -> any`

**Return**: Function result with type signature

**Tier**: Inferred

**Example**:
```ez
result = os_call_sig(func, "i32", ["i32", "i32"], arg1, arg2)
```

The typed signature must match the argument count exactly and use recognized
types (`i8`/`u8` through `i64`/`u64`, `f32`/`f64`, `ptr`, or `string`).
`int` as an argument type is an alias for `i32`; `float`/`double` are aliases
for `f64`. Integer arguments are range-checked. The legacy return type `int`
remains signed 64-bit for compatibility; use `i32` for a C `int` return.

**Source**: `src/builtins/FFI/FFICall.cpp`

### os_call_sig_arr / FFI.Call.callTypedArray

**Deprecated alias**: Prefer `FFI.Call.callTypedArray`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_call_sig_arr(func: pointer | integer, retType: string, sig: array, args: array) -> any`

**Return**: Function result with type signature

**Tier**: Inferred

**Example**:
```ez
result = os_call_sig_arr(func, "i32", ["i32", "i32"], [arg1, arg2])
```

It applies the same type validation, width-aware argument marshalling, and
exact argument-count requirement as `os_call_sig`.

**Source**: `src/builtins/FFI/FFICall.cpp`

### os_get_proxy_wndproc / FFI.Callback.proxyWndProc

**Deprecated alias**: Prefer `FFI.Callback.proxyWndProc`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_get_proxy_wndproc() -> integer`

**Return**: Proxy window procedure address

**Tier**: Inferred

**Example**:
```ez
proc = os_get_proxy_wndproc()
```

**Source**: `src/builtins/FFI/FFICall.cpp`

### os_ffi_create_callback / FFI.Callback.create

**Deprecated alias**: Prefer `FFI.Callback.create`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_ffi_create_callback(argumentTypes: string[], returnType: string, handler: callable) -> integer`

**Return**: Native callback address as an integer.

**Notes**: Argument types support `int`/`i32`, `i8`, `u8`, `i16`, `u16`,
`u32`, `i64`, `u64`, `f32`/`float`, `f64`/`double`, and `ptr`/`string`.
Return types support the same set plus `void`. The callback must remain alive
while native code may call it.

**Tier**: Inferred

**Example**:
```ez
task increment(value) {
    give value + 1
}
callback = os_ffi_create_callback(["i32"], "i32", increment)
```

**Source**: `src/builtins/FFI/FFICallback.cpp`

### os_ffi_free_callback / FFI.Callback.free

**Deprecated alias**: Prefer `FFI.Callback.free`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_ffi_free_callback(callback: pointer | integer) -> nil`

**Return**: Releases a callback created by `os_ffi_create_callback`.

**Notes**: Stop native calls into the callback before freeing it. Freeing a
callback while it is executing reports a runtime error.

**Tier**: Inferred

**Source**: `src/builtins/FFI/FFICallback.cpp`

### os_is_callback / FFI.Callback.isCallback

**Deprecated alias**: Prefer `FFI.Callback.isCallback`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_is_callback(value: pointer | integer) -> bool`

**Return**: Whether the address is a currently tracked callback.

**Tier**: Inferred

**Example**:
```ez
when os_is_callback(callback) {
    os_ffi_free_callback(callback)
}
```

**Source**: `src/builtins/FFI/FFICallback.cpp`

### os_read_string_ptr_n / FFI.Memory.readStringN

**Deprecated alias**: Prefer `FFI.Memory.readStringN`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_read_string_ptr_n(pointer: pointer | integer, maxBytes: number) -> string`

**Return**: A string read up to the first NUL byte or `maxBytes`, whichever
comes first.

**Notes**: `maxBytes` is an upper bound, not a promise that the whole range is
readable. Tracked `os_alloc` blocks further limit the read to their remaining
size.

**Tier**: Inferred

**Example**:
```ez
text = os_read_string_ptr_n(ptr, 256)
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_struct_alloc / FFI.Struct.alloc

**Deprecated alias**: Prefer `FFI.Struct.alloc`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_struct_alloc(layout: string[]) -> buffer`

**Return**: A zero-initialized buffer sized and padded for the C struct layout.

**Notes**: Supported field types are `i8`, `u8`, `i16`, `u16`, `i32`, `u32`,
`i64`, `u64`, `f32`, `f64`, and `ptr`. Field order in the array is struct
field order; native C alignment and trailing padding are applied.

**Tier**: Inferred

**Example**:
```ez
layout = ["i32", "f64"]
buffer = os_struct_alloc(layout)
```

**Source**: `src/builtins/FFI/FFIStruct.cpp`

### os_struct_pack / FFI.Struct.pack

**Deprecated alias**: Prefer `FFI.Struct.pack`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_struct_pack(layout: string[], values: any[], buffer?: buffer) -> buffer`

**Return**: The supplied buffer, or a newly allocated buffer, containing the
packed struct fields.

**Notes**: Values correspond to layout fields by index. If a buffer is
provided, it must be large enough for the computed struct size.

**Tier**: Inferred

**Example**:
```ez
packed = os_struct_pack(["i32", "f64"], [7, 2.5])
```

**Source**: `src/builtins/FFI/FFIStruct.cpp`

### os_struct_unpack / FFI.Struct.unpack

**Deprecated alias**: Prefer `FFI.Struct.unpack`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_struct_unpack(layout: string[], source: buffer | pointer | integer) -> any[]`

**Return**: Field values in layout order.

**Notes**: A buffer must be large enough for the computed struct size. Pointer
reads are unsafe for untracked native memory.

**Tier**: Inferred

**Example**:
```ez
values = os_struct_unpack(["i32", "f64"], packed)
```

**Source**: `src/builtins/FFI/FFIStruct.cpp`

---

## Concurrency Builtins

### mutex

**Signature**: `mutex() -> mutex`

**Return**: New mutex object

**Tier**: Inferred

**Example**:
```ez
m = mutex()
```

**Source**: `src/builtins/core/Concurrency.cpp`

### lock

**Signature**: `lock(mutex: mutex, fn: function) -> any`

**Return**: Function result

**Tier**: Inferred

**Example**:
```ez
result = lock(m, || {
    // Critical section
    return 42
})
```

**Source**: `src/builtins/core/Concurrency.cpp`

### wait

**Signature**: `wait(ms: number) -> nil`

**Return**: nil

**Tier**: Confirmed (`Test/test_async_v2.ez`)

**Example**:
```ez
wait(1000)  // Sleep for 1 second
```

**Source**: `src/builtins/core/Concurrency.cpp`

### waitAsync

**Signature**: `waitAsync(ms: number) -> future`

**Return**: Future that resolves after ms milliseconds

**Tier**: Inferred

**Example**:
```ez
fut = waitAsync(1000)
```

**Source**: `src/builtins/core/Concurrency.cpp`

### spawn

**Signature**: `spawn(fn: function, ...args: any, isDaemon=false) -> future`

**Return**: Future for spawned thread

**Tier**: Confirmed

**Example**:
```ez
// Normal thread (blocks exit)
fut = spawn(|| { return "result" })

// Daemon thread (dies with main thread)
fut2 = spawn(|| { while true {} }, true) 
// or
fut3 = spawn(func, { "daemon": true })
```

**Source**: `src/builtins/core/Concurrency.cpp`

### await

**Signature**: `await(fut: future) -> any`

**Return**: Future result

**Tier**: Confirmed (`Test/test_async_v2.ez`)

**Example**:
```ez
result = await(fut)
```

**Source**: `src/builtins/core/GC.cpp`

### sync

**Signature**: `sync(fut: future) -> any`

**Return**: Future result (alias for await)

**Tier**: Inferred

**Example**:
```ez
result = sync(fut)
```

**Source**: `src/builtins/core/GC.cpp`

### cancel

**Signature**: `cancel(fut: future) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
cancel(fut)
```

**Source**: `src/builtins/core/GC.cpp`

### awaitAll

**Signature**: `awaitAll(futures: array) -> array`

**Return**: Array of results

**Tier**: Inferred

**Example**:
```ez
results = awaitAll([fut1, fut2, fut3])
```

**Source**: `src/builtins/core/GC.cpp`

### awaitAny

**Signature**: `awaitAny(futures: array) -> any`

**Return**: Result of the first future to **settle**

**Tier**: Inferred

**Notes**: Settle, not succeed — if the first to finish threw, `awaitAny` throws. An empty array is an error. For "first one that worked", use `any()` from the `thread` package.

**Example**:
```ez
result = awaitAny([fut1, fut2, fut3])
```

**Source**: `src/builtins/core/GC.cpp`

### isDone

**Signature**: `isDone(future: Future) -> bool`

**Return**: Whether the future has finished, without blocking

**Tier**: Confirmed

**Notes**: For progress reporting and for waiting with a deadline without committing to a blocking `await`.

**Example**:
```ez
f = spawn(work)
when not isDone(f) { out "still running" }
```

**Source**: `src/builtins/core/GC.cpp`

### Futures and errors

If a spawned task throws, the failure is recorded **on its future**: awaiting it
re-raises the error, so it is catchable at the call site.

```ez
try {
    await(spawn(mightFail))
} catch (e) {
    out "failed: " + str(e.message)
}
```

An error that crossed a future boundary arrives as an exception **instance** —
read `e.message`, since `str()` on an instance yields `<instance>`. A local
`throw "text"` is caught as a plain string.

### Atomic Class

**Methods**:
- `init(initial: number)` - Initialize atomic value
- `get() -> number` - Get current value
- `set(value: number) -> number` - Set value
- `add(value: number) -> number` - Add and return new value
- `sub(value: number) -> number` - Subtract and return new value

**Tier**: Inferred

**Example**:
```ez
a = Atomic()
a.init(0)
a.add(1)
out a.get()  // Returns 1
```

**Source**: `src/builtins/core/Concurrency.cpp`

### Channel Class

A blocking queue backed by a real mutex and condition variable — receivers sleep
in the OS rather than polling.

**Methods**:
- `send(value: any) -> bool` - Append a value and wake one receiver
- `receive() -> any` - Block until a value is available; `nil` if closed and drained
- `receiveTimeout(ms: number) -> any` - Block up to `ms`; `nil` on timeout
- `tryReceive() -> any` - Take a value only if one is queued; never blocks
- `size() -> integer` - Values currently queued
- `isClosed() -> bool` - Whether the channel is closed
- `close() -> bool` - Close, waking every receiver

**Tier**: Confirmed

**Notes**: `Channel()` is already constructed — do **not** call `ch.init()` afterwards, as that replaces the underlying queue. A queued `nil` cannot be told apart from "empty" by `tryReceive`/`receiveTimeout`, so send a token value rather than `nil` when signalling.

**Example**:
```ez
ch = Channel()
ch.send("hello")
msg = ch.receive()            # "hello"

ch.tryReceive()               # nil — nothing queued
ch.receiveTimeout(100)        # nil after 100ms
ch.close()
```

**Source**: `src/builtins/core/Concurrency.cpp`

---

## Buffer Builtins

### buffer

**Signature**: `buffer(size: number) -> buffer` or `buffer(string: string) -> buffer`

**Return**: New buffer

**Tier**: Confirmed (`Test/test_buffer.ez`)

**Example**:
```ez
buf = buffer(10)
buf2 = buffer("hello")
```

**Source**: `src/builtins/buffer/Buffer.cpp`

### buf_size

**Signature**: `buf_size(buf: buffer) -> integer`

**Return**: Buffer size

**Tier**: Confirmed (`Test/test_buffer.ez`)

**Example**:
```ez
size = buf_size(buf)
```

**Source**: `src/builtins/buffer/Buffer.cpp`

### buf_fill

**Signature**: `buf_fill(buf: buffer, value: number) -> buffer`

**Return**: Modified buffer

**Tier**: Confirmed (`Test/test_buffer.ez`)

**Example**:
```ez
buf_fill(buf, 0)
```

**Source**: `src/builtins/buffer/Buffer.cpp`

### buf_copy

**Signature**: `buf_copy(src: buffer, dest: buffer, targetStart?: number, srcStart?: number, srcEnd?: number) -> integer`

**Return**: Number of bytes copied

**Tier**: Confirmed (`Test/test_buffer.ez`)

**Example**:
```ez
copied = buf_copy(src, dest, 2)
```

**Source**: `src/builtins/buffer/Buffer.cpp`

### buf_to_str

**Signature**: `buf_to_str(buf: buffer) -> string`

**Return**: String from buffer

**Tier**: Confirmed (`Test/test_buffer.ez`)

**Example**:
```ez
str = buf_to_str(buf)
```

**Source**: `src/builtins/buffer/Buffer.cpp`

### os_buffer_from_ptr / Buffer.fromPointer

**Deprecated alias**: Prefer `Buffer.fromPointer`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_buffer_from_ptr(ptr: pointer | integer, size: number) -> buffer`

**Return**: Buffer from memory pointer

**Tier**: Inferred

**Example**:
```ez
buf = os_buffer_from_ptr(ptr, 1024)
```

**Source**: `src/builtins/buffer/Buffer.cpp`

### os_buffer_addr / Buffer.address

**Deprecated alias**: Prefer `Buffer.address`. This top-level name will be removed in a future release; calling it emits a warning.


**Signature**: `os_buffer_addr(buf: buffer) -> integer`

**Return**: Buffer memory address

**Tier**: Inferred

**Example**:
```ez
addr = os_buffer_addr(buf)
```

**Source**: `src/builtins/buffer/Buffer.cpp`

---

## GC Builtins

### gc_disable

**Signature**: `gc_disable() -> bool`

**Return**: true

**Tier**: Inferred

**Example**:
```ez
gc_disable()
```

**Source**: `src/builtins/core/GC.cpp`

### gc_enable

**Signature**: `gc_enable() -> bool`

**Return**: true

**Tier**: Inferred

**Example**:
```ez
gc_enable()
```

**Source**: `src/builtins/core/GC.cpp`

### gc_collect

**Signature**: `gc_collect() -> bool`

**Return**: true

**Tier**: Inferred

**Example**:
```ez
gc_collect()
```

**Source**: `src/builtins/core/GC.cpp`

### gc_set_thresholds

**Signature**: `gc_set_thresholds(minor: number, major: number) -> bool`

**Return**: true on success

**Tier**: Inferred

**Example**:
```ez
gc_set_thresholds(2000, 10000)
```

**Source**: `src/builtins/core/GC.cpp`

### gc_tracked

**Signature**: `gc_tracked() -> integer`

**Return**: Number of objects currently tracked by the cycle collector.

**Tier**: Inferred

**Example**:
```ez
out gc_tracked()
```

**Source**: `src/builtins/core/GC.cpp`

### gc_cycles_collected

**Signature**: `gc_cycles_collected() -> integer`

**Return**: Cumulative number of cycles collected by the cycle collector.

**Tier**: Inferred

**Example**:
```ez
out gc_cycles_collected()
```

**Source**: `src/builtins/core/GC.cpp`

### exit

**Signature**: `exit(code?: number) -> nil`

**Return**: nil (terminates program)

**Tier**: Inferred

**Example**:
```ez
exit(0)
```

**Source**: `src/builtins/core/GC.cpp`

### clock

**Signature**: `clock() -> number`

**Return**: Current time in milliseconds

**Tier**: Confirmed (`Test/test_async_v2.ez`)

**Example**:
```ez
start = clock()
```

**Source**: `src/builtins/core/GC.cpp`

### stop

**Signature**: `stop(ms: number) -> nil`

**Return**: nil (alias for wait)

**Tier**: Inferred

**Example**:
```ez
stop(1000)
```

**Source**: `src/builtins/core/GC.cpp`

### Exception Class

**Methods**:
- `init(message?: string)` - Initialize exception

**Tier**: Inferred

**Example**:
```ez
e = Exception()
e.init("Something went wrong")
```

**Source**: `src/builtins/core/Exceptions.cpp`

---

## Console Builtins

### clear / console_clear

**Signature**: `clear() -> nil`, `console_clear() -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
clear()
```

**Source**: `src/builtins/io/Console.cpp`

### color / console_color

**Signature**: `color(code: number) -> nil`, `console_color(code: number) -> nil`

**Return**: nil

Color codes range from 0 to 15.

**Tier**: Inferred

**Example**:
```ez
color(14)  // Yellow
```

**Source**: `src/builtins/io/Console.cpp`

### reset / console_reset

**Signature**: `reset() -> nil`, `console_reset() -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
reset()
```

**Source**: `src/builtins/io/Console.cpp`

### gotoxy / console_cursor_pos

**Signature**: `gotoxy(x: number, y: number) -> nil`, `console_cursor_pos(x: number, y: number) -> nil`

**Return**: nil

Coordinates are zero-based.

**Tier**: Inferred

**Example**:
```ez
gotoxy(10, 5)
```

**Source**: `src/builtins/io/Console.cpp`

### getch / console_read_key

**Signature**: `getch() -> string`, `console_read_key() -> string`

**Return**: Single character string

Blocks until one character is read from the console.

**Tier**: Inferred

**Example**:
```ez
c = getch()
```

**Source**: `src/builtins/io/Console.cpp`

### console_title / title

**Signature**: `console_title(title: string) -> nil`, `title(title: string) -> nil`

**Return**: nil; sets the terminal or console window title.

**Tier**: Inferred

**Example**:
```ez
console_title("EZ app")
```

**Source**: `src/builtins/io/Console.cpp`

### console_hide_cursor

**Signature**: `console_hide_cursor(hide?: bool) -> nil`

**Return**: nil; hides the cursor by default, or shows it when passed `false`.

**Tier**: Inferred

**Example**:
```ez
console_hide_cursor(true)
console_hide_cursor(false)
```

**Source**: `src/builtins/io/Console.cpp`

### console_size

**Signature**: `console_size() -> integer[]`

**Return**: A two-element array `[columns, rows]`. If the terminal size cannot
be queried, the fallback is `[80, 24]`.

**Tier**: Inferred

**Example**:
```ez
size = console_size()
out size[0]
```

**Source**: `src/builtins/io/Console.cpp`

---

## GUI Builtins (Windows)

The native GUI builtins are registered only on Windows. Window and widget
handles are numeric values returned by their creation functions; positions and
sizes are measured in pixels.

### gui_create_window

**Signature**: `gui_create_window(title: string, width: number, height: number) -> handle` or `gui_create_window(title: string, x: number, y: number, width: number, height: number) -> handle`

**Return**: Window handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_set_title

**Signature**: `gui_set_title(window: handle, title: string) -> nil`

**Return**: Sets the window title.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_resize

**Signature**: `gui_resize(window: handle, width: number, height: number) -> nil`

**Return**: Resizes the window without moving it.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_get_size

**Signature**: `gui_get_size(window: handle) -> number[]`

**Return**: Client-area dimensions as `[width, height]`.

**Tier**: Inferred

**Source**: `src/gui/GUI_Drawing.cpp`

### gui_get_pos

**Signature**: `gui_get_pos(window: handle) -> number[]`

**Return**: Screen position as `[x, y]`.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_center_window

**Signature**: `gui_center_window(window: handle) -> nil`

**Return**: Centers the window on the screen.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_set_always_on_top

**Signature**: `gui_set_always_on_top(window: handle, enabled: number) -> nil`

**Return**: Enables or disables the topmost window style.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_set_opacity

**Signature**: `gui_set_opacity(window: handle, alpha: number) -> nil`

**Return**: Sets window opacity using an 8-bit alpha value.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_minimize

**Signature**: `gui_minimize(window: handle) -> nil`

**Return**: Minimizes the window.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_maximize

**Signature**: `gui_maximize(window: handle) -> nil`

**Return**: Maximizes the window.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_restore

**Signature**: `gui_restore(window: handle) -> nil`

**Return**: Restores the window from its minimized or maximized state.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_set_icon

**Signature**: `gui_set_icon(window: handle, path: string) -> nil`

**Return**: Sets the window icon from an image file.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_set_min_size

**Signature**: `gui_set_min_size(window: handle, width: number, height: number) -> nil`

**Return**: Sets the minimum track size for the window.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_accept_drop

**Signature**: `gui_accept_drop(window: handle) -> nil`

**Return**: Enables file-drop delivery to the window.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_luminance

**Signature**: `gui_luminance(red: number, green: number, blue: number) -> number`

**Return**: Relative luminance in the range 0 to 1.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_on

**Signature**: `gui_on(handle: number, event: string, callback: callable) -> nil`

**Return**: Registers a callback for a GUI event on a window or widget.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_set_timer

**Signature**: `gui_set_timer(window: handle, intervalMs: number, callback: callable) -> number`

**Return**: Timer identifier.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_kill_timer

**Signature**: `gui_kill_timer(window: handle, timerId: number) -> nil`

**Return**: Stops a timer and removes its callback.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_run

**Signature**: `gui_run() -> nil`

**Return**: Runs the blocking native window message loop.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_process_events

**Signature**: `gui_process_events() -> nil`

**Return**: Processes currently queued window events without waiting.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_create_button

**Signature**: `gui_create_button(parent: handle, text: string, x: number, y: number, width: number, height: number, callback: callable) -> handle`

**Return**: Button widget handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_create_label

**Signature**: `gui_create_label(parent: handle, text: string, x: number, y: number, width: number, height: number) -> handle`

**Return**: Label widget handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_create_input

**Signature**: `gui_create_input(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Single-line text input handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_create_dropdown

**Signature**: `gui_create_dropdown(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Dropdown widget handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_create_panel

**Signature**: `gui_create_panel(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Child panel handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_create_scroll_panel

**Signature**: `gui_create_scroll_panel(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Scrollable child panel handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_set_scroll_range

**Signature**: `gui_set_scroll_range(panel: handle, horizontalMax: number, verticalMax: number) -> nil`

**Return**: Sets the scrollable range for both axes.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_clear_widgets

**Signature**: `gui_clear_widgets(parent: handle) -> nil`

**Return**: Destroys all child widgets of the specified parent.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_create_tabs

**Signature**: `gui_create_tabs(parent: handle, x: number, y: number, width: number, height: number, callback: callable) -> handle`

**Return**: Tab control handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_add_tab

**Signature**: `gui_add_tab(tabs: handle, title: string) -> nil`

**Return**: Adds a tab to the control.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_get_tab_selected

**Signature**: `gui_get_tab_selected(tabs: handle) -> number`

**Return**: Selected tab index, or -1 when none is selected.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_show

**Signature**: `gui_show(handle: number) -> nil`

**Return**: Shows and raises the window or widget.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_hide

**Signature**: `gui_hide(handle: number) -> nil`

**Return**: Hides the window or widget.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_add_dropdown_item

**Signature**: `gui_add_dropdown_item(dropdown: handle, text: string) -> nil`

**Return**: Adds an option to a dropdown.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_get_dropdown_selected

**Signature**: `gui_get_dropdown_selected(dropdown: handle) -> string`

**Return**: Selected option text, or an empty string when no item is selected.

**Tier**: Inferred

**Source**: `src/gui/GUI_Core.cpp`

### gui_create_textarea

**Signature**: `gui_create_textarea(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Multiline text area handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_groupbox

**Signature**: `gui_create_groupbox(parent: handle, title: string, x: number, y: number, width: number, height: number) -> handle`

**Return**: Group box handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_separator

**Signature**: `gui_create_separator(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Horizontal separator widget handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_tooltip

**Signature**: `gui_set_tooltip(handle: number, text: string) -> nil`

**Return**: Attaches a tooltip to a widget.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_color

**Signature**: `gui_set_color(handle: number, backgroundRed: number, backgroundGreen: number, backgroundBlue: number, textRed: number, textGreen: number, textBlue: number) -> nil`

**Return**: Sets widget background and text colors using RGB components.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_font

**Signature**: `gui_set_font(handle: number, name: string, size: number) -> nil`

**Return**: Sets the widget font.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_value

**Signature**: `gui_set_value(handle: number, value: string) -> nil`

**Return**: Sets a widget's displayed text.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_get_value

**Signature**: `gui_get_value(handle: number) -> string`

**Return**: Current widget text as UTF-8.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_callback

**Signature**: `gui_set_callback(handle: number, callback: callable) -> nil`

**Return**: Registers the widget's legacy callback.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_pos

**Signature**: `gui_set_pos(handle: number, x: number, y: number, width: number, height: number) -> nil`

**Return**: Sets widget position and dimensions.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_enabled

**Signature**: `gui_set_enabled(handle: number, enabled: number) -> nil`

**Return**: Enables or disables a widget; use 1 to enable and 0 to disable.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_checkbox

**Signature**: `gui_create_checkbox(parent: handle, text: string, x: number, y: number, width: number, height: number) -> handle`

**Return**: Checkbox widget handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_radio

**Signature**: `gui_create_radio(parent: handle, text: string, x: number, y: number, width: number, height: number, groupStart: number) -> handle`

**Return**: Radio button handle. Set `groupStart` to 1 for the first button in a group.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_get_checked

**Signature**: `gui_get_checked(handle: number) -> number`

**Return**: Native checkbox or radio check state.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_checked

**Signature**: `gui_set_checked(handle: number, state: number) -> nil`

**Return**: Sets the checkbox or radio check state.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_slider

**Signature**: `gui_create_slider(parent: handle, x: number, y: number, width: number, height: number, min: number, max: number) -> handle`

**Return**: Slider widget handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_get_slider

**Signature**: `gui_get_slider(handle: number) -> number`

**Return**: Current slider position.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_slider

**Signature**: `gui_set_slider(handle: number, value: number) -> nil`

**Return**: Sets the slider position.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_progress

**Signature**: `gui_create_progress(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Progress bar handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_progress

**Signature**: `gui_set_progress(handle: number, value: number) -> nil`

**Return**: Sets the progress position.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_progress_range

**Signature**: `gui_set_progress_range(handle: number, min: number, max: number) -> nil`

**Return**: Sets the progress bar range.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_listview

**Signature**: `gui_create_listview(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Report-style list view handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_listview_add_column

**Signature**: `gui_listview_add_column(list: handle, title: string, width: number) -> nil`

**Return**: Adds a left-aligned column to a list view.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_listview_add_row

**Signature**: `gui_listview_add_row(list: handle, values: string[]) -> number`

**Return**: Inserted row index, or nil if the values are invalid or empty.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_listview_clear

**Signature**: `gui_listview_clear(list: handle) -> nil`

**Return**: Removes all rows from a list view.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_listview_get_selected

**Signature**: `gui_listview_get_selected(list: handle) -> number`

**Return**: Selected row index, or -1 when no row is selected.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_listview_get_row

**Signature**: `gui_listview_get_row(list: handle, row: number) -> string[]`

**Return**: Text in the specified row, in column order.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_listview_remove_row

**Signature**: `gui_listview_remove_row(list: handle, row: number) -> nil`

**Return**: Removes the specified row.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_treeview

**Signature**: `gui_create_treeview(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Tree view handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_treeview_add

**Signature**: `gui_treeview_add(tree: handle, parentItem: number, text: string) -> number`

**Return**: Native tree item handle. Pass 0 as `parentItem` to add a root item.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_treeview_get_selected

**Signature**: `gui_treeview_get_selected(tree: handle) -> string`

**Return**: Selected item text, or an empty string when no item is selected.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_treeview_clear

**Signature**: `gui_treeview_clear(tree: handle) -> nil`

**Return**: Removes all tree items.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_datepicker

**Signature**: `gui_create_datepicker(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Date-picker widget handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_datepicker_get

**Signature**: `gui_datepicker_get(handle: number) -> number[]`

**Return**: Date as `[year, month, day]`.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_datepicker_set

**Signature**: `gui_datepicker_set(handle: number, year: number, month: number, day: number) -> nil`

**Return**: Sets the selected date.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_spinner

**Signature**: `gui_create_spinner(parent: handle, x: number, y: number, width: number, height: number, min: number, max: number) -> handle`

**Return**: Numeric spinner handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_spinner_get

**Signature**: `gui_spinner_get(handle: number) -> number`

**Return**: Current spinner value.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_spinner_set

**Signature**: `gui_spinner_set(handle: number, value: number) -> nil`

**Return**: Sets the spinner value.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_image

**Signature**: `gui_create_image(parent: handle, path: string, x: number, y: number, width: number, height: number) -> handle`

**Return**: Image widget handle. The implementation loads bitmap files.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_image

**Signature**: `gui_set_image(handle: number, path: string) -> nil`

**Return**: Loads and displays a bitmap file in an image widget.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_create_loading_spinner

**Signature**: `gui_create_loading_spinner(parent: handle, x: number, y: number, size: number) -> handle`

**Return**: Animated loading-spinner handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_start_loading_spinner

**Signature**: `gui_start_loading_spinner(handle: number) -> nil`

**Return**: Shows and starts the spinner animation.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_stop_loading_spinner

**Signature**: `gui_stop_loading_spinner(handle: number) -> nil`

**Return**: Stops and hides the spinner animation.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_set_loading_spinner_color

**Signature**: `gui_set_loading_spinner_color(handle: number, red: number, green: number, blue: number) -> nil`

**Return**: Sets the spinner color using RGB components.

**Tier**: Inferred

**Source**: `src/gui/GUI_Widgets.cpp`

### gui_open_file_dialog

**Signature**: `gui_open_file_dialog(title: string, filter: string) -> string`

**Return**: Selected path, or an empty string if the dialog is cancelled.

**Notes**: `filter` uses the Windows common-dialog filter format, for example
`"Images\0*.png\0All files\0*.*\0"`.

**Tier**: Inferred

**Source**: `src/gui/GUI_Dialogs.cpp`

### gui_save_file_dialog

**Signature**: `gui_save_file_dialog(title: string, filter: string) -> string`

**Return**: Selected save path, or an empty string if the dialog is cancelled.

**Tier**: Inferred

**Source**: `src/gui/GUI_Dialogs.cpp`

### gui_choose_color

**Signature**: `gui_choose_color() -> string`

**Return**: Selected color as `#RRGGBB`, or an empty string if cancelled.

**Tier**: Inferred

**Source**: `src/gui/GUI_Dialogs.cpp`

### gui_clipboard_get

**Signature**: `gui_clipboard_get() -> string`

**Return**: Clipboard text, or an empty string if unavailable.

**Tier**: Inferred

**Source**: `src/gui/GUI_Dialogs.cpp`

### gui_clipboard_set

**Signature**: `gui_clipboard_set(text: string) -> bool`

**Return**: true if the text was copied successfully.

**Tier**: Inferred

**Source**: `src/gui/GUI_Dialogs.cpp`

### gui_begin_draw

**Signature**: `gui_begin_draw(handle: number) -> nil`

**Return**: Creates a buffered drawing surface for the window or widget.

**Tier**: Inferred

**Source**: `src/gui/GUI_Drawing.cpp`

### gui_end_draw

**Signature**: `gui_end_draw(handle: number) -> nil`

**Return**: Copies the buffered drawing surface to the window.

**Tier**: Inferred

**Source**: `src/gui/GUI_Drawing.cpp`

### gui_clear

**Signature**: `gui_clear(handle: number, red: number, green: number, blue: number) -> nil`

**Return**: Fills the drawing surface with an RGB color.

**Tier**: Inferred

**Source**: `src/gui/GUI_Drawing.cpp`

### gui_draw_rect

**Signature**: `gui_draw_rect(handle: number, x: number, y: number, width: number, height: number, red: number, green: number, blue: number) -> nil`

**Return**: Fills a rectangle using an RGB color.

**Tier**: Inferred

**Source**: `src/gui/GUI_Drawing.cpp`

### gui_draw_circle

**Signature**: `gui_draw_circle(handle: number, centerX: number, centerY: number, radius: number, red: number, green: number, blue: number) -> nil`

**Return**: Fills a circle using an RGB color.

**Tier**: Inferred

**Source**: `src/gui/GUI_Drawing.cpp`

### gui_draw_text

**Signature**: `gui_draw_text(handle: number, text: string, x: number, y: number, size: number, red: number, green: number, blue: number) -> nil`

**Return**: Draws text in Arial using the specified size and RGB color.

**Tier**: Inferred

**Source**: `src/gui/GUI_Drawing.cpp`

### gui_is_key_down

**Signature**: `gui_is_key_down(keyCode: number) -> number`

**Return**: 1 if the Windows virtual key is down; otherwise 0.

**Tier**: Inferred

**Source**: `src/gui/GUI_Drawing.cpp`

### gui_create_menubar

**Signature**: `gui_create_menubar(window: handle) -> number`

**Return**: Native menu handle attached to the window.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

### gui_add_menu

**Signature**: `gui_add_menu(parentMenu: number, title: string) -> number`

**Return**: Handle for the new submenu.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

### gui_add_menu_item

**Signature**: `gui_add_menu_item(menu: number, title: string) -> number`

**Return**: Command ID for the new menu item; pass it to `gui_set_menu_callback`.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

### gui_add_menu_separator

**Signature**: `gui_add_menu_separator(menu: number) -> nil`

**Return**: Adds a separator to the menu.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

### gui_set_menu_callback

**Signature**: `gui_set_menu_callback(commandId: number, callback: callable) -> nil`

**Return**: Registers the callback invoked for a menu command.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

### gui_create_context_menu

**Signature**: `gui_create_context_menu() -> number`

**Return**: New native context-menu handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

### gui_show_context_menu

**Signature**: `gui_show_context_menu(menu: number, x: number, y: number) -> nil`

**Return**: Displays the context menu at the specified client coordinates.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

### gui_create_statusbar

**Signature**: `gui_create_statusbar(parent: handle) -> handle`

**Return**: Status-bar widget handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

### gui_set_status_text

**Signature**: `gui_set_status_text(statusbar: handle, text: string) -> nil`

**Return**: Sets the status-bar text.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

### gui_create_toolbar

**Signature**: `gui_create_toolbar(parent: handle, x: number, y: number, width: number, height: number) -> handle`

**Return**: Toolbar widget handle.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

### gui_add_toolbar_button

**Signature**: `gui_add_toolbar_button(toolbar: handle, text: string, callback: callable) -> nil`

**Return**: Adds a toolbar button with a callback.

**Tier**: Inferred

**Source**: `src/gui/GUI_Menu.cpp`

---

## Network Builtins

### url_encode

**Signature**: `url_encode(s: string) -> string`

**Return**: URL-encoded string

**Tier**: Inferred

**Example**:
```ez
encoded = url_encode("hello world")
```

**Source**: `src/builtins/net/Net.cpp`

### url_decode

**Signature**: `url_decode(s: string) -> string`

**Return**: URL-decoded string

**Tier**: Inferred

**Example**:
```ez
decoded = url_decode(encoded)
```

**Source**: `src/builtins/net/Net.cpp`

### urlEncode

**Signature**: `urlEncode(value: string) -> string`

**Return**: Form-style URL-encoded string; spaces become `+`.

**Tier**: Inferred

**Example**:
```ez
encoded = urlEncode("hello world")
```

**Source**: `src/builtins/string/Encoding.cpp`

### urlDecode

**Signature**: `urlDecode(value: string) -> string`

**Return**: Form-style URL-decoded string; `+` becomes a space.

**Tier**: Inferred

**Example**:
```ez
decoded = urlDecode("hello+world")
```

**Source**: `src/builtins/string/Encoding.cpp`

### http_get

**Signature**: `http_get(url: string, options?: dict) -> string`

**Return**: Response body

**Tier**: Inferred

**Example**:
```ez
response = http_get("https://example.com")
```

**Source**: `src/builtins/net/Net.cpp`

### http_post

**Signature**: `http_post(url: string, body: string, options?: dict) -> string`

**Return**: Response body

**Tier**: Inferred

**Example**:
```ez
response = http_post("https://example.com", '{"key":"value"}')
```

**Source**: `src/builtins/net/Net.cpp`

### fetch

**Signature**: `fetch(url: string, options?: dict) -> future`

**Options**: `method`, `body`, `headers`, `insecure`, `timeout` (seconds), `meta` (`bool`), `outFile` / `file` (string path or open writable `File`), `onProgress` (`task(progress)` receiving `{ loaded, total, percent }`).

**Return**: Future resolving to response body string (default), or `{ status, bytesWritten, file, headers, body }` when `outFile`/`file` or `meta: true` is used, or `{ error }` on failure.

**Tier**: Inferred

**Example**:
```ez
fut = fetch("https://example.com")
response = await fut

// Streaming download to File with progress callback
f = File("out.bin", "wb", true)
res = await fetch("https://example.com/data.bin", {
    "outFile": f,
    "onProgress": |p| => out str(p["loaded"]) + " bytes"
})
f.close()
```

**Source**: `src/builtins/net/Net.cpp`

---

## Socket & WebSocket Builtins (libuv)

### tcp_listen

**Signature**: `tcp_listen(host: string, port: int) -> future<TcpListener>`

**Return**: Future resolving to a `TcpListener` bound to `host:port` (use port `0` for ephemeral port).

**Tier**: Inferred

**Example**:
```ez
listener = await tcp_listen("127.0.0.1", 0)
out "Listening on " + str(listener.port())
conn = await listener.accept()
```

**Source**: `src/builtins/net/Sockets.cpp`

---

### tcp_connect

**Signature**: `tcp_connect(host: string, port: int) -> future<TcpSocket>`

**Return**: Future resolving to a connected `TcpSocket`.

**Tier**: Inferred

**Example**:
```ez
sock = await tcp_connect("127.0.0.1", 8080)
await sock.write("HELLO\n")
reply = await sock.read()
sock.close()
```

**Source**: `src/builtins/net/Sockets.cpp`

---

### udp_bind

**Signature**: `udp_bind(host: string, port: int) -> future<UdpSocket>`

**Return**: Future resolving to a bound `UdpSocket`.

**Tier**: Inferred

**Example**:
```ez
sock = await udp_bind("127.0.0.1", 0)
await sock.send("127.0.0.1", 9000, "ping")
pkt = await sock.recv()
sock.close()
```

**Source**: `src/builtins/net/Sockets.cpp`

---

### ws_connect

**Signature**: `ws_connect(url: string, options?: dict) -> future<WebSocket>`

**Return**: Future resolving to a connected `WebSocket` (`ws://` or `wss://`).

**Tier**: Inferred

**Example**:
```ez
ws = await ws_connect("wss://echo.websocket.events")
await ws.send("hello")
msg = await ws.recv()
ws.close()
```

**Source**: `src/builtins/net/Sockets.cpp`

---

### ws_accept_key

**Signature**: `ws_accept_key(secWebSocketKey: string) -> string`

**Return**: RFC 6455 `Sec-WebSocket-Accept` header value for server-side WebSocket handshake.

**Tier**: Inferred

**Source**: `src/builtins/net/Sockets.cpp`

---

### net_select

**Signature**: `net_select(futures: array<future>) -> future<int>`

**Return**: Future resolving to the index (`0..len-1`) of the first Future in `futures` that becomes ready, without blocking the event loop.

**Tier**: Inferred

**Source**: `src/builtins/net/Sockets.cpp`

---

### TcpListener Methods

- `accept() -> future<TcpSocket>`
- `port() -> int`
- `host() -> string`
- `isListening() -> bool`
- `close() -> nil`

### TcpSocket Methods

- `read(maxBytes?: int) -> future<string>`
- `readBytes(maxBytes?: int) -> future<array<int>>`
- `readBuffer(maxBytes?: int) -> future<buffer>`
- `write(data: string | buffer | array<int>) -> future<int>`
- `close() -> nil`
- `isOpen() -> bool`
- `isReadable() -> bool`
- `remoteAddress() -> dict` (`{ host, port }`)
- `localAddress() -> dict` (`{ host, port }`)
- `setNoDelay(enabled: bool) -> bool`

### UdpSocket Methods

- `send(host: string, port: int, data: string | buffer | array<int>) -> future<int>`
- `recv() -> future<dict>` (`{ data, buffer, host, port }`)
- `port() -> int`
- `isOpen() -> bool`
- `close() -> nil`

### WebSocket Methods

- `send(text: string) -> future<int>`
- `sendBytes(bytes: string | buffer | array<int>) -> future<int>`
- `ping(data?: string) -> future<int>`
- `recv() -> future<dict | nil>` (`{ type, data, buffer }`)
- `close(code?: int, reason?: string) -> nil`
- `isOpen() -> bool`

---

## HTTP Builtins

### http_parse_request

**Signature**: `http_parse_request(request: string) -> dict`

**Return**: Parsed HTTP request dictionary

**Tier**: Inferred

**Example**:
```ez
parsed = http_parse_request("GET / HTTP/1.1\r\nHost: example.com\r\n\r\n")
```

**Source**: `src/builtins/net/Http.cpp`

---

## Test and Model Diagnostic Builtins

### assert

**Signature**: `assert(condition: any, message?: string) -> nil`

**Return**: nil when the condition is truthy. Otherwise throws
`AssertionError`, optionally including the message.

**Tier**: Confirmed (`Test/test_integers.ez` and other tests)

**Example**:
```ez
assert(2 + 2 == 4, "addition")
```

**Source**: `src/testing/TestRunner.cpp`

### ez_register_test

**Signature**: `ez_register_test(name: string, body: closure) -> nil`

**Return**: Registers a named test closure when running in test mode; otherwise
does nothing.

**Tier**: Inferred

**Source**: `src/testing/TestRunner.cpp`

### audit

**Signature**: `audit(instance: instance) -> dictionary[]`

**Return**: Audit entries with `field`, `old`, `new`, `via`, and `timestamp`
fields. The instance must use `@audited`.

**Tier**: Inferred

**Source**: `src/vm/BytecodeVM.cpp`

### audit_clear

**Signature**: `audit_clear(instance: instance) -> nil`

**Return**: Clears the instance audit log, if it has one.

**Tier**: Inferred

**Source**: `src/vm/BytecodeVM.cpp`

### audit_since

**Signature**: `audit_since(instance: instance, timestamp: number) -> dictionary[]`

**Return**: Audit entries whose timestamp is greater than or equal to the
provided value. The instance must use `@audited`.

**Tier**: Inferred

**Source**: `src/vm/BytecodeVM.cpp`

### snapshot

**Signature**: `snapshot(instance: instance) -> dictionary`

**Return**: Shallow copy of the instance properties. The instance must use
`@snapshot`.

**Tier**: Confirmed (`Test/HandwrittenTests/decorator_59_snapshot_edge.ez`)

**Example**:
```ez
saved = snapshot(value)
```

**Source**: `src/vm/BytecodeVM.cpp`

### rollback

**Signature**: `rollback(instance: instance, saved: dictionary) -> nil`

**Return**: Restores the supplied properties from a snapshot. Requires
`@snapshot`; properties created after the snapshot are not deleted.

**Tier**: Confirmed (`Test/HandwrittenTests/decorator_59_snapshot_edge.ez`)

**Example**:
```ez
rollback(value, saved)
```

**Source**: `src/vm/BytecodeVM.cpp`

### snapshot_diff

**Signature**: `snapshot_diff(before: dictionary, after: dictionary) -> dictionary`

**Return**: Dictionary of changed fields, each containing `was` and `now`
values. Fields are compared by their string representations. Fields present
only in `before` are not included.

**Tier**: Confirmed (`Test/HandwrittenTests/decorator_59_snapshot_edge.ez`)

**Example**:
```ez
changes = snapshot_diff(before, after)
```

**Source**: `src/vm/BytecodeVM.cpp`

## Internal and Diagnostic Builtins

Names beginning with `__` are registered for runtime diagnostics, compatibility,
or implementation support. They are documented here for completeness but are
internal interfaces and may change without notice.

### __engine_info

**Signature**: `__engine_info() -> dictionary`

**Return**: Runtime metadata including version, engine, platform, architecture,
pointer size, endianness, and compiler.

**Tier**: Inferred

**Source**: `src/builtins/core/VM.cpp`

### __gc_is_enabled

**Signature**: `__gc_is_enabled() -> bool`

**Return**: Whether cycle collection is enabled.

**Tier**: Inferred

**Source**: `src/builtins/core/GC.cpp`

### __gc_stats

**Signature**: `__gc_stats() -> dictionary`

**Return**: A snapshot with `tracked`, `cycles`, and `enabled` fields.

**Tier**: Inferred

**Source**: `src/builtins/core/GC.cpp`

### __process_cwd

**Signature**: `__process_cwd() -> string`

**Return**: Current working directory, or an empty string if it cannot be read.

**Tier**: Inferred

**Source**: `src/builtins/core/Process.cpp`

### __process_pid

**Signature**: `__process_pid() -> integer`

**Return**: Process identifier of the running interpreter.

**Tier**: Inferred

**Source**: `src/builtins/core/Process.cpp`

### __stack_trace

**Signature**: `__stack_trace() -> array`

**Return**: Current VM stack frames as runtime frame records.

**Tier**: Inferred

**Source**: `src/builtins/core/VM.cpp`

### __vm_current_depth

**Signature**: `__vm_current_depth() -> integer`

**Return**: Current VM call depth.

**Tier**: Inferred

**Source**: `src/builtins/core/VM.cpp`

### __vm_get_max_instructions

**Signature**: `__vm_get_max_instructions() -> number`

**Return**: Configured maximum instruction count for the current VM.

**Tier**: Inferred

**Source**: `src/builtins/core/VM.cpp`

### __vm_set_max_instructions

**Signature**: `__vm_set_max_instructions(limit: number) -> bool`

**Return**: true after updating the VM instruction limit.

**Tier**: Inferred

**Source**: `src/builtins/core/VM.cpp`

### __vm_get_max_recursion_depth

**Signature**: `__vm_get_max_recursion_depth() -> integer`

**Return**: Configured maximum recursion depth for the current VM.

**Tier**: Inferred

**Source**: `src/builtins/core/VM.cpp`

### __vm_set_max_recursion_depth

**Signature**: `__vm_set_max_recursion_depth(depth: number) -> bool`

**Return**: true after updating the recursion-depth limit. Values below one
are clamped to one.

**Tier**: Inferred

**Source**: `src/builtins/core/VM.cpp`

### __vm_instruction_count

**Signature**: `__vm_instruction_count() -> integer`

**Return**: Number of VM instructions executed so far.

**Tier**: Inferred

**Source**: `src/builtins/core/VM.cpp`

### __vm_reset_instruction_count

**Signature**: `__vm_reset_instruction_count() -> bool`

**Return**: true after resetting the current VM instruction counter.

**Tier**: Inferred

**Source**: `src/builtins/core/VM.cpp`

---

## Discrepancies / Needs Review

Entries are marked **Confirmed** only when their call syntax has been observed
in a repository `.ez` example or test. Other entries are marked **Inferred**
from their native registration and implementation.

---

## Statistics

- **Registered globals documented**: 315
- **Subsystems**: 17 (Core, I/O, Date/Time, Math, String, Data, FFI, Concurrency, Buffer, GC, Console, GUI, Network, HTTP, Testing/Model Diagnostics, Internal Diagnostics, Declaration Attributes)
- **Classes/namespaces**: 14 (Atomic, Channel, DateTime, Exception, File, Timer, FFI, FFI.Memory, FFI.Library, FFI.Call, FFI.Struct, FFI.Callback, FFI.Diagnostics, Buffer)
