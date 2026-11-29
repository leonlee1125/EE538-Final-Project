# Recorded benchmark results

## Scope and validation

This experiment used synthetic corpora of 1,000, 10,000, and 100,000 documents,
100–300 tokens each, generated with seed 538. Five fresh benchmark processes
were run at each scale. All 15 processes completed their built-in correctness
checks. The 570 raw rows match the per-process CSV files and logs. The 114
summary rows and 48 FullSort/Heap ratios were independently recalculated from
the raw data with matching results. The three benchmark source files match
the SHA-256 hashes recorded by the runner.

The common query has N BM25 candidates; the rare query has floor(N/100).
K takes values 5, 20, and 100. Both ranking policies use identical BM25 scoring
and return score-descending, document-ID-ascending results. The benchmark
checks policy equivalence before timing and again after mixed workloads.
It also checks expected AND IDs and index invariants.

All times below are in milliseconds. Tables use medians of five process batch
means unless stated otherwise. These are in-process API times, excluding
process startup, CLI parsing, and terminal output. Full methodology and
reproduction commands are in [README.md](README.md).

## Environment and version

- CPU: AMD Ryzen 9 8940HX with Radeon Graphics; 32 logical CPUs exposed.
- OS: WSL2 Linux 6.6.87.2, x86-64; approximately 19.14 GiB memory exposed.
- Compiler: GCC 13.3.0; C++17; CMake 3.28.3; Python 3.12.3.
- Build: Release, `-O3 -DNDEBUG`; benchmark executes sequentially.
- Run: November 29, 2026, 10:18–10:19 UTC.
- Base commit: `f47199892941cb02dbb748ba9dc7ea6c3a35eb06`.
- Working tree during measurement: CMake modified; benchmarks untracked.
  This base commit alone does not identify the complete benchmark source.
  The recorded source hashes identify the files used for measurement; retain
  the benchmark source alongside these results in the submitted repository.
- Executable SHA-256: `7544c2a22d2a17c59230bbb416401aa0064625421a35493c8b2954dff20fa80b`.

## Production BM25 search

The ratio below is FullSort median divided by Heap median. Values greater
than one favor Heap.

### Common query: all documents are candidates

| Documents | K | Heap ms/search | FullSort ms/search | Ratio |
| --- | --- | --- | --- | --- |
| 1,000 | 5 | 0.041779 | 0.052583 | 1.26x |
| 1,000 | 20 | 0.042758 | 0.052493 | 1.23x |
| 1,000 | 100 | 0.047217 | 0.052551 | 1.11x |
| 10,000 | 5 | 0.517901 | 1.077601 | 2.08x |
| 10,000 | 20 | 0.537053 | 1.085925 | 2.02x |
| 10,000 | 100 | 0.530907 | 1.095047 | 2.06x |
| 100,000 | 5 | 13.613819 | 22.085690 | 1.62x |
| 100,000 | 20 | 12.664124 | 23.398481 | 1.85x |
| 100,000 | 100 | 12.744054 | 23.366082 | 1.83x |

At K=20, Heap's median search time is lower by factors of 1.23, 2.02, and
1.85 across the three scales. At 100,000 documents this is 12.664 ms versus
23.398 ms, approximately 45.9% lower median elapsed time. The advantage is
visible for all tested common-query K values, but it is not monotonic in
corpus size or K. Measurement variation and the shared scoring work limit
what can be inferred from small differences.

### Rare query: K=20

| Documents | Candidates | Heap ms/search | FullSort ms/search | Ratio |
| --- | --- | --- | --- | --- |
| 1,000 | 10 | 0.00041742 | 0.00030509 | 0.73x |
| 10,000 | 100 | 0.00330760 | 0.00394940 | 1.19x |
| 100,000 | 1,000 | 0.08000020 | 0.08964360 | 1.12x |

At 1,000 documents there are only ten candidates, so K=20 retains every
candidate. FullSort is faster in this case. At 10,000 and 100,000 documents,
Heap has lower K=20 medians, with smaller advantages than for common queries.
For the 10,000-document rare query with K=100, all 100 candidates are retained
and FullSort is also faster (0.003906 versus 0.004902 ms). Thus the experiment
does not support claiming Heap is always faster. Sub-microsecond measurements
at the smallest candidate count are particularly sensitive to overhead.

## Isolated selection model

The benchmark-only selector model uses precomputed, identically shuffled
candidates. At 100,000 documents, common query, K=20, its medians are
0.074240 ms for Heap and 6.728455 ms for FullSort, a ratio of 90.63.
This is a model of the selection stage, not a production-function speedup:
the production search medians for that case differ by 1.85x. The model omits
scoring and hash-map access, and candidate traversal differs from production.
Do not label the 90.63x ratio as an end-to-end search improvement.

For M candidates and K smaller than M, bounded-heap selection takes
O(M log K + K log K) time including ranked output, while FullSort takes
O(M log M). The heap retains O(K) candidate entries; FullSort retains O(M).
Both production policies still maintain the O(M) score map. Heap selection
therefore does not make the entire search use O(K) memory. When K approaches
M, the heap's asymptotic selection benefit disappears.

## Build, persistence, and resources

| Documents | Build ms | Save ms | Load ms | Build peak MiB | Whole-process peak MiB | Index MiB |
| --- | --- | --- | --- | --- | --- | --- |
| 1,000 | 27.94 | 3.06 | 3.46 | 19.50 | 19.50 | 0.220 |
| 10,000 | 278.95 | 24.52 | 28.07 | 42.25 | 45.75 | 2.367 |
| 100,000 | 3062.79 | 282.76 | 330.47 | 364.02 | 403.21 | 26.823 |

Build, save, and load times increase roughly with corpus size in these
measurements. The 100,000-document index contains 20,018,405 tokens and builds
in a median 3.063 seconds. Its saved text snapshot is 28,125,926 bytes
(26.823 MiB). The median build-phase process peak is 364.02 MiB; the maximum
peak observed anywhere in a process is 403.21 MiB.

Build peak is the median across process runs; whole-process peak is the
maximum across runs and phases. Both are cumulative process RSS high-water
marks including runtime overhead. Later phases include snapshot and candidate
buffers and allocator retention. These are not memory measurements isolated
by policy. Save includes snapshot export and validation. Load includes
parsing and restoration. File caches are not flushed, and save completion
does not imply durable disk synchronization.

AND intersection medians for common queries are 0.001874, 0.016734, and
0.190739 ms as corpus size grows; rare-query medians are 0.000109, 0.000284,
and 0.001187 ms. Ten add/replace/delete cycles have mean per-operation
medians of 0.011567, 0.012970, and 0.030290 ms. These update-cycle values
combine all three operations and should not be assigned to any one API.

## Mixed workload

Each workload batch contains 100 operations at K=20. The mixed stream
contains 90 searches and 10 document replacements, rather than 100 searches.
The following table shows Heap results; FullSort results are retained in
`summary.csv` and `speedups.csv`.

| Documents | Query | Query-only ms/operation | 10% replacements ms/operation |
| --- | --- | --- | --- |
| 1,000 | common | 0.04214966 | 0.04048782 |
| 1,000 | rare | 0.00041870 | 0.00264341 |
| 10,000 | common | 0.54940438 | 0.50657515 |
| 10,000 | rare | 0.00332613 | 0.00690452 |
| 100,000 | common | 12.53184162 | 12.17352169 |
| 100,000 | rare | 0.07143629 | 0.11067945 |

Replacing ten documents adds both rare terms and changes document lengths
and corpus statistics. The rare workload is more expensive per operation
when replacements are included. The common workload can have a lower mean
per operation because ten full searches are replaced by update operations;
it also has measurement variation. This does not show that updates reduce
query latency. A workload mean combines different operation types, and
individual-query latency was not recorded. Only replacements are used for
the mixed workload; other update distributions could behave differently.

## Variability and limits

At 100,000 documents, K=20:

| Query | Policy | Median ms | p95 ms | Min ms | Max ms |
| --- | --- | --- | --- | --- | --- |
| common | heap | 12.664124 | 24.056098 | 10.401325 | 25.087245 |
| common | full_sort | 23.398481 | 25.699572 | 17.357870 | 26.070727 |
| rare | heap | 0.080000 | 0.084376 | 0.059804 | 0.084547 |
| rare | full_sort | 0.089644 | 0.101647 | 0.070112 | 0.102404 |

The common-query Heap batch means range from 10.40 to 25.09 ms. Retain this
variation when discussing the 12.66 ms median. p95 is linearly interpolated
from only five process batch means, so it is close to the maximum. It is
not the p95 of individual search requests or a confidence bound.

The experiment uses one synthetic generator, two query pairs, one machine,
and sequential runs. It does not control OS scheduling, CPU frequency, or
other activity. The small number of repetitions and larger-scale variation
limit precise speedup claims. Real text, more varied queries, and other
update streams require additional measurements before generalizing.

## Figure and source data

![Production BM25 search at K=20](figures/search_k20.png)

Points show medians of process batch means; shading shows minimum-to-maximum
variation. Both axes use logarithmic scales. The two panels use different
y-axis ranges. The selection model is excluded from this figure.

Evidence: [raw measurements](results/raw.csv), [summaries](results/summary.csv),
[ratios](results/speedups.csv), [resources](results/resources.csv),
[environment](results/environment.json), and [corpus manifest](results/manifest.json).
