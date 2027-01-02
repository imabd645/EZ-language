"""Validate and time the EZ VM workloads in fresh processes."""
import argparse
import json
import os
from pathlib import Path
import platform
import random
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

try:
    import psutil
except ImportError:
    psutil = None

HERE = Path(__file__).resolve().parent
BUILD = HERE.parent / "build"
TIMEOUT = 30
RUNTIME_CHECKS = {
    "cycles": 100000,
    "transient": "temporary-value-150000",
    "recursion": 317811,
    "captured": 45000750000,
    "methods": 125000250000,
    "direct": 125000250000,
    "bound": 125000250000,
    "plain": 125000250000,
    "four": 125000250000,
    "drain": 7500300024,
    "literals": 20000100000,
}
STRING_CHECKS = {
    "convert": 300000,
    "append": 600000,
    "parts": 300006,
    "join_short": 5999900,
    "join_long": 20999900,
}
EXPECTED = {
    "startup": 0,
    "arithmetic": 500000500000,
    "recursion": 121393,
    "arrays": 5000050000,
    "dictionaries": 99900000,
    "strings": 588894,
    "methods": 5000050000,
    "serial": 125000500000,
    "workers": 125000500000,
}


def version(executable, flag="--version"):
    result = subprocess.check_output([executable, flag], stderr=subprocess.STDOUT,
                                     text=True, timeout=TIMEOUT)
    return result.strip().splitlines()[0].split("  Copyright")[0]


def runtimes(args, directory):
    ez = args.ez.resolve()
    source = HERE / "workloads.ez"
    if args.index_reads:
        source = HERE / "index_reads.ez"
    elif args.strings:
        source = HERE / "strings.ez"
    elif args.runtime:
        source = HERE / "runtime.ez"
    copy = directory / source.name
    shutil.copyfile(source, copy)
    subprocess.run([ez, copy, "--compile"], check=True, timeout=TIMEOUT)
    bytecode = copy.with_suffix(".ezc")
    if args.index_reads or args.strings or args.runtime:
        params = [str(args.index_reads)] if args.index_reads else []
        commands = {"EZ": [ez, source, *params], "EZC": [ez, bytecode, *params]}
        versions = [version(ez)]
        if args.index_reads:
            versions.append(f"{args.index_reads} iterations")
        if args.compare_ez:
            other = args.compare_ez.resolve()
            commands["Baseline EZ"] = [other, source, *params]
            commands["Baseline EZC"] = [other, bytecode, *params]
            versions.append("Baseline " + version(other))
        return commands, versions
    commands = {
        "EZ": [ez, source],
        "EZC": [ez, bytecode],
        "Python": [sys.executable, HERE / "workloads.py"],
    }
    versions = [version(ez), platform.python_implementation() + " " + platform.python_version()]
    local = BUILD / "bench-tools/mingw64/bin/lua.exe"
    lua = args.lua or (local if local.exists() else shutil.which("lua") or shutil.which("lua5.4"))
    if lua:
        commands["Lua"] = [lua, HERE / "workloads.lua"]
        versions.append(version(lua, "-v"))
    else:
        print("Skipping Lua (missing executable).")
    node = shutil.which("node")
    if node:
        commands["Node"] = [node, "--jitless", HERE / "workloads.cjs"]
        versions.append("Node " + version(node) + " (interpreter only)")
    else:
        print("Skipping Node (missing executable).")
    return commands, versions


def memory_run(command):
    peak = 0
    deadline = time.monotonic() + TIMEOUT
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
        try:
            child = psutil.Process(proc.pid)
            while proc.poll() is None and time.monotonic() < deadline:
                info = child.memory_info()
                peak = max(peak, getattr(info, "peak_wset", info.rss))
                time.sleep(0.001)
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            pass
        try:
            stdout, stderr = proc.communicate(timeout=max(0.1, deadline - time.monotonic()))
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.communicate()
            raise
    return proc.returncode, stdout, stderr, peak / 2**20 if peak else None


def run(command, case, expected, memory=False):
    command = [*command, case]
    if memory:
        status, stdout, stderr, value = memory_run(command)
    else:
        start = time.perf_counter_ns()
        result = subprocess.run(command, capture_output=True, timeout=TIMEOUT)
        value = (time.perf_counter_ns() - start) / 1e6
        status, stdout, stderr = result.returncode, result.stdout, result.stderr
    if status or stdout.strip() != str(expected).encode():
        raise RuntimeError(f"{command} expected {expected}, got {stdout!r} "
                           f"(exit {status})\n{stderr.decode(errors='replace')}")
    return value


def measure(args, directory):
    commands, versions = runtimes(args, directory)
    print(", ".join(versions), flush=True)
    checks = EXPECTED
    if args.index_reads:
        checks = dict.fromkeys(("local", "array", "short_key", "long_key"), 7 * args.index_reads)
    elif args.strings:
        checks = STRING_CHECKS
    elif args.runtime:
        checks = RUNTIME_CHECKS
    jobs = [(case, name) for case in checks for name in commands
            if (case, name) != ("workers", "Lua")]
    results = {case: {} for case in checks}
    for case, name in jobs:
        results[case][name] = {"samples_ms": []}
    rng = random.Random(570)
    for index in range(args.warmups + args.runs):
        rng.shuffle(jobs)
        for case, name in jobs:
            elapsed = run(commands[name], case, checks[case])
            if index >= args.warmups:
                results[case][name]["samples_ms"].append(elapsed)
        print(f"Completed round {index + 1} of {args.warmups + args.runs}", flush=True)
    if not psutil:
        print("Skipping memory sampling (psutil unavailable).")
    for case, name in jobs:
        cell = results[case][name]
        cell["median_ms"] = statistics.median(cell["samples_ms"])
        if psutil:
            cell["peak_mib"] = run(commands[name], case, checks[case], memory=True)
    return {
        "system": f"{platform.system()} {platform.release()} {platform.machine()}, "
                  f"{os.cpu_count()} logical CPUs",
        "versions": versions, "runtimes": list(commands), "runs": args.runs,
        "warmups": args.warmups, "results": results,
    }


def report(data):
    names = data["runtimes"]
    lines = ["# EZ VM benchmark results", "", data["system"], "",
             ", ".join(data["versions"]), "",
             f"Warmup rounds per case and runtime = {data['warmups']}. "
             f"Measured rounds = {data['runs']}. All checksums passed.", "",
             "Times include startup and shutdown. EZ reads source and EZC loads saved "
             "bytecode. A dash indicates an unavailable measurement."]
    metrics = [("median_ms", "Median elapsed time (ms)")]
    if psutil:
        metrics.append(("peak_mib", "Sampled peak resident memory (MiB, one separate launch)"))
    for key, title in metrics:
        lines.extend(["", "## " + title, "", "| Workload | " + " | ".join(names) + " |",
                      "| --- |" + " ---: |" * len(names)])
        for case, cells in data["results"].items():
            values = [cells.get(name, {}).get(key) for name in names]
            row = [f"{x:.2f}" if x is not None else "-" for x in values]
            lines.append(f"| {case} | " + " | ".join(row) + " |")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ez", type=Path, default=BUILD / ("ez.exe" if os.name == "nt" else "ez"))
    parser.add_argument("--lua", help="Lua interpreter path")
    controls = parser.add_mutually_exclusive_group()
    controls.add_argument("--index-reads", type=int, metavar="N",
                          help="run only the EZ index controls with N reads per loop")
    controls.add_argument("--strings", action="store_true",
                          help="measure string conversion, array appends and joins")
    controls.add_argument("--runtime", action="store_true",
                          help="measure cycle collection, temporary strings and calls")
    parser.add_argument("--compare-ez", type=Path,
                        help="interleave a baseline interpreter for an EZ control suite")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--warmups", type=int, default=1)
    parser.add_argument("--output", type=Path, default=BUILD / "benchmarks")
    args = parser.parse_args()
    if args.runs < 1 or args.warmups < 0:
        parser.error("runs must be positive and warmups must be nonnegative")
    if args.index_reads is not None and args.index_reads < 1:
        parser.error("--index-reads must be positive")
    if args.compare_ez and (not (args.index_reads or args.strings or args.runtime)
                            or not args.compare_ez.is_file()):
        parser.error("--compare-ez requires an existing interpreter and a control suite")
    if not args.ez.is_file():
        parser.error(f"Missing {args.ez}. Use --ez to select an existing interpreter.")
    with tempfile.TemporaryDirectory() as directory:
        data = measure(args, Path(directory))
    args.output.mkdir(parents=True, exist_ok=True)
    markdown = report(data)
    (args.output / "results.json").write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    (args.output / "results.md").write_text(markdown, encoding="utf-8")
    print(markdown)


if __name__ == "__main__":
    main()
