#!/usr/bin/env python3
"""Build and benchmark the unmodified release sources on Linux or WSL."""
import argparse
import csv
import os
from pathlib import Path
import selectors
import shutil
import signal
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FLAGS = ["-std=c++17", "-O3", "-DNDEBUG", "-Wall", "-Wextra"]
HEADER = ("suite,workload,variant,keys,trial,operations,batch_ns,avg_ns,median_ns,p95_ns,"
          "matches,cache_hits,log_bytes,verified_keys,key_errors,expected_survivors,"
          "expected_deleted,lost_keys")
TRIALS = 7


def crash_writer(binary, directory, count, trial):
    with subprocess.Popen(
        [binary, "write", str(count), str(trial)],
        cwd=directory, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
    ) as writer:
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(writer.stdout, selectors.EVENT_READ)
                if not selector.select(timeout=120):
                    raise TimeoutError("writer did not finish the workload")
            if writer.stdout.readline() != b"READY\n":
                raise RuntimeError("writer did not acknowledge all mutations")
        finally:
            if writer.poll() is None:
                writer.kill()
            status = writer.wait()
        if status != -signal.SIGKILL:
            raise RuntimeError(f"writer exit status {status}, expected SIGKILL")


def build(directory):
    compiler = os.environ.get("CXX", "g++")
    for name in ("main.cpp", "Makefile"):
        shutil.copy2(ROOT / name, directory / name)
    for name in ("src", "include"):
        shutil.copytree(ROOT / name, directory / name, ignore=shutil.ignore_patterns("*.o"))
    subprocess.run(
        ["make", "-j4", f"CXX={compiler}", f"CXXFLAGS={' '.join(FLAGS)} -Iinclude"],
        cwd=directory, check=True,
    )
    binary = directory / "benchmark"
    objects = sorted((directory / "src").glob("*.o"))
    subprocess.run(
        [compiler, *FLAGS, "-Iinclude", ROOT / "benchmarks" / "benchmark.cpp",
         *objects, "-o", binary],
        cwd=directory, check=True,
    )
    return binary


def verify_csv(path):
    with path.open(newline="") as result:
        rows = list(csv.DictReader(result))
    assert len(rows) == 672, len(rows)
    assert all(None not in row and None not in row.values() for row in rows)
    assert all(float(row["batch_ns"]) > 0 for row in rows)
    recovery = [row for row in rows if row["suite"] == "recovery"]
    assert len(recovery) == 14
    assert all(row["key_errors"] == row["lost_keys"] == "0" for row in recovery)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path("benchmark_results.local.csv"),
                        help="new CSV path (default: benchmark_results.local.csv)")
    args = parser.parse_args()
    output = args.output
    if output.suffix.lower() != ".csv":
        parser.error("--output must name a CSV file")
    if output.exists() or output.is_symlink():
        parser.error(f"output already exists: {output}")
    with tempfile.TemporaryDirectory(prefix="mini-redis-build-") as build_dir:
        binary = build(Path(build_dir))
        pending = Path(build_dir) / "measurements.csv"
        with pending.open("w") as results:
            results.write(HEADER + "\n")
            results.flush()
            for mode in ("hash", "index", "cache"):
                print(f"Running {mode}", flush=True)
                with tempfile.TemporaryDirectory(prefix=f"mini-redis-{mode}-") as directory:
                    subprocess.run([binary, mode], cwd=directory, stdout=results, check=True)
            for count in (10000, 100000):
                print(f"Running process-crash recovery at {count:,} keys", flush=True)
                for trial in range(-1, TRIALS):
                    with tempfile.TemporaryDirectory(prefix="mini-redis-crash-") as directory:
                        crash_writer(binary, directory, count, trial)
                        subprocess.run(
                            [binary, "recover", str(count), str(trial)],
                            cwd=directory, stdout=results, check=True,
                        )
        verify_csv(pending)
        # Exclusive creation also protects files created while the benchmark runs.
        try:
            with output.open("xb") as destination, pending.open("rb") as source:
                shutil.copyfileobj(source, destination)
        except FileExistsError:
            parser.error(f"output already exists: {output}")
    print(f"Verified and wrote {output}", flush=True)


if __name__ == "__main__":
    main()
