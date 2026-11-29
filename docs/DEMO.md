# Demonstration and code walkthrough

## Prepare

Run from the repository root:

```bash
cmake -S . -B /tmp/ee538-build -DCMAKE_BUILD_TYPE=Debug
cmake --build /tmp/ee538-build -j2
ctest --test-dir /tmp/ee538-build --output-on-failure
python3 -B examples/run_demo.py --cli /tmp/ee538-build/docsearch
```

The demonstration invokes the production CLI, prints commands and responses,
checks expected IDs and initial BM25 scores, and uses an automatically cleaned
temporary snapshot directory. An intentional invalid delete demonstrates
error handling. `[no matches]` is added by the wrapper for clarity; the CLI
itself prints no result lines for an empty result.

The input template is [demo_commands.txt](../examples/demo_commands.txt).
The wrapper substitutes a quoted temporary filename for `@SNAPSHOT@`.
[sample_output.txt](../examples/sample_output.txt) shows the checked transcript;
its temporary directory is normalized for readability. BM25 scores may differ
slightly in the last printed decimal digits across compiler/platform builds.

## Explain the operations

| Operation | Expected observation | What to explain |
|---|---|---|
| Build the basic fixture | Three documents, assigned IDs 1, 2, 3 | Tokenization, sorted file paths, index construction |
| AND: heap queue | ID 1 | Sorted postings intersection |
| BM25: heap, K=2 | IDs 2, 1 | Term frequency, length normalization, Top-K ranking |
| Add ID 9 using D3.txt | graph returns IDs 3, 9 | New posting entries and corpus statistics |
| Replace ID 9 using D2.txt | graph returns only 3; heap sorting returns 2, 9 | Old terms removed, new frequencies inserted |
| Delete ID 2 | heap sorting returns only 9 | Posting removal and document statistics |
| Save, delete ID 9, search | No heap sorting matches | Snapshot captures earlier state |
| Load and search again | heap sorting returns 9 | Saved IDs and index statistics restored |
| Delete missing ID 999 | Error, then heap sorting still returns 9 | Error recovery preserves the live index |

For a manual demonstration, launch `/tmp/ee538-build/docsearch` and enter the
commands interactively. Replace `@SNAPSHOT@` with a writable temporary path
before manually entering save/load commands.

## Walk through the implementation

| Component | Files | Points to explain |
|---|---|---|
| Tokenization and indexing | Tokenizer.cpp, TermHashTable.cpp, InvertedIndex.cpp | ASCII-oriented terms; custom buckets and rehashing; sorted postings; add/replace/delete |
| Search and selection | SearchEngine.cpp, MinHeap.hpp, IndexView.hpp | AND intersection; BM25; duplicate query terms; worst retained result at the heap root; ties by ID; Heap/FullSort policy |
| CLI and persistence | main.cpp, IndexStore.cpp, Types.hpp | Command parsing; positive IDs; snapshot format; validation; restoration after a failed load |
| Correctness evidence | tests/README.md and five CTest groups | Independent full-scan reference; mutation comparisons; invalid snapshots and overflow |
| Measurements | benchmarks/README.md and RESULTS.md | Three scales; query frequency; K; mixed updates; repeated timings and limitations |

Each member should explain the implementation they contributed and how it
fits the shared interfaces. Review any integration changes made to that
component before the demonstration.

## Explain the measured result accurately

For the common query at 100,000 documents and K=20, production search medians
are 12.664 ms with Heap and 23.398 ms with FullSort, a ratio of about 1.85.
Both policies compute scores for all matching candidates. Heap reduces the
work used to select the best K results; it does not avoid all candidate
scoring. FullSort can be faster when the candidate set is small or K retains
nearly all candidates.

The much larger selection-model speedup excludes scoring and is not an
end-to-end search result. Also explain that p95 summarizes five batch means,
memory is process peak RSS, and the data is synthetic. This guide does not
assume a presentation duration; use the final course announcement for the
actual demonstration format and schedule.
