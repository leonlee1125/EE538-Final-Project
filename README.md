# Local Document Search Engine

EE538 final project: a C++17 command-line search engine for local text files.
It supports Boolean AND search, BM25 ranking, document updates, and validated
index save/load. A custom chained term hash table stores postings, and a
custom templated heap supports bounded Top-K selection.

## Build and run

Requirements: a C++17 compiler, CMake 3.16 or newer, and Python 3 for the
automated tests and experiment scripts. The project was exercised on Linux
and WSL2. The core application has no third-party library dependencies.

```bash
git clone https://github.com/leonlee1125/EE538-Final-Project.git
cd EE538-Final-Project
cmake -S . -B /tmp/ee538-build -DCMAKE_BUILD_TYPE=Debug
cmake --build /tmp/ee538-build -j2
/tmp/ee538-build/docsearch
```

If the repository is already downloaded, start with the CMake commands from
its root directory. Use `help` inside the CLI to list commands; use `quit`
to exit. Paths below are Linux/WSL examples.

## Commands and search behavior

| Command | Behavior |
|---|---|
| `build <folder>` | Create a new index from top-level regular `.txt` files |
| `search --and "<query>"` | Return ascending IDs containing every query term |
| `search --top <k> "<query>"` | Return up to K BM25 results using Heap |
| `add <id> <file>` | Add a document with an unused positive ID |
| `replace <id> <file>` | Replace the contents of an existing document |
| `delete <id>` | Remove an existing document and its postings |
| `save <file>` | Export and serialize the current index |
| `load <file>` | Parse and validate a snapshot, then restore the index |
| `help` / `quit` | Show command help / exit |

Use double quotes around paths and queries containing spaces. IDs must fit
uint32 and be greater than zero. CLI K must be positive. Missing arguments,
extra arguments, and invalid commands produce errors on standard error;
the interactive session continues. A zero process exit status alone does
not establish that every entered command succeeded.

The tested tokenizer contract is ASCII-oriented: alphanumeric runs become
lowercase terms, and punctuation separates terms. Queries pass through the
same tokenizer as documents. Repeated query terms count once. An empty
tokenized query returns no matches.

BM25 considers documents containing at least one query term. Parameters are
k1=1.2 and b=0.75, with IDF `log(1 + (N-df+0.5)/(df+0.5))`.
Results sort by descending score, then ascending ID for equal scores.
Empty documents count toward N and average document length. An empty index
or an all-empty corpus returns no ranked results.

The C++ `searchTopK` API also exposes FullSort through `TopKMethod` for
correctness and performance comparisons. The CLI uses Heap. API K=0 returns
an empty result; the CLI rejects zero K as invalid input.

## Document IDs and persistence

Folder construction sorts file paths lexicographically and assigns IDs from
1. IDs come from file order, not numbers embedded in filenames. For example,
`D1.txt` and `D3.txt` receive IDs 1 and 2. Subdirectories and other extensions
are ignored. Zero-padding filenames provides natural numeric ordering.

Add, replace, delete, and save/load preserve existing IDs. Running build
again constructs a fresh index and assigns IDs again. Source file changes
are not watched automatically; use replace or build to update the index.

Snapshots contain document lengths and term postings, including term
frequencies, rather than original document text or source paths. Restoration
validates IDs, postings order, frequencies, document lengths, and arithmetic
bounds before replacing the live state. A rejected load preserves the
existing index. Snapshot output is a versioned text format; it does not
provide crash-safe or concurrent access guarantees.

## Demonstration and sample input/output

Run the checked demonstration after building:

```bash
python3 -B examples/run_demo.py --cli /tmp/ee538-build/docsearch
```

The script checks a production CLI session covering AND, BM25, add, replace,
delete, save/load, and error recovery. It creates temporary snapshot storage
and removes it afterward. See [demonstration guide](docs/DEMO.md),
[input template](examples/demo_commands.txt), and
[sample transcript](examples/sample_output.txt).

For the basic fixture, `search --and "heap queue"` returns ID 1, and
`search --top 2 "heap"` returns IDs 2 then 1.

## Automated correctness tests

```bash
ctest --test-dir /tmp/ee538-build --output-on-failure
```

| CTest group | Evidence |
|---|---|
| persistence | Snapshot file handling and persistence tests |
| snapshot_validation | Valid restoration, arithmetic overflow rejection, excessive frequencies, exact upper boundary, and preservation after failed restoration |
| search_reference | 660 comparisons against an independent Python full scan, covering AND and both BM25 selection policies |
| document_ids | Production CLI indexing with nonconsecutive and arbitrary filenames |
| index_workflow | 3,050 production CLI comparisons covering updates, empty states, errors, hash resizing, and reload in a fresh process |

The Python reference scans documents directly and fully sorts scores; it
does not reuse C++ postings intersection or heap code. IDs and ordering must
match exactly; BM25 score tolerances are relative 1e-10 and absolute 1e-12.
The search-driver tests isolate ranking behavior, while CLI tests exercise
production tokenization, indexing, mutations, and persistence together.
See [test documentation](tests/README.md).

An optional sanitizer build, where supported by the compiler/runtime:

```bash
cmake -S . -B /tmp/ee538-sanitize -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build /tmp/ee538-sanitize -j2
ctest --test-dir /tmp/ee538-sanitize --output-on-failure
```

## Performance experiments

```bash
python3 -B benchmarks/generate_corpus.py --output /tmp/ee538-benchmark-data
cmake -S . -B /tmp/ee538-release -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/ee538-release --target benchmark_search -j2
python3 -B benchmarks/run_benchmarks.py \
  --binary /tmp/ee538-release/benchmark_search \
  --data /tmp/ee538-benchmark-data \
  --output benchmarks/results-reproduced --repeats 5
```

Generation and result output directories must be new or empty. These commands
preserve the recorded `benchmarks/results/` folder. The experiment uses
1,000/10,000/100,000 documents, common/rare queries, K=5/20/100, Heap/FullSort,
and query-only versus 10% replacement workloads. Five processes per scale
produce 570 measurement rows with raw timings, summaries, resource values,
source hashes, and environment information.

For common queries at 100,000 documents and K=20, production search medians
were 12.664 ms for Heap and 23.398 ms for FullSort (about 1.85x ratio).
FullSort can be faster for small candidate sets. Large-scale timings have
noticeable variation; these synthetic results are not a general performance
guarantee. p95 describes five batch means, not individual-request tail
latency. Peak RSS is cumulative process memory, not isolated policy memory.

See [benchmark methodology](benchmarks/README.md),
[results and limitations](benchmarks/RESULTS.md), and
[raw measurements](benchmarks/results/raw.csv). The separately timed
selection model excludes scoring and must not be presented as end-to-end
search performance. Matplotlib is optional and only needed to regenerate
the supplied figures.

## Requirement-to-implementation evidence

| Requirement | Implementation | Supporting evidence |
|---|---|---|
| Custom hash structure | TermHashTable owns bucket chains and implements lookup, insertion, removal, and rehashing; it uses std::hash for the hash function | TermHashTable.hpp/.cpp; workflow test inserts 2,200 distinct terms |
| Custom heap structure and template | MinHeap<T, Compare> owns a vector and implements sift-up/down | MinHeap.hpp; Heap/FullSort reference comparisons |
| Inverted index and mutations | Sorted postings, per-document term counts, lengths, and corpus statistics | InvertedIndex.hpp/.cpp; index_workflow |
| AND algorithm | Two-pointer intersections of sorted posting lists | SearchEngine.cpp; search_reference and CLI tests |
| Ranked search algorithm | BM25 with bounded-heap or full-sort selection | SearchEngine.cpp; independent Python reference and benchmark equivalence checks |
| Class design and const correctness | Encapsulated index/hash/heap state; const query methods | Public headers and implementations |
| RAII and ownership | Standard containers own index/heap storage; file streams and temporary test directories manage resources | Implementation files and test scripts |
| Interface/policy design | IndexView provides virtual read-only index access; TopKMethod selects two policies with identical output semantics | IndexView.hpp; TestIndex driver; production index; Heap/FullSort tests |
| Persistence and invalid input | Versioned snapshot parsing, semantic restoration checks, overflow rejection | IndexStore.cpp; persistence, snapshot_validation, index_workflow |
| Independent correctness reference | Python token counts, direct document scans, and full sorting | reference_search.py; compare_search.py; test_index_workflow.py |
| Reproducible experiments | Fixed seed and checksums; three scales; factors beyond size; repeated timings; raw data, resources, and provenance | benchmarks/README.md; RESULTS.md; results/ |
| Sample input/output and demonstration | Checked CLI command sequence and code walkthrough guide | examples/ and docs/DEMO.md |

File names in the table refer to the corresponding `include/docsearch/`,
`src/`, `tests/`, or `benchmarks/` directories. TopKMethod is an explicit
policy parameter rather than a hierarchy of strategy objects: the scoring
and interface are shared, and only the final selection method varies.

## Team contributions

| Member | Contributions |
|---|---|
| Aleks Gonzalez | Tokenizer, custom term hash table, inverted index, document mutations, and corpus statistics |
| ShunPing Li | AND/BM25 search, templated heap, FullSort comparison, independent Python reference, integration/overflow tests and fixes, benchmark tooling and analysis, and project documentation |
| Cindy Zhou | CLI, index serialization/persistence, initial CMake configuration, and persistence tests |

The repository history provides contribution evidence. Benchmark tooling
and later CTest integration were added during project integration.

AI assistance was used for implementation suggestions, test and benchmark
code, documentation, and interpretation of measured results. Correctness
claims are supported by the retained tests. Recorded benchmark timings were
measured by running the project on the team's machine, not estimated by AI.

## Submission version

Submit the shared repository link with a fixed full commit or release tag.
After all submission materials are committed, obtain the full commit with:

```bash
git rev-parse HEAD
```

Record that value in the course submission. To reproduce that version,
check out the submitted commit and follow the build, test, demonstration,
and experiment commands above. The written report is a separate course
deliverable; the detailed benchmark analysis here supplies its measurement
evidence. Use the course's final announcement for demonstration logistics.
