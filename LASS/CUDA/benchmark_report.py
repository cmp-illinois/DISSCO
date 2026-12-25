#!/usr/bin/env python3
"""Shared CPU/CUDA comparison runner for LASS filters."""

import argparse
import csv
import io
import math
import platform
import subprocess
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path


WORKLOAD_FIELDS = (
    "suite", "seconds", "channels", "partials", "samples_per_channel", "repetitions",
)
CSV_FIELDS = {*WORKLOAD_FIELDS, "case", "backend", "median_ms", "sampled_magnitude"}
GPU_SKIP = 77


def load_results(contents: str, source: Path, backend: str) -> dict[str, dict[str, str]]:
    rows = csv.DictReader(io.StringIO(contents))
    missing = CSV_FIELDS.difference(rows.fieldnames or ())
    if missing:
        raise ValueError(f"{source} is missing benchmark columns {', '.join(sorted(missing))}")

    results = {}
    for row in rows:
        if any(not row[field] for field in CSV_FIELDS):
            raise ValueError(f"{source} has an incomplete benchmark row at line {rows.line_num}")
        name = row["case"]
        if name in results:
            raise ValueError(f"{source} has a duplicate benchmark case {name}")
        if row["backend"] != backend:
            raise ValueError(f"{source} has backend {row['backend']!r} for {name}, expected {backend}")
        results[name] = row
    if not results:
        raise ValueError(f"{source} has no benchmark rows")
    return results


def compare_timings(cpu: dict[str, dict[str, str]], cuda: dict[str, dict[str, str]]) -> list[str]:
    if cpu.keys() != cuda.keys():
        raise ValueError(f"Benchmark case sets differ (CPU={sorted(cpu)}, CUDA={sorted(cuda)})")

    lines = [
        "", "Median benchmark timings and sampled output magnitudes",
        f"{'case':<24} {'runs':>4} {'CPU ms':>11} {'CUDA ms':>11} {'CPU/CUDA':>10} "
        f"{'CPU sum':>14} {'CUDA sum':>14} {'sum abs diff':>13}",
    ]
    for name, cpu_row in cpu.items():
        cuda_row = cuda[name]
        for field in WORKLOAD_FIELDS:
            if cpu_row[field] != cuda_row[field]:
                raise ValueError(f"{field} differs between builds for {name}")

        cpu_ms = float(cpu_row["median_ms"])
        cuda_ms = float(cuda_row["median_ms"])
        cpu_sum = float(cpu_row["sampled_magnitude"])
        cuda_sum = float(cuda_row["sampled_magnitude"])
        if any(not math.isfinite(value) or value <= 0
               for value in (cpu_ms, cuda_ms, cpu_sum, cuda_sum)):
            raise ValueError(f"Invalid timing or sampled magnitude for {name}")

        lines.append(
            f"{name:<24} {cpu_row['repetitions']:>4} {cpu_ms:11.3f} {cuda_ms:11.3f} "
            f"{cpu_ms / cuda_ms:9.2f}x {cpu_sum:14.6f} {cuda_sum:14.6f} "
            f"{abs(cpu_sum - cuda_sum):13.6f}"
        )
    return lines


def run_comparison(args: argparse.Namespace, report: list[str], target: str) -> int:
    cpu_build, cuda_build = args.run
    suffix = ".exe" if sys.platform == "win32" else ""
    correctness = (cuda_build / f"lass-cuda-{target}-test{suffix}").resolve()
    report.extend(["", "Sample-by-sample correctness", f"Executable {correctness}"])
    print("Running the CUDA correctness test", file=sys.stderr, flush=True)
    test = subprocess.run([str(correctness)], stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True)
    report.append(test.stdout.rstrip())
    if test.returncode != 0:
        report.append(f"Correctness executable exited with status {test.returncode}.")
        report.append("Benchmarks require a passing CUDA correctness test.")
        return GPU_SKIP if test.returncode == GPU_SKIP else 1

    options = [f"--suite={args.suite or 'all'}", f"--repetitions={args.repetitions or 3}"]
    if args.quick:
        options.append("--quick")
    if args.large:
        options.append("--large")
    results = {}
    for backend, directory in (("cpu", cpu_build), ("cuda", cuda_build)):
        benchmark = (directory / f"lass-{target}-benchmark{suffix}").resolve()
        report.append(f"{backend.upper()} benchmark {benchmark} {' '.join(options)}")
        print(f"Running the {backend.upper()} benchmark", file=sys.stderr, flush=True)
        run = subprocess.run([str(benchmark), *options], capture_output=True, text=True)
        if run.returncode != 0:
            raise ValueError(f"{backend.upper()} benchmark exited with status {run.returncode}\n"
                             f"{run.stderr.rstrip() or run.stdout.rstrip()}")
        results[backend] = load_results(run.stdout, benchmark, backend)

    report.extend(compare_timings(results["cpu"], results["cuda"]))
    return 0


def main(filter_name: str, target: str, suites: tuple[str, ...], script: str) -> int:
    parser = argparse.ArgumentParser(description=f"Save a CPU/CUDA comparison of the LASS {filter_name} filter.")
    parser.add_argument("cpu_csv", nargs="?", type=Path, help="saved CPU benchmark CSV")
    parser.add_argument("cuda_csv", nargs="?", type=Path, help="saved CUDA benchmark CSV")
    parser.add_argument("--run", nargs=2, type=Path, metavar=("CPU_BUILD", "CUDA_BUILD"),
                        help="run the correctness test and benchmarks in these build directories")
    sizes = parser.add_mutually_exclusive_group()
    sizes.add_argument("--quick", action="store_true", help="run the smallest case in each suite")
    sizes.add_argument("--large", action="store_true", help="include the long and wide cases")
    parser.add_argument("--suite", choices=("all", *suites))
    parser.add_argument("--repetitions", type=int, help="timed runs per case (default 3)")
    parser.add_argument("--output", type=Path,
                        default=Path(script).resolve().with_name("comparison_results.txt"),
                        help="report path (default comparison_results.txt beside this script)")
    args = parser.parse_args()
    if args.run:
        if args.cpu_csv or args.cuda_csv:
            parser.error("Use --run or supply two CSV paths.")
        if args.repetitions is not None and not 1 <= args.repetitions <= 100:
            parser.error("--repetitions must be between 1 and 100.")
    elif not (args.cpu_csv and args.cuda_csv):
        parser.error("Supply --run CPU_BUILD CUDA_BUILD or both benchmark CSV paths.")
    elif args.quick or args.large or args.suite or args.repetitions is not None:
        parser.error("--quick, --large, --suite and --repetitions require --run.")

    report = [f"LASS {filter_name} CPU/CUDA comparison",
              f"Recorded {datetime.now(timezone.utc).isoformat(timespec='seconds')}"]
    try:
        if args.run:
            report.append(f"Test host {platform.platform()}")
            exit_code = run_comparison(args, report, target)
            result = {0: "PASS", GPU_SKIP: "SKIPPED"}.get(exit_code, "FAIL")
        else:
            report.append("CSV import covers benchmark timings and sampled magnitudes.")
            cpu = load_results(args.cpu_csv.read_text(encoding="utf-8"), args.cpu_csv, "cpu")
            cuda = load_results(args.cuda_csv.read_text(encoding="utf-8"), args.cuda_csv, "cuda")
            report.extend(compare_timings(cpu, cuda))
            exit_code, result = 0, "BENCHMARKS COMPARED"
    except (OSError, ValueError, csv.Error) as error:
        report.append(str(error))
        exit_code, result = 1, "FAIL"

    report.insert(1, f"Result {result}")
    contents = "\n".join(report) + "\n"
    print(contents, end="")
    try:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=args.output.parent) as directory:
            temporary_report = Path(directory) / args.output.name
            temporary_report.write_text(contents, encoding="utf-8")
            temporary_report.replace(args.output)
    except OSError as error:
        print(f"Unable to save comparison to {args.output}\n{error}", file=sys.stderr)
        return 1
    print(f"Saved comparison to {args.output}", file=sys.stderr)
    return exit_code
