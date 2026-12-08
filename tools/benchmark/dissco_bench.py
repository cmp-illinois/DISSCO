#!/usr/bin/env python3
"""Benchmark cmod renders and compare sound files exactly.

  dissco_bench.py run PROJECT.dissco --cmod PATH [--threads N] [--seed S]
                  [--reps R] [--env NAME=VALUE ...] [--profile] [--out DIR]
  dissco_bench.py compare A.aiff B.aiff

`run` renders PROJECT R times, each in a fresh copy (the project file you
give is never changed), with the thread count and seed you ask for. It runs
cmod as LASSIE does: from the copy's folder, answering one run. DISSCO_* and
LASS_* variables from your shell are dropped so results are repeatable; give
the ones you want with --env. --profile sets DISSCO_PROFILE and records the
per-stage times. Each run's wall time, CPU time, peak memory (not on
Windows), sound-file and particel hashes, and the build's settings go into
DIR/results.json, and a summary is printed.

`compare` checks two sound files sample by sample with no tolerance: same
format, same length, same samples. It prints how many samples differ and by
how much, and exits 1 if they differ at all.

Standard library only. Adapted from DISSCO 2.1 viskores-restructure
(restructure/profiling/benchmark.py, aed354c; restructure/harness, dde0ee5).
"""

import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path


# --------------------------------------------------------------------------
# Sound files

def read_aiff(path):
    """Returns (info, samples) for a PCM AIFF/AIFF-C file; samples are ints."""
    data = Path(path).read_bytes()
    if data[:4] != b"FORM" or data[8:12] not in (b"AIFF", b"AIFC"):
        raise ValueError(f"{path}: not an AIFF file")
    info, sound = None, None
    pos = 12
    while pos + 8 <= len(data):
        chunk, size = data[pos:pos + 4], struct.unpack(">I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if chunk == b"COMM":
            channels, frames, bits = struct.unpack(">hIh", body[:8])
            exponent, mantissa = struct.unpack(">HQ", body[8:18])
            rate = mantissa * 2.0 ** ((exponent & 0x7FFF) - 16383 - 63)
            compression = body[18:22] if data[8:12] == b"AIFC" else b"NONE"
            if compression not in (b"NONE", b"twos"):
                raise ValueError(f"{path}: compressed AIFF-C ({compression!r}) is not supported")
            info = {"channels": channels, "frames": frames, "bits": bits, "rate": rate}
        elif chunk == b"SSND":
            offset = struct.unpack(">I", body[:4])[0]
            sound = body[8 + offset:]
        pos += 8 + size + (size & 1)
    if info is None or sound is None:
        raise ValueError(f"{path}: missing COMM or SSND chunk")
    width = (info["bits"] + 7) // 8
    count = info["frames"] * info["channels"]
    sound = sound[:count * width]
    samples = [int.from_bytes(sound[i:i + width], "big", signed=True)
               for i in range(0, len(sound), width)]
    return info, samples


def compare_files(a, b):
    """Exact comparison; returns a dict describing any difference."""
    info_a, sa = read_aiff(a)
    info_b, sb = read_aiff(b)
    result = {"format_a": info_a, "format_b": info_b,
              "same_format": info_a == info_b, "samples": max(len(sa), len(sb))}
    differing, largest, first = 0, 0, None
    for i, (x, y) in enumerate(zip(sa, sb)):
        if x != y:
            differing += 1
            largest = max(largest, abs(x - y))
            if first is None:
                first = i
    differing += abs(len(sa) - len(sb))
    result.update(differing=differing, largest_step=largest, first_differing=first,
                  identical=result["same_format"] and differing == 0)
    return result


# --------------------------------------------------------------------------
# Renders

def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest() if path else None


def set_setting(text, tag, value):
    text, count = re.subn(rf"<{tag}>\s*[^<]*\s*</{tag}>", f"<{tag}>{value}</{tag}>", text, count=1)
    if count != 1:
        raise SystemExit(f"the project has no <{tag}> setting to change")
    return text


def build_settings(cmod):
    """Compiler, build type and options from the CMakeCache above cmod."""
    for folder in Path(cmod).resolve().parents:
        cache = folder / "CMakeCache.txt"
        if cache.exists():
            wanted = ("CMAKE_BUILD_TYPE", "CMAKE_CXX_COMPILER", "CMAKE_CXX_FLAGS",
                      "DISSCO_ENABLE_CUDA", "CMAKE_CUDA_COMPILER", "CMAKE_CUDA_ARCHITECTURES")
            found = {}
            for line in cache.read_text(errors="replace").splitlines():
                name = line.split(":", 1)[0]
                if name in wanted and "=" in line:
                    found[name] = line.split("=", 1)[1]
            return {"cmake_cache": str(cache), **found}
    return {}


def git_revision(path):
    try:
        out = subprocess.run(["git", "-C", str(Path(path).resolve().parent), "rev-parse", "HEAD"],
                             capture_output=True, text=True, check=True).stdout.strip()
        dirty = subprocess.run(["git", "-C", str(Path(path).resolve().parent), "status",
                                "--porcelain", "--untracked-files=no"],
                               capture_output=True, text=True).stdout.strip() != ""
        return out + ("+uncommitted" if dirty else "")
    except (OSError, subprocess.CalledProcessError):
        return None


def render_once(cmod, project, folder, environment):
    folder.mkdir(parents=True)
    copy = folder / project.name
    copy.write_text(project_text, encoding="utf-8")
    log_path = folder / "cmod-output.log"
    start = time.perf_counter()
    with log_path.open("wb") as log:
        process = subprocess.Popen([str(cmod), str(copy)], stdin=subprocess.PIPE, stdout=log,
                                   stderr=subprocess.STDOUT, cwd=folder, env=environment)
        process.stdin.write(b"1\n")
        process.stdin.close()
        if hasattr(os, "wait4"):
            _, status, usage = os.wait4(process.pid, 0)
            code = os.waitstatus_to_exitcode(status)
            cpu = (usage.ru_utime, usage.ru_stime)
            # ru_maxrss is KiB on Linux, bytes on macOS
            rss = usage.ru_maxrss // (1024 if sys.platform == "darwin" else 1)
        else:
            code, cpu, rss = process.wait(), (None, None), None
    wall = time.perf_counter() - start
    sounds = sorted((folder / "SoundFiles").glob("*")) if (folder / "SoundFiles").exists() else []
    particel = folder / (project.stem + ".particel")
    row = {"exit_code": code, "wall_s": round(wall, 3),
           "cpu_user_s": round(cpu[0], 3) if cpu[0] is not None else None,
           "cpu_system_s": round(cpu[1], 3) if cpu[1] is not None else None,
           "peak_rss_kib": rss,
           "sound_files": len(sounds),
           "audio_sha256": sha256(sounds[0]) if len(sounds) == 1 else None,
           "particel_sha256": sha256(particel) if particel.exists() else None,
           "folder": str(folder)}
    profile = folder / "profile.json"
    if profile.exists():
        row["stages"] = json.loads(profile.read_text())["stages"]
    return row


def run(args):
    global project_text
    project = Path(args.project).resolve()
    cmod = Path(args.cmod).resolve()
    project_text = project.read_text(encoding="utf-8")
    if args.threads is not None:
        project_text = set_setting(project_text, "NumberOfThreads", args.threads)
    if args.seed is not None:
        project_text = set_setting(project_text, "Seed", args.seed)

    environment = {k: v for k, v in os.environ.items()
                   if not k.startswith(("DISSCO_", "LASS_"))}
    overrides = dict(item.split("=", 1) for item in args.env)
    environment.update(overrides)

    # Absolute, since cmod runs from inside each run's folder.
    out = (Path(args.out) if args.out else Path(tempfile.mkdtemp(prefix="dissco-bench-"))).resolve()
    out.mkdir(parents=True, exist_ok=True)
    runs = []
    for rep in range(1, args.reps + 1):
        folder = out / f"run-{rep}"
        if folder.exists():
            shutil.rmtree(folder)
        env = dict(environment)
        if args.profile:
            env["DISSCO_PROFILE"] = str(folder / "profile.json")
        row = render_once(cmod, project, folder, env)
        row["rep"] = rep
        runs.append(row)
        print(f"run {rep}: exit {row['exit_code']}  {row['wall_s']:.3f} s  "
              f"cpu {row['cpu_user_s']} s  peak {row['peak_rss_kib']} KiB  "
              f"audio {(row['audio_sha256'] or '-')[:16]}", flush=True)

    walls = [r["wall_s"] for r in runs if r["exit_code"] == 0]
    hashes = {r["audio_sha256"] for r in runs}
    summary = {"median_wall_s": statistics.median(walls) if walls else None,
               "all_succeeded": all(r["exit_code"] == 0 for r in runs),
               "audio_identical_across_runs": len(hashes) == 1 and None not in hashes}
    results = {
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "project": str(project), "project_sha256": sha256(project),
        "cmod": str(cmod), "cmod_sha256": sha256(cmod),
        "source_revision": git_revision(cmod) or git_revision(project),
        "build": build_settings(cmod),
        "threads": args.threads, "seed": args.seed, "environment_overrides": overrides,
        "dropped_environment_prefixes": ["DISSCO_", "LASS_"],
        "host": {"platform": platform.platform(), "machine": platform.machine(),
                 "processor": platform.processor(), "cpus": os.cpu_count(),
                 "python": platform.python_version()},
        "summary": summary, "runs": runs}
    (out / "results.json").write_text(json.dumps(results, indent=2))
    print(f"median {summary['median_wall_s']} s; audio identical across runs: "
          f"{summary['audio_identical_across_runs']}; results in {out / 'results.json'}")
    return 0 if summary["all_succeeded"] else 1


def compare(args):
    result = compare_files(args.a, args.b)
    if result["identical"]:
        print(f"identical: {result['samples']} samples")
        return 0
    if not result["same_format"]:
        print(f"different formats: {result['format_a']} vs {result['format_b']}")
    print(f"{result['differing']} of {result['samples']} samples differ; largest difference "
          f"{result['largest_step']} steps; first at sample {result['first_differing']}")
    return 1


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    r = sub.add_parser("run", help="render a project repeatedly and record timings")
    r.add_argument("project")
    r.add_argument("--cmod", required=True, help="the cmod program to run")
    r.add_argument("--threads", help="NumberOfThreads for the copies")
    r.add_argument("--seed", help="Seed for the copies")
    r.add_argument("--reps", type=int, default=3)
    r.add_argument("--env", action="append", default=[], metavar="NAME=VALUE")
    r.add_argument("--profile", action="store_true", help="record DISSCO_PROFILE stage times")
    r.add_argument("--out", help="folder for the renders and results.json (default: a temp folder)")
    c = sub.add_parser("compare", help="compare two sound files exactly")
    c.add_argument("a")
    c.add_argument("b")
    args = parser.parse_args()
    return run(args) if args.command == "run" else compare(args)


if __name__ == "__main__":
    sys.exit(main())
