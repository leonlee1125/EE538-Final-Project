"""Run benchmark_search repeatedly and preserve raw measurements and provenance."""

import argparse
import csv
import hashlib
import io
import json
import math
import os
import platform
import statistics
import subprocess
import tempfile
from collections import defaultdict
from datetime import datetime, timezone
from pathlib import Path


KEYS = ["documents", "phase", "query", "k", "method", "workload"]


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def capture(command, cwd=None):
    try:
        result = subprocess.run(command, cwd=cwd, text=True, capture_output=True,
                                timeout=15, check=True)
        return result.stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return None


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def write_csv(path, rows):
    if not rows:
        raise ValueError("No measurement rows to write")
    with path.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


def percentile95(values):
    ordered = sorted(values)
    position = (len(ordered) - 1) * 0.95
    low = math.floor(position)
    high = math.ceil(position)
    return ordered[low] + (ordered[high] - ordered[low]) * (position - low)


def expected_cases():
    cases = {(phase, "none", "0", "index", "none")
             for phase in ("build", "save", "load")}
    cases.add(("update_cycle", "none", "0", "index", "add_replace_delete"))
    for query in ("common", "rare"):
        cases.add(("and", query, "0", "intersection", "query_only"))
        for method in ("heap", "full_sort"):
            for k in ("5", "20", "100"):
                for phase in ("search", "selection_model"):
                    cases.add((phase, query, k, method, "query_only"))
            for workload in ("query_only", "updates_10pct"):
                cases.add(("workload", query, "20", method, workload))
    return cases


def validate_rows(rows, size, repetition):
    cases = expected_cases()
    if len(rows) != len(cases):
        raise ValueError(f"Expected {len(cases)} rows, received {len(rows)}")
    seen = set()
    for row in rows:
        if int(row["documents"]) != size or int(row["repeat"]) != repetition:
            raise ValueError("CSV document count or repetition is incorrect")
        key = tuple(row[field] for field in KEYS[1:])
        if key not in cases or key in seen:
            raise ValueError(f"Missing, unexpected, or duplicate case: {key}")
        seen.add(key)
        total, per_op = float(row["total_ms"]), float(row["ms_per_op"])
        operations = int(row["operations"])
        if (operations <= 0 or not math.isfinite(total) or not math.isfinite(per_op)
                or total < 0 or per_op < 0
                or not math.isclose(total / operations, per_op,
                                    rel_tol=1e-8, abs_tol=1e-12)):
            raise ValueError("Invalid measurement in CSV")
        if int(row["result_count"]) < 0 or int(row["process_peak_rss_kib"]) < -1:
            raise ValueError("Invalid result count or memory measurement")
        if row["phase"] != "build" and int(row["index_bytes"]) <= 0:
            raise ValueError("Saved index size is missing")


def verify_corpus(root, corpus):
    folder = root / corpus["path"]
    paths = sorted(path for path in folder.iterdir()
                   if path.is_file() and path.suffix == ".txt")
    if len(paths) != corpus["documents"]:
        raise ValueError(f"Corpus file count differs: {folder}")
    digest = hashlib.sha256()
    for number, path in enumerate(paths, 1):
        if path.name != f"D{number:09d}.txt":
            raise ValueError(f"Unexpected corpus filename: {path}")
        digest.update(path.name.encode("ascii") + b"\n" + path.read_bytes())
    if digest.hexdigest() != corpus["sha256"]:
        raise ValueError(f"Corpus checksum differs: {folder}")


def environment(binary, repository):
    cache = binary.parent / "CMakeCache.txt"
    build = {}
    if cache.is_file():
        for line in cache.read_text(encoding="utf-8").splitlines():
            if line.startswith(("CMAKE_BUILD_TYPE:", "CMAKE_CXX_COMPILER:",
                                "CMAKE_CXX_FLAGS:", "CMAKE_CXX_FLAGS_RELEASE:")):
                key, value = line.split("=", 1)
                build[key.split(":", 1)[0]] = value
    compiler = build.get("CMAKE_CXX_COMPILER", "c++")
    cpu = platform.processor()
    cpuinfo = Path("/proc/cpuinfo")
    if cpuinfo.is_file():
        for line in cpuinfo.read_text().splitlines():
            if line.startswith("model name"):
                cpu = line.split(":", 1)[1].strip()
                break
    meminfo = Path("/proc/meminfo")
    memory = None
    if meminfo.is_file():
        memory = meminfo.read_text().splitlines()[0]
    sources = [repository / "CMakeLists.txt"]
    for folder, pattern in (("include", "*.hpp"), ("src", "*.cpp"),
                            ("benchmarks", "*.cpp"), ("benchmarks", "*.py")):
        sources.extend(sorted((repository / folder).rglob(pattern)))
    return {
        "started_utc": datetime.now(timezone.utc).isoformat(),
        "platform": platform.platform(), "cpu": cpu, "logical_cpus": os.cpu_count(),
        "memory": memory, "python": platform.python_version(),
        "compiler_version": capture([compiler, "--version"]),
        "cmake_version": capture(["cmake", "--version"]),
        "cmake": build, "binary_sha256": sha256(binary),
        "git_commit": capture(["git", "rev-parse", "HEAD"], repository),
        "git_status": capture(["git", "status", "--short"], repository),
        "source_sha256": {str(path.relative_to(repository)): sha256(path)
                          for path in sources if path.is_file()},
        "statistics": "Median and linearly interpolated p95 of batch means across process repetitions.",
        "memory_scope": "Linux process-wide RSS high-water mark; cumulative across phases. -1 means unavailable.",
        "selection_scope": "Benchmark-only selector model; excludes scoring. Production search is measured by the search phase.",
        "workload_scope": "100 operations: 100 searches, or 90 searches and 10 replacements; K=20. Includes replacement file IO.",
        "io_scope": "OS file caches are not flushed. Save includes snapshot export; load includes parsing and restoration.",
    }


def summarize(rows, repetitions):
    grouped = defaultdict(list)
    for row in rows:
        grouped[tuple(row[field] for field in KEYS)].append(row)
    summary = []
    for key, group in sorted(grouped.items(), key=lambda item: (
            int(item[0][0]), item[0][1], item[0][2], int(item[0][3]), item[0][4:])):
        if len(group) != repetitions:
            raise ValueError(f"Incomplete repetitions for {key}")
        values = [float(row["ms_per_op"]) for row in group]
        summary.append({
            **dict(zip(KEYS, key)), "repetitions": len(values),
            "median_ms_per_op": statistics.median(values),
            "p95_ms_per_op": percentile95(values),
            "min_ms_per_op": min(values), "max_ms_per_op": max(values),
            "stdev_ms_per_op": statistics.stdev(values) if len(values) > 1 else 0,
        })
    speedups = []
    pairs = defaultdict(dict)
    for row in summary:
        if row["method"] in ("heap", "full_sort"):
            key = tuple(row[field] for field in ("documents", "phase", "query", "k", "workload"))
            pairs[key][row["method"]] = row["median_ms_per_op"]
    for key, pair in pairs.items():
        speedups.append({
            **dict(zip(("documents", "phase", "query", "k", "workload"), key)),
            "heap_median_ms_per_op": pair["heap"],
            "full_sort_median_ms_per_op": pair["full_sort"],
            "full_sort_over_heap": pair["full_sort"] / pair["heap"] if pair["heap"] > 0 else "",
        })
    resources = []
    for size in sorted({row["documents"] for row in rows}, key=int):
        group = [row for row in rows if row["documents"] == size]
        builds = [int(row["process_peak_rss_kib"]) for row in group if row["phase"] == "build"]
        resources.append({
            "documents": size, "repetitions": repetitions,
            "build_process_peak_rss_kib_median": statistics.median(builds),
            "whole_process_peak_rss_kib_max": max(int(row["process_peak_rss_kib"]) for row in group),
            "saved_index_bytes": max(int(row["index_bytes"]) for row in group),
        })
    return summary, speedups, resources


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--data", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--repeats", type=int, default=5)
    args = parser.parse_args()
    binary, data, output = args.binary.resolve(), args.data.resolve(), args.output.resolve()
    if args.repeats < 1:
        parser.error("--repeats must be positive")
    if not binary.is_file():
        parser.error(f"Benchmark executable does not exist: {binary}")
    if output.exists() and (not output.is_dir() or any(output.iterdir())):
        parser.error("--output must be a new or empty directory")
    repository = Path(__file__).resolve().parents[1]
    try:
        manifest = json.loads((data / "manifest.json").read_text(encoding="utf-8"))
        if manifest["generator_version"] != 1 or not manifest["corpora"]:
            raise ValueError("Unsupported or empty corpus manifest")
        metadata = environment(binary, repository)
        if metadata["cmake"].get("CMAKE_BUILD_TYPE") != "Release":
            raise ValueError("Use a CMake Release build for the benchmark executable")
        output.mkdir(parents=True, exist_ok=True)
        metadata.update({"repeats": args.repeats, "status": "running",
                         "binary": str(binary), "data": str(data)})
        write_json(output / "environment.json", metadata)
        write_json(output / "manifest.json", manifest)
        all_rows = []
        with tempfile.TemporaryDirectory(prefix="ee538 benchmark ") as temporary:
            work = Path(temporary)
            for corpus in manifest["corpora"]:
                size = int(corpus["documents"])
                print(f"Verifying corpus: {size:,} documents", flush=True)
                verify_corpus(data, corpus)
                for repetition in range(1, args.repeats + 1):
                    command = [str(binary), str(data / corpus["path"]),
                               str(work), str(repetition)]
                    print(f"Running {size:,} documents: {repetition}/{args.repeats}", flush=True)
                    result = subprocess.run(command, text=True, capture_output=True,
                                            timeout=1800)
                    stem = f"{size}_repeat{repetition}"
                    (output / f"{stem}.log").write_text(result.stderr, encoding="utf-8")
                    if result.returncode != 0:
                        raise ValueError(f"Benchmark failed: {result.stderr[-2000:]}")
                    rows = list(csv.DictReader(io.StringIO(result.stdout)))
                    validate_rows(rows, size, repetition)
                    (output / f"{stem}.csv").write_text(result.stdout, encoding="utf-8")
                    all_rows.extend(rows)
                    write_csv(output / "raw.csv", all_rows)
            summary, speedups, resources = summarize(all_rows, args.repeats)
            write_csv(output / "summary.csv", summary)
            write_csv(output / "speedups.csv", speedups)
            write_csv(output / "resources.csv", resources)
        metadata.update({"status": "complete", "measurement_rows": len(all_rows),
                         "finished_utc": datetime.now(timezone.utc).isoformat()})
        write_json(output / "environment.json", metadata)
        print(f"PASS: {len(manifest['corpora']) * args.repeats} benchmark runs; "
              f"{len(all_rows)} measurement rows", flush=True)
        print(f"Results: {output}", flush=True)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Error: {error}\n")


if __name__ == "__main__":
    main()
