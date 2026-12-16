# Control Flow & Iteration

EZ's control flow syntax replaces traditional `if/else` and `for` loops with more readable keywords.

## 1. Conditional Logic (`when` / `other`)
```ez
age = 25
hasLicense = yes

when age < 16 {
    out "Cannot drive."
} when age >= 16 and hasLicense == false {
    out "Needs to pass the test."
} other {
    out "Can drive legally."
}
```

## 2. Pattern Matching (`match`)
The `match` statement is a powerful replacement for switch statements. It compares a subject against multiple arms.
```ez
statusCode = 404

match statusCode {
    200 => {
        out "Success!"
        out "Data loaded."
    }
    404 => out "Error: Not Found"
    500 => out "Error: Server Failure"
    other => out "Unknown status code: " + statusCode
}
```

## 3. Iteration

### `while` Loop
```ez
task factorial(n) {
    result = 1
    while n > 1 {
        result = result * n
        n = n - 1
    }
    give result
}
out factorial(5) // 120
```

### Loop Control (`escape` and `skip`)
- Use **`escape`** to immediately break out of the nearest enclosing loop.
- Use **`skip`** to immediately jump to the next iteration of the loop.
```ez
arr = []
repeat i = 1 to 10 {
    when i == 3 { skip }   // Skips the number 3
    when i == 6 { escape } // Breaks the loop entirely at 6
    arr[] = i
}
out arr // [1, 2, 4, 5]
```

### `repeat` Loop (Ranges)
The upper bound is inclusive.
```ez
// Builds an array from 0 to 5
arr = []
repeat i = 0 to 5 {
    arr[] = i
}
```

### `get` Loop (Iterators)
The safest and most efficient way to iterate collections.

`get` uses a stateful iterator rather than copying the whole collection. Strings
yield one UTF-8 character at a time. `range()` is lazy while retaining array
length and index access. Changing a dictionary while its iterator is active
raises a runtime error instead of silently iterating a stale snapshot.

**Iterating Arrays:**
```ez
systems = ["Linux", "Windows", "macOS"]
get os in systems {
    out "Checking compatibility for: " + os
}
```

**Iterating Dictionaries with Destructuring:**
You can extract both the key and the value simultaneously using `[key, value]`.
```ez
config = {
    "host": "127.0.0.1",
    "port": 3000,
    "timeout": 5000
}

get [key, val] in config {
    out "Config -> " + key + ": " + val
}
```

**Custom Iterables:**
Models can participate by providing `iter()` and `next()` methods. `iter()`
returns an iterator object (often `self`); `next()` returns each item and then
the unique `StopIteration` sentinel. `nil` is therefore safe to yield. These
methods execute as normal EZ frames, so `await` is allowed inside `next()`.
Declare `iter()` and `next()` as regular `task`s, not `async task`s: an async
method returns a future, so it is rejected with a `TypeError` instead of being
mistaken for an item.

`iter()` may also return an array, tuple, string or dictionary, which is iterated
natively. Anything else (a number, or a model without `next()`) raises a
`TypeError` when the loop starts, before `next()` is called.

```ez
model Counter {
    init(limit) {
        self.limit = limit
        self.current = 0
    }

    task iter() { give self }

    task next() {
        when self.current >= self.limit {
            give StopIteration
        }
        value = self.current
        self.current = self.current + 1
        give value
    }
}

get value in Counter(3) {
    out value
}
```

## 4. Loop Control Keywords
- `escape`: Breaks completely out of the loop block.
- `skip`: Stops the current iteration and jumps to the next condition evaluation.

```ez
get num in [1, 2, 3, 4, 5, 6] {
    when num == 3 {
        out "Skipping 3"
        skip
    }
    when num == 5 {
        out "Found 5, escaping loop"
        escape
    }
    out "Processing: " + num
}
```

## 5. Edge Cases & Pitfalls
- **Truthy / Falsy Nuances**: In EZ, `false`, `nil`, `0`, and `""` (empty string) all evaluate to **false** in conditions. Everything else — including `[]` (empty array), `{}` (empty dictionary), and model instances — evaluates to **true**.
  ```ez
  when 0 { out "won't print" } other { out "0 is falsy!" }
  when "" { out "won't print" } other { out "empty string is falsy!" }
  when [] { out "empty array IS truthy!" }
  ```
- **Logical Operator Propagation**: The `and` and `or` operators do not cast their return values to strict booleans. They return the *actual underlying object* evaluated last.
  - `nil or 42` returns `42`.
  - `[] and "hello"` returns `"hello"`.
  This allows for elegant default-value assignments.
- **Match Fallthrough**: The `match` statement does *not* fall through. Once an arm is matched and executed, the block automatically jumps to the end of the match statement. There is no need for a `break` keyword.
- **Match without 'other'**: If a `match` statement fails to match any pattern and does not include an `other` clause, it silently completes without error.
- **Modifying Iterables**: Never add or remove elements from an Array or Dictionary while inside a `get` loop iterating over it! This can cause iterator invalidation and crash the VM.
- **Loop Variable Scope**: The loop variable in `get` and `repeat` statements is lexically scoped to the loop block. Attempting to access it outside the loop will result in an "undefined variable" error.

