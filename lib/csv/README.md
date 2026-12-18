# CSV Library

A robust CSV (Comma-Separated Values) parser and stringifier for EZ, fully supporting RFC 4180 rules, including:
- Commas inside fields
- Newlines inside fields
- Escaped quotes (`""`)

## Installation

This library is included in the standard `ezlib` packages. Import it via:
```ez
use "csv"
```

## Functions

### `parse(csvString)`
Converts a CSV string into an Array of Dicts. The first row of the CSV is used as the keys for each dictionary.
```ez
dataStr = "name,age\nAlice,30\nBob,25"
rows = csv.parse(dataStr)
out rows[0]["name"] # "Alice"
```

### `stringify(dataArray)`
Converts an Array of Dicts back into a CSV string. Automatically escapes fields that contain quotes, commas, or newlines.
```ez
data = [
    { "name": "Alice", "quote": "She said, \"Hello!\"" },
    { "name": "Bob", "quote": "No quote" }
]
csvStr = csv.stringify(data)
# name,quote
# Alice,"She said, ""Hello!"""
# Bob,No quote
```

### `read(filePath)`
Reads a CSV file directly from disk and parses it into an Array of Dicts.
```ez
data = csv.read("data.csv")
```

### `saveCsv(filePath, dataArray, delim = ",", columns = nil)`
Writes an Array of Dicts directly to a CSV file (header included). `columns` fixes
the column order.
```ez
saveCsv("output.csv", data)
```
> This was called `write` in older releases. `write` is also the print-without-newline
> builtin, and defining a task of that name replaced the builtin for the whole program,
> so the package function is `saveCsv`.

### `writeRows(filePath, rows, delim = ",")`
Writes an Array of Arrays (no header handling).

### `append(filePath, dataArray, delim = ",")`
Appends records to an existing file without repeating the header; the column order is taken
from the file's own header. Creates the file, with a header, if it does not exist.

### `readRows(filePath)`, `safeRead(filePath, fallback)`
`readRows` returns arrays instead of dicts. `safeRead` returns `fallback` when the file is
missing or unreadable instead of throwing.

### `headers(csvString)`, `column(records, name)`, `filter(records, predicate)`, `validate(csvString)`
Read the header row, pull one column out of parsed records, keep matching records, and report
ragged rows (`[{ "line": 2, "expected": 2, "got": 3 }, ...]`).
