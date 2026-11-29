# Search Correctness Tests

Run these commands from the repository root.

## Build the C++ test driver

```bash
g++ -std=c++17 -Wall -Wextra -Iinclude \
    tests/search_driver.cpp src/SearchEngine.cpp \
    -o /tmp/ee538-search-driver
```

## Run automated comparisons

```bash
python3 -B tests/compare_search.py
```

Expected final output:

```text
All 660 search comparisons passed.
```

## Test coverage

The tests compare C++ AND search and both BM25 top-K methods
(Heap and FullSort) against an independent Python full-scan reference.

Six datasets cover:

- A small corpus with known answers.
- An empty corpus.
- Empty documents.
- Different document lengths and nonconsecutive document IDs.
- Equal scores, ordered by ascending document ID.
- Random documents generated with seed 538.

Queries cover multiple terms, repeated terms, unknown terms,
and empty queries. Ranked searches use K = 0, 1, 2, 5, and 100.

Document IDs and result order must match exactly.
Scores are compared with relative tolerance 1e-10 and
absolute tolerance 1e-12.

## Scope

The C++ driver uses a test-only IndexView adapter.
Python tokenizes the input before sending it to C++.

These tests validate search and ranking behavior.
They do not yet validate the production tokenizer, custom hash table,
incremental updates, snapshot save/load, or CLI.

The 660 comparisons are correctness checks, not performance measurements.
## Document ID rules and integration test

When building from a folder, both C++ and Python sort the paths of
regular .txt files and assign IDs starting from 1.
Subdirectories and files with other extensions are ignored.

IDs come from filename order, not the numbers in filenames.
For example, D1.txt and D3.txt receive IDs 1 and 2.
Add, replace, delete, and save/load preserve existing document IDs.
Running build again creates a new index and assigns IDs again.

Build the production CLI and run the ID integration test:

```bash
g++ -std=c++17 -Wall -Wextra -Iinclude \
    src/main.cpp src/InvertedIndex.cpp src/TermHashTable.cpp \
    src/Tokenizer.cpp src/SearchEngine.cpp src/IndexStore.cpp \
    -o /tmp/ee538-docsearch
python3 -B tests/test_document_ids.py
```

Expected final output: All document ID tests passed.

## Snapshot validation tests with CMake

Requires CMake 3.16 or newer and a C++17 compiler.
Run from the repository root:

    cmake -S . -B /tmp/ee538-build -DCMAKE_BUILD_TYPE=Debug
    cmake --build /tmp/ee538-build -j2
    ctest --test-dir /tmp/ee538-build --output-on-failure

The persistence and snapshot_validation test groups must pass.

Snapshot validation covers:
- Restoring a valid snapshot.
- Rejecting overflow in the total document length.
- Rejecting overflow in a document's term-frequency sum.
- Rejecting term frequencies exceeding the declared document length.
- Accepting the exact size_t upper boundary.

After each rejected restore, the original snapshot, document statistics,
AND results, and BM25 results must remain unchanged.
These tests use numeric metadata without allocating huge document buffers.

## Run the complete test suite

Requirements: CMake 3.16 or newer, a C++17 compiler, and Python 3.
The Python tests use only the standard library.

From the repository root:

    cmake -S . -B /tmp/ee538-build -DCMAKE_BUILD_TYPE=Debug
    cmake --build /tmp/ee538-build -j2
    ctest --test-dir /tmp/ee538-build --output-on-failure

CTest runs five test groups:

- persistence: index serialization and persistence tests.
- snapshot_validation: snapshot validation and arithmetic overflow checks.
- search_reference: 660 AND/BM25 comparisons against an independent Python reference, including Heap and FullSort.
- document_ids: production CLI folder indexing and document ID assignment.
- index_workflow: 3,050 production CLI search comparisons against the Python reference.

The workflow test covers additions, replacements, deletions, ID reuse,
empty documents, an empty index, repeated query terms, case and punctuation,
different K values, and fixed-seed random updates.
It also exercises hash table resizing with 2,200 distinct terms,
save/load restoration, and loading in a fresh process.

Rejected commands include duplicate IDs, missing files or documents,
invalid folders, malformed snapshots, invalid snapshot references,
and zero K. Search results are checked after each rejected command
to verify that the existing index is preserved.

Document IDs and result ordering must match exactly.
BM25 scores use relative tolerance 1e-10 and absolute tolerance 1e-12.
Temporary test files are automatically removed.
