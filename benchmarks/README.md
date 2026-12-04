# Reproducible search benchmarks

The benchmark compares the production BM25 Heap and FullSort policies on the
same index and queries. Both policies must return the same document IDs, order,
and scores before timing results are accepted. See [RESULTS.md](RESULTS.md) for
the recorded experiment and its limitations.

## Build and reproduce

Requirements: CMake 3.16+, a C++17 compiler, and Python 3. Generation and the
runner use only the Python standard library. Run these commands from the
repository root. Data and result output directories must be new or empty.

```bash
python3 -B benchmarks/generate_corpus.py --output /tmp/ee538-benchmark-data
cmake -S . -B /tmp/ee538-release -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/ee538-release --target benchmark_search -j2
python3 -B benchmarks/run_benchmarks.py \
  --binary /tmp/ee538-release/benchmark_search \
  --data /tmp/ee538-benchmark-data \
  --output benchmarks/results-reproduced --repeats 5
```

The checked-in `results/` folder preserves the original run. Use a different
output folder for reproduction.

## Dataset and experimental factors

The generator uses seed 538, producing 1,000, 10,000, and 100,000 documents of
100–300 ASCII tokens each. Each document contains common0 and common1 once,
plus repeated topic words drawn from one of 32 topics with 32 terms each.
rare0 occurs in every 100th document; rare1 occurs in every 1,000th document.
Zero-padded filenames give lexicographic ordering consistent with IDs 1..N.
Each scale restarts the random seed so smaller corpora are prefixes of larger
ones. The manifest records token counts and corpus SHA-256 checksums.

| Factor | Values |
|---|---|
| Document count | 1,000; 10,000; 100,000 |
| Query frequency | common0 common1; rare0 rare1 |
| K | 5; 20; 100 |
| Top-K policy | custom MinHeap; FullSort |
| Workload, K=20 | 100 searches; 90 searches plus 10 replacements |
| Repetitions | Five fresh processes per scale |

The runner verifies corpus checksums outside the timed regions. Each process
executes 38 measurement cases, giving 570 raw rows for the default experiment.
The C++ benchmark is intended for corpora produced by this generator and
checks the expected candidate counts and AND document IDs.

## Measurement phases

| Phase | Timed region |
|---|---|
| build | Production buildFromFolder, including file reads, tokenization, and indexing |
| save | exportSnapshot and saveIndex, including snapshot validation and output |
| load | loadIndex and restoreSnapshot, after discarding the old live index |
| and | Production postings intersection |
| search | Production searchTopK, including scoring and result selection |
| selection_model | Benchmark-only selection over precomputed, shuffled BM25 candidates |
| workload | 100 searches, or 90 searches and 10 replaceDocument calls |
| update_cycle | Ten add/replace/delete cycles: 30 operations in total |

We measure several calls together and divide the total time by the
number of calls. Each batch contains 100 calls for 1,000 documents,
and 10 calls for 10,000 or 100,000 documents. Search and selection
methods run a warm-up before timing. We alternate which method runs
first across repetitions. Results are used to prevent the compiler
from removing the work. Correctness checks and CSV output are not timed.

The selection-only experiment starts with precomputed scores, so it
does not include BM25 scoring. Both methods receive the same shuffled
candidates, using random seed 538. It uses our custom MinHeap and the
same ranking rules as production search. However, it reads candidates
from a vector, while production search reads scores from an
unordered_map. Its timing therefore measures a separate selection
model, rather than the full search function.

The mixed workload performs nine searches followed by one document
replacement, repeating this pattern for document IDs 1–10. Replacement
time includes reading the file, tokenization, and index updates. The
replacement contains 202 tokens, including the common and rare query
terms. Original documents are restored outside timing before the next
case.

The update-cycle experiment repeatedly adds, replaces, and deletes a
document. Its result is the average time across all 30 operations,
rather than a separate time for each operation type.

## Results and provenance

- `results/raw.csv`: all 570 measurement rows.
- `results/<N>_repeat<R>.csv` and `.log`: measurements and correctness outcome
  from each process.
- `results/summary.csv`: median, p95, minimum, maximum, and sample standard
  deviation of the five per-process batch means for each case.
- `results/speedups.csv`: FullSort median divided by Heap median; a ratio
  greater than 1 favors Heap. This is a ratio of medians.
- `results/resources.csv`: median build-phase process RSS high-water mark,
  maximum high-water mark reached by the whole process, and snapshot size.
- `results/manifest.json`: generator settings, counts, and checksums.
- `results/environment.json`: environment, compiler flags, base Git commit,
  working-tree status, source hashes, and executable hash.

p95 uses linear interpolation at position 0.95*(n-1) in the sorted batch means.
With five repetitions it is close to the maximum. It describes variation
between batch means and must not be called the p95 latency of individual
requests. These summaries are descriptive, not confidence intervals.

Linux getrusage supplies process-wide cumulative peak RSS in KiB. The build
sample includes runtime overhead; later samples include allocations retained
by the allocator and earlier phases. Whole-process peak includes snapshot
and candidate buffers. These values are not isolated per-policy memory use.
On other platforms the recorded value is -1 when unavailable.

OS file caches are not flushed, and save does not force durable disk flushes.
Search phases operate on an in-memory loaded index and exclude process
startup, CLI parsing, and terminal output. Five sequential process runs do
not control CPU frequency, scheduling, or other machine activity. The corpus
and two query pairs are synthetic and do not establish general performance
on real-world text or arbitrary update patterns.

## Optional figure regeneration

The plotting helper requires Matplotlib; it is not required for benchmarks.
To recreate all checked-in figures from the checked-in CSV data:

```bash
python3 -B benchmarks/plot_results.py \
  --results benchmarks/results --output benchmarks/figures
```

The helper creates `search_k5`, `search_k20`, and `search_k100`, each with
common and rare query panels, plus the six-panel overview `search_all_k`.
Every figure is saved as PNG, SVG, and PDF. All figures use production search
batch means, including BM25 scoring and Top-K selection. Points are medians
and shading shows the minimum-to-maximum range across five repetitions.
Both axes are logarithmic. In the overview, vertical scales are shared within
each query column so the three K values can be compared directly; common
and rare query columns have different ranges. No benchmark rerun is needed.
