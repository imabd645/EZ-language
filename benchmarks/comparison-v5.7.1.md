# EZ 5.7.0 and 5.7.1 VM benchmarks

[Release notes](../docs/release-notes-v5.7.1.md) | [Workload definitions](README.md) | [Original 5.7.0 baseline](baseline-v5.7.0.md)

On this Windows 11 x64 machine, creating 200,000 ten-element array literals
took 139 ms from source in 5.7.1, down from 454 ms in 5.7.0. Joining short
strings took 58 ms, down from 185 ms. Some workloads changed very little.
For example, short dictionary keys took about 172 ms in both versions
when running saved bytecode.

The timing tables show **median elapsed milliseconds** for CMake Release
builds on the same machine with eight logical CPUs. Each case had one warmup
and five timed launches per version and input format. The runner shuffled
the launch order and included process startup and shutdown. Both versions
loaded the same EZC6 file compiled by 5.7.1 outside the timed runs. All 20
cases passed their result checks. These results describe these workloads
on one machine. Small differences can reflect variation between launches.

## Indexed reads

| Case | Source 5.7.0 | Source 5.7.1 | EZC 5.7.0 | EZC 5.7.1 |
| --- | ---: | ---: | ---: | ---: |
| `local` | 49.19 | 47.70 | 48.06 | 48.19 |
| `array` | 227.33 | 104.59 | 229.68 | 110.09 |
| `short_key` | 180.65 | 156.62 | 172.26 | 171.74 |
| `long_key` | 221.78 | 166.31 | 218.38 | 162.85 |

Each case adds the same value one million times. The local variable is a
control for loop overhead.

## Strings and array appends

| Case | Source 5.7.0 | Source 5.7.1 | EZC 5.7.0 | EZC 5.7.1 |
| --- | ---: | ---: | ---: | ---: |
| `convert` | 78.30 | 65.68 | 82.63 | 67.31 |
| `append` | 121.99 | 90.91 | 123.63 | 98.84 |
| `parts` | 162.37 | 124.77 | 170.11 | 121.00 |
| `join_short` | 184.69 | 57.97 | 190.03 | 59.49 |
| `join_long` | 259.54 | 92.66 | 262.92 | 96.11 |

Each join case builds an array of 10,000 strings and joins it 100 times.
The short strings have five characters and the long ones have twenty.

## Memory, calls and array construction

| Case | Source 5.7.0 | Source 5.7.1 | EZC 5.7.0 | EZC 5.7.1 |
| --- | ---: | ---: | ---: | ---: |
| `cycles` | 265.85 | 130.50 | 282.16 | 120.59 |
| `transient` | 291.12 | 114.59 | 298.29 | 112.64 |
| `recursion` | 156.47 | 129.63 | 153.16 | 129.57 |
| `captured` | 95.90 | 76.60 | 93.78 | 78.85 |
| `methods` | 133.09 | 114.29 | 131.95 | 108.47 |
| `direct` | 111.68 | 85.14 | 109.68 | 80.30 |
| `bound` | 105.37 | 99.30 | 107.68 | 103.36 |
| `plain` | 87.69 | 81.14 | 88.03 | 76.00 |
| `four` | 127.89 | 96.00 | 126.01 | 109.14 |
| `drain` | 402.78 | 237.08 | 400.20 | 239.65 |
| `literals` | 453.70 | 139.41 | 454.85 | 149.21 |

## Sampled peak memory

The runner measured peak working set in **MiB** during one separate launch
per case and format. These figures include the interpreter and all its
threads. They show the four workloads designed to exercise memory use.

| Case | Source 5.7.0 | Source 5.7.1 | EZC 5.7.0 | EZC 5.7.1 |
| --- | ---: | ---: | ---: | ---: |
| `cycles` | 52.05 | 21.05 | 50.73 | 19.79 |
| `transient` | 47.40 | 20.86 | 46.00 | 19.61 |
| `drain` | 36.21 | 21.93 | 34.96 | 20.58 |
| `literals` | 82.36 | 20.89 | 81.05 | 19.67 |

## Reproduce the comparison

From the repository root, use a 5.7.1 build at `build/ez.exe` and a saved
5.7.0 executable at `build/ez-before-index.exe`. Install Python's optional
`psutil` package to include memory samples. Each directory receives a
Markdown summary and a JSON file with the individual timings.

```powershell
python benchmarks/run.py --index-reads 1000000 --compare-ez build/ez-before-index.exe --runs 5 --warmups 1 --output build/benchmarks/v571-index
python benchmarks/run.py --strings --compare-ez build/ez-before-index.exe --runs 5 --warmups 1 --output build/benchmarks/v571-strings
python benchmarks/run.py --runtime --compare-ez build/ez-before-index.exe --runs 5 --warmups 1 --output build/benchmarks/v571-runtime
```
