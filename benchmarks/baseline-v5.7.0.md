# EZ 5.7.0 VM baseline

Measured with the existing CMake Release build (MinGW Makefiles) on January 2,
2027. See the [workloads and methodology](README.md). Reproduce this run with
`python benchmarks/run.py --runs 7 --warmups 1` from the repository root.

Windows 11 AMD64, 8 logical CPUs

EZ 5.7.0, CPython 3.12.9, Lua 5.5.1, Node v24.11.1 (interpreter only)

Each case used 1 warmup and 7 measured launches per runtime. All checksums passed.

Times include startup and shutdown. EZ reads source and EZC loads saved bytecode. A dash indicates an unavailable measurement.

## Median elapsed time (ms)

| Workload | EZ | EZC | Python | Lua | Node |
| --- | ---: | ---: | ---: | ---: | ---: |
| startup | 38.08 | 33.42 | 49.24 | 8.86 | 53.62 |
| arithmetic | 56.12 | 52.27 | 82.87 | 13.74 | 70.18 |
| recursion | 88.62 | 91.09 | 66.94 | 16.01 | 61.29 |
| arrays | 84.17 | 85.90 | 57.84 | 12.75 | 66.88 |
| dictionaries | 112.09 | 105.53 | 67.85 | 15.90 | 70.31 |
| strings | 96.44 | 95.87 | 56.79 | 45.13 | 71.08 |
| methods | 55.91 | 55.51 | 52.98 | 13.27 | 61.17 |
| serial | 54.14 | 51.56 | 85.60 | 13.05 | 76.47 |
| workers | 49.72 | 49.16 | 101.52 | - | 149.20 |

## Sampled peak resident memory (MiB, one separate launch)

| Workload | EZ | EZC | Python | Lua | Node |
| --- | ---: | ---: | ---: | ---: | ---: |
| startup | 20.26 | 19.11 | 10.84 | 4.10 | 46.62 |
| arithmetic | 20.30 | 19.16 | 10.86 | 3.95 | 48.30 |
| recursion | 20.31 | 19.14 | 10.85 | 3.97 | 46.70 |
| arrays | 23.36 | 22.21 | 15.66 | 5.82 | 49.26 |
| dictionaries | 20.62 | 19.49 | 10.95 | 4.12 | 46.74 |
| strings | 24.28 | 23.57 | 17.12 | 11.75 | 55.68 |
| methods | 20.38 | 19.23 | 10.84 | 4.09 | 47.79 |
| serial | 20.32 | 19.16 | 10.88 | 3.94 | 48.28 |
| workers | 44.49 | 43.38 | 11.66 | - | 94.26 |

## What to investigate

The dictionary case recorded the largest EZ median in this run. Source
samples ranged from 103.5 to 154.9 ms and saved bytecode from 97.9 to 128.6 ms.
The [first profiling task](../docs/roadmap.md) separates array access and
dictionary access. Workload sizes differ, so these totals cannot rank the
cost of individual operations.

Compare serial and workers together. The four-worker EZ case used about
twice the sampled process memory of the serial case. Their small timing
difference needs repeat measurements at larger input sizes. Standard Lua
has no matching worker API.
