# EZ 5.7.0

Released January 2, 2027

[Changes since 5.6.0](https://github.com/imabd645/EZ-language/compare/v5.6.0...v5.7.0) | [Commit-by-commit history](https://github.com/imabd645/EZ-language/blob/v5.7.0/docs/changes-from-v5.6.0.md)

EZ 5.7.0 adds 12 standard library packages, accepts Unix milliseconds in `DateTime`, and lets scripts declare the EZ versions they support. The new bytecode format fixes cases where compiled programs rejected valid calls or returned stale values.

## Upgrading from 5.6.0

1. **Install the interpreter and its matching `lib/` directory together.** Run `ez --version` and `ez doctor` to verify the installation. Project-local packages still take precedence over bundled packages.
2. **Recompile distributed bytecode from source** with `ez app.ez --compile`. EZ 5.7 reads EZC4 and EZC5, but those files lack default argument counts and cached method flags. The new EZC6 files require a compatible reader. Upgrade deployment machines before distributing them.
3. **Check imported modules.** EZ checks each module in its own scope before compilation. Previously hidden type errors can now stop a build with exit code 65. Execution, compilation and disassembly honor `--no-typecheck`.
4. **Review version pins.** A script requiring `^5.6` accepts 5.7.0. A script requiring `~5.6` or `=5.6.0` excludes it. Earlier interpreters that predate this feature treat the directive as a comment.

## Try the new features

```ez
#ez-version ^5.7
use "yaml"
use "math"

settings = YAML.parse("samples: [2, 4, 6]")
out Statistics(settings["samples"]).mean()  # 4
out DateTime(1234.9).timestamp()            # 1234
```

Put `#ez-version` before the first statement. Use a minimum such as `5.7`, a same-major constraint such as `^5.7`, a same-minor constraint such as `~5.7`, or a range such as `>=5.7 <6.0`. The bundler checks transitive dependencies before writing an executable. The compiler records the compiler version and combined requirements in the bytecode header. `--ignore-version` skips constraint enforcement. It cannot make an older reader understand a new bytecode format.

## Standard library

All 12 packages ship with EZ. Follow the [standard library guide](https://github.com/imabd645/EZ-language/blob/v5.7.0/docs/user/07_Standard_Library.md) for usage and API links.

| Packages | What they provide |
| --- | --- |
| `args`, `color` | Command-line option parsing, positional arguments and terminal styling |
| `csv`, `ini`, `toml`, `xml`, `yaml` | Data and configuration readers and writers, plus XML queries and builders |
| `decimal`, `math` | Fixed-point arithmetic, statistics, probability, numerical methods, geometry, linear algebra, complex numbers and polynomials |
| `semver`, `text`, `validate` | Version comparisons and ranges, Unicode-aware text tools and schema validation |

The pure EZ YAML package supports mappings, sequences, block scalars and typed values. See its [syntax limits](https://github.com/imabd645/EZ-language/blob/v5.7.0/lib/yaml/README.md#not-supported) before using documents with aliases or merge keys.

## Language and runtime changes

- **Dates and times.** `DateTime(timestampMs)` preserves 64-bit integer milliseconds and truncates fractional milliseconds toward zero. Negative timestamps round-trip through `timestamp()`. Local calendar conversion can raise `ValueError` outside the host platform's range. Calendar construction rejects invalid dates and times.
- **Type checking.** The checker validates DateTime overloads, method arguments and constructor calls through `new`. The general `number` type accepts `int`, `integer`, `float` and `double`.
- **Calls and recursion.** Self-tail calls reuse frames with spread arguments, reordered keywords, omitted defaults and variadic parameters. Omitting a variadic argument in a keyword call produces an empty array.
- **Object access.** Assigning a function to an instance field now shadows a previously cached method at the same call site. Compiled programs invalidate `@cached` results after property changes, including inherited methods.
- **Concurrency and memory.** VMs bypass mutable inline caches after their environment is shared. The VM releases temporary values before dispatching the next instruction in printing, iteration, property hooks and global addition.
- **Compilation and diagnostics.** Large constant pools use indexed lookup. Loading bytecode preserves constant slots. Disassembly reads the inline-cache index on property instructions and the complete two-byte `LINE` operand.
- **Library corrections.** OS error models use constructor syntax recognized by the checker. `randInt` no longer shadows the `range` builtin.

## Regression coverage

CI now runs CTest and bytecode verifier checks on Windows, Linux and macOS. Linux also checks nonblocking file operations using a FIFO. The test runner recognizes bracketed failure messages and nonzero failure summaries. New cases cover source and bytecode agreement, module diagnostics, worker caches, closure unwinding, iterator recovery, date boundaries, async ordering and memory reclamation.
