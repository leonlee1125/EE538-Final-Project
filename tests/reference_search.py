import argparse
import json
import math
import re
from collections import Counter
from pathlib import Path


def tokenize(text):
    return [word.lower() for word in re.findall(r"[A-Za-z0-9]+", text)]


def read_documents(folder):
    if not folder.is_dir():
        raise ValueError(f"Folder does not exist: {folder}")

    documents = {}

    for path in sorted(folder.glob("*.txt")):
        match = re.fullmatch(r"D([0-9]+)", path.stem)
        if match is None:
            raise ValueError(f"Expected a filename like D1.txt: {path.name}")

        doc_id = int(match.group(1))
        if doc_id in documents:
            raise ValueError(f"Duplicate document ID: {doc_id}")

        text = path.read_text(encoding="utf-8")
        documents[doc_id] = Counter(tokenize(text))

    return documents


def search_and(documents, terms):
    if not terms:
        return []

    return sorted(
        doc_id
        for doc_id, counts in documents.items()
        if all(counts[term] > 0 for term in terms)
    )


def search_bm25(documents, terms, k):
    if not documents or not terms or k <= 0:
        return []

    lengths = {
        doc_id: sum(counts.values())
        for doc_id, counts in documents.items()
    }
    n = len(documents)
    average_length = sum(lengths.values()) / n

    if average_length == 0:
        return []

    # Recompute document frequencies directly from all documents.
    frequencies = {
        term: sum(counts[term] > 0 for counts in documents.values())
        for term in terms
    }

    results = []
    k1 = 1.2
    b = 0.75

    for doc_id, counts in documents.items():
        score = 0.0
        matched = False

        for term in terms:
            tf = counts[term]
            if tf == 0:
                continue

            matched = True
            df = frequencies[term]
            idf = math.log1p((n - df + 0.5) / (df + 0.5))
            normalization = k1 * (
                1 - b + b * lengths[doc_id] / average_length
            )
            score += idf * tf * (k1 + 1) / (tf + normalization)

        if matched:
            results.append({"doc_id": doc_id, "score": score})

    results.sort(key=lambda result: (-result["score"], result["doc_id"]))
    return results[:k]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("folder", type=Path)
    parser.add_argument("query")
    parser.add_argument("--mode", choices=["and", "bm25"], default="bm25")
    parser.add_argument("--k", type=int, default=5)
    args = parser.parse_args()

    if args.k < 0:
        parser.error("--k must be nonnegative")

    try:
        documents = read_documents(args.folder)
    except (OSError, UnicodeError, ValueError) as error:
        parser.error(str(error))

    # Repeated query terms count only once.
    terms = sorted(set(tokenize(args.query)))

    if args.mode == "and":
        results = search_and(documents, terms)
    else:
        results = search_bm25(documents, terms, args.k)

    print(json.dumps(results, indent=2))


if __name__ == "__main__":
    main()