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

---

## I/O Builtins

### input

**Signature**: `input(prompt?: string) -> string`

**Return**: User input as string

**Tier**: Inferred

**Example**:
```ez
name = input("Enter your name: ")
```

**Source**: `src/builtins/io/IO.cpp`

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

**Signature**: `DateTime()` | `DateTime(y, m, d)` | `DateTime(y, m, d, h, min, s) -> DateTime`

**Return**: A point in time; no arguments means now

**Tier**: Confirmed

**Notes**: Only 0, 3, or 6 arguments are accepted — anything else throws `TypeError`, and an impossible date throws `ValueError`. `format()` renders in **local** time.

**Methods**: `year()` `month()` `day()` `hour()` `minute()` `second()` `weekday()` `timestamp()` (epoch ms) `format(fmt)` (strftime) `diff(other)` (ms) `addMs(n)` `addSeconds(n)` `addDays(n)` `toString()`

**Example**:
```ez
d = DateTime()
d.format("%Y-%m-%d %H:%M:%S")     # "2026-08-07 01:32:51"
d.timestamp()                     # epoch milliseconds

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

**Source**: `src/builtins/data/*.cpp`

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

**Tier**: Inferred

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

**Tier**: Inferred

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

**Tier**: Inferred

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

**Signature**: `range(end: number) -> array` or `range(start: number, end: number) -> array`

**Return**: Array of integers

**Tier**: Inferred

**Example**:
```ez
r1 = range(5)    // Returns [0,1,2,3,4]
r2 = range(1,5)  // Returns [1,2,3,4]
```

**Source**: `src/builtins/data/*.cpp`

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

FFI APIs that accept pointer arguments accept both opaque `pointer` handles and
legacy numeric addresses. `os_load_lib`, `os_get_func`, and `os_alloc` continue
returning numeric addresses for backward compatibility; wrap them with
`os_pointer()` to use opaque handles. This applies to the memory accessors,
struct unpacking, `os_buffer_from_ptr`, library/function handles, and native
function pointers. `os_struct_pack` accepts a pointer handle for a `ptr` field.

### os_alloc

**Signature**: `os_alloc(size: number) -> integer`

**Return**: Memory address as an integer, for compatibility with existing FFI code

**Tier**: Inferred

**Example**:
```ez
ptr = os_alloc(1024)
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_pointer

**Signature**: `os_pointer(address: integer) -> pointer`

**Return**: Opaque pointer handle usable in FFI pointer arguments

**Tier**: Inferred

**Example**:
```ez
ptr = os_pointer(os_alloc(1024))
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_pointer_address

**Signature**: `os_pointer_address(ptr: pointer) -> integer`

**Return**: Numeric address for interoperability with legacy APIs

**Tier**: Inferred

**Example**:
```ez
address = os_pointer_address(ptr)
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_pointer_add

**Signature**: `os_pointer_add(ptr: pointer, offset: integer) -> pointer`

**Return**: Opaque pointer adjusted by a signed byte offset

**Tier**: Inferred

**Example**:
```ez
field = os_pointer_add(ptr, 8)
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_free

**Signature**: `os_free(ptr: pointer | integer) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_free(ptr)
```

**Source**: `src/builtins/FFI/FFIMemory.cpp`

### os_read_uint64

**Signature**: `os_read_uint64(base: integer, offset: number) -> integer`

**Return**: 64-bit unsigned integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_uint64(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_uint64

**Signature**: `os_write_uint64(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_uint64(ptr, 0, 42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_int64

**Signature**: `os_read_int64(base: integer, offset: number) -> integer`

**Return**: 64-bit signed integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_int64(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_int64

**Signature**: `os_write_int64(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_int64(ptr, 0, -42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_uint32

**Signature**: `os_read_uint32(base: integer, offset: number) -> integer`

**Return**: 32-bit unsigned integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_uint32(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_uint32

**Signature**: `os_write_uint32(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_uint32(ptr, 0, 42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_int32

**Signature**: `os_read_int32(base: integer, offset: number) -> integer`

**Return**: 32-bit signed integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_int32(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_int32

**Signature**: `os_write_int32(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_int32(ptr, 0, -42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_uint16

**Signature**: `os_read_uint16(base: integer, offset: number) -> integer`

**Return**: 16-bit unsigned integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_uint16(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_uint16

**Signature**: `os_write_uint16(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_uint16(ptr, 0, 42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_int16

**Signature**: `os_read_int16(base: integer, offset: number) -> integer`

**Return**: 16-bit signed integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_int16(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_int16

**Signature**: `os_write_int16(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_int16(ptr, 0, -42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_float32

**Signature**: `os_read_float32(base: integer, offset: number) -> number`

**Return**: 32-bit float

**Tier**: Inferred

**Example**:
```ez
val = os_read_float32(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_float32

**Signature**: `os_write_float32(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_float32(ptr, 0, 3.14)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_float64

**Signature**: `os_read_float64(base: integer, offset: number) -> number`

**Return**: 64-bit float

**Tier**: Inferred

**Example**:
```ez
val = os_read_float64(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_float64

**Signature**: `os_write_float64(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_float64(ptr, 0, 3.14159)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_float

**Signature**: `os_read_float(base: integer, offset: number) -> number`

**Return**: Float (alias for float64)

**Tier**: Inferred

**Example**:
```ez
val = os_read_float(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_float

**Signature**: `os_write_float(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_float(ptr, 0, 3.14)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_double

**Signature**: `os_read_double(base: integer, offset: number) -> number`

**Return**: Double (alias for float64)

**Tier**: Inferred

**Example**:
```ez
val = os_read_double(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_double

**Signature**: `os_write_double(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_double(ptr, 0, 3.14159)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_byte

**Signature**: `os_read_byte(base: integer, offset: number) -> integer`

**Return**: 8-bit unsigned integer

**Tier**: Inferred

**Example**:
```ez
val = os_read_byte(ptr, 0)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_byte

**Signature**: `os_write_byte(base: integer, offset: number, value: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_byte(ptr, 0, 42)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_read_string_ptr

**Signature**: `os_read_string_ptr(ptr: integer) -> string`

**Return**: String from pointer

**Tier**: Inferred

**Example**:
```ez
str = os_read_string_ptr(ptr)
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_write_string

**Signature**: `os_write_string(base: integer, offset: number, text: string) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
os_write_string(ptr, 0, "hello")
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_load_lib

**Signature**: `os_load_lib(path: string) -> integer`

**Return**: DLL handle as integer

**Tier**: Inferred

**Example**:
```ez
handle = os_load_lib("user32.dll")
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_free_lib

**Signature**: `os_free_lib(handle: pointer | integer) -> nil`

**Return**: Releases one library reference created by `os_load_lib`

**Errors**: Reports a runtime error for an untracked or already-released handle,
or when the operating-system loader fails to release it.

**Tier**: Inferred

**Source**: `src/builtins/FFI/FFICall.cpp`

### os_ffi_resource_stats

**Signature**: `os_ffi_resource_stats() -> dictionary`

**Return**: Snapshot with `allocations`, `allocated_bytes`, `libraries`,
`library_references`, `callbacks`, and `active_callbacks` integer fields.
Counts include only resources created and tracked by the FFI APIs.

**Tier**: Inferred

**Source**: `src/builtins/FFI/FFI.cpp`

### os_get_func

**Signature**: `os_get_func(handle: pointer | integer, name: string) -> integer`

**Return**: Function pointer as integer

**Tier**: Inferred

**Example**:
```ez
func = os_get_func(handle, "MessageBoxA")
```

**Source**: `src/builtins/FFI/FFI.cpp`

### os_call

**Signature**: `os_call(func: pointer | integer, retType: string, ...args: any) -> any`

**Return**: Function result

**Tier**: Inferred

**Example**:
```ez
result = os_call(func, "int", arg1, arg2)
```

**Source**: `src/builtins/FFI/FFICall.cpp`

### os_call_sig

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

### os_call_sig_arr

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

### os_get_proxy_wndproc

**Signature**: `os_get_proxy_wndproc() -> integer`

**Return**: Proxy window procedure address

**Tier**: Inferred

**Example**:
```ez
proc = os_get_proxy_wndproc()
```

**Source**: `src/builtins/FFI/FFICall.cpp`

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

**Source**: `src/builtins/core/GC.cpp`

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

### os_buffer_from_ptr

**Signature**: `os_buffer_from_ptr(ptr: pointer | integer, size: number) -> buffer`

**Return**: Buffer from memory pointer

**Tier**: Inferred

**Example**:
```ez
buf = os_buffer_from_ptr(ptr, 1024)
```

**Source**: `src/builtins/buffer/Buffer.cpp`

### os_buffer_addr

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

**Source**: `src/builtins/core/GC.cpp`

---

## Console Builtins

### clear

**Signature**: `clear() -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
clear()
```

**Source**: `src/builtins/io/Console.cpp`

### color

**Signature**: `color(code: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
color(14)  // Yellow
```

**Source**: `src/builtins/io/Console.cpp`

### reset

**Signature**: `reset() -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
reset()
```

**Source**: `src/builtins/io/Console.cpp`

### gotoxy

**Signature**: `gotoxy(x: number, y: number) -> nil`

**Return**: nil

**Tier**: Inferred

**Example**:
```ez
gotoxy(10, 5)
```

**Source**: `src/builtins/io/Console.cpp`

### getch

**Signature**: `getch() -> string`

**Return**: Single character string

**Tier**: Inferred

**Example**:
```ez
c = getch()
```

**Source**: `src/builtins/io/Console.cpp`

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

**Return**: Future with response

**Tier**: Inferred

**Example**:
```ez
fut = fetch("https://example.com")
response = await(fut)
```

**Source**: `src/builtins/net/Net.cpp`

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

## Discrepancies / Needs Review

No discrepancies found between Tier 1 (confirmed) and Tier 2 (inferred) syntax during this documentation pass. All confirmed examples match their C++ registration signatures.

---

## Statistics

- **Total Builtins Documented**: 135+
- **Subsystems**: 13 (Core, IO, Date/Time, Math, String, Data, FFI, Concurrency, Buffer, GC, Console, Net, HTTP)
- **Classes**: 6 (Atomic, Channel, DateTime, Exception, File, Timer)
