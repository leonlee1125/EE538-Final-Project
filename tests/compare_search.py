import argparse
import json
import math
import random
import subprocess
from collections import Counter
from pathlib import Path

from reference_search import (
    read_documents,
    search_and,
    search_bm25,
    tokenize,
)


def run_cpp(driver, mode, documents, terms, k):
    lines = [str(len(documents))]

    for doc_id, counts in documents.items():
        tokens = list(counts.elements())
        lines.append(
            f"{doc_id} {len(tokens)} " + " ".join(tokens)
        )

    lines.append(f"{k} {len(terms)} " + " ".join(terms))

    completed = subprocess.run(
        [str(driver), mode],
        input="\n".join(lines) + "\n",
        capture_output=True,
        text=True,
        timeout=5,
        check=True,
    )
    return json.loads(completed.stdout)


def check_ranked(actual, expected, label):
    actual_ids = [row["doc_id"] for row in actual]
    expected_ids = [row["doc_id"] for row in expected]

    if actual_ids != expected_ids:
        raise AssertionError(
            f"{label}: IDs differ: {actual_ids} != {expected_ids}"
        )

    for got, wanted in zip(actual, expected):
        if not math.isclose(
            got["score"],
            wanted["score"],
            rel_tol=1e-10,
            abs_tol=1e-12,
        ):
            raise AssertionError(
                f"{label}: score differs for document {got['doc_id']}: "
                f"{got['score']} != {wanted['score']}"
            )


def make_documents(texts):
    return {
        doc_id: Counter(tokenize(text))
        for doc_id, text in texts.items()
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--driver",
        type=Path,
        default=Path("/tmp/ee538-search-driver"),
    )
    args = parser.parse_args()
    driver = args.driver.resolve()

    if not driver.is_file():
        parser.error(f"Compile the C++ driver first: {driver}")

    fixture_folder = Path(__file__).parent / "fixtures" / "basic"
    basic = read_documents(fixture_folder)

    # Check the small fixture against known answers first.
    if search_and(basic, ["heap", "queue"]) != [1]:
        raise AssertionError("Basic AND fixture does not match")

    expected = search_bm25(basic, ["heap"], 2)
    check_ranked(
        expected,
        [
            {"doc_id": 2, "score": 0.6462549902128865},
            {"doc_id": 1, "score": 0.4700036292457356},
        ],
        "Basic BM25 fixture",
    )

    rng = random.Random(538)
    vocabulary = ["heap", "queue", "graph", "sorting", "path"]

    random_documents = {
        100 + i * 7: Counter(
            rng.choices(vocabulary, k=rng.randint(0, 40))
        )
        for i in range(40)
    }

    datasets = {
        "basic": basic,
        "empty_corpus": {},
        "empty_documents": make_documents({1: "", 2: ""}),
        "varied_lengths": make_documents({
            9: "heap " * 20 + "queue",
            2: "heap",
            30: "",
            7: "queue graph sorting path",
        }),
        "ties": make_documents({
            doc_id: "heap queue"
            for doc_id in [20, 3, 15, 8, 1, 40, 12, 6]
        }),
        "seeded_random": random_documents,
    }

    queries = [
        "heap",
        "queue",
        "heap queue",
        "queue heap",
        "heap heap",
        "heap banana",
        "banana",
        "",
        "HEAP, queue!",
        "graph sorting",
    ]
    k_values = [0, 1, 2, 5, 100]
    checks = 0

    for name, documents in datasets.items():
        for query in queries:
            # Preserve duplicates in the input sent to C++.
            terms = tokenize(query)
            reference_terms = sorted(set(terms))
            label = f"{name}, query={query!r}"

            expected_and = search_and(documents, reference_terms)
            actual_and = run_cpp(driver, "and", documents, terms, 0)

            if actual_and != expected_and:
                raise AssertionError(
                    f"{label}: AND differs: "
                    f"{actual_and} != {expected_and}"
                )
            checks += 1

            for k in k_values:
                expected_ranked = search_bm25(
                    documents, reference_terms, k
                )

                for mode in ["heap", "sort"]:
                    actual = run_cpp(
                        driver, mode, documents, terms, k
                    )
                    check_ranked(
                        actual,
                        expected_ranked,
                        f"{label}, mode={mode}, k={k}",
                    )
                    checks += 1

        print(f"PASS: {name}")

    print(f"All {checks} search comparisons passed.")


if __name__ == "__main__":
    main()