"""Generate deterministic synthetic text corpora for search benchmarks."""

import argparse
import hashlib
import json
import random
from pathlib import Path


def generate(output, sizes, seed):
    output.mkdir(parents=True, exist_ok=True)
    if any(output.iterdir()):
        raise ValueError(f"Output directory must be empty: {output}")

    manifest = {
        "generator_version": 1,
        "seed": seed,
        "min_tokens": 100,
        "max_tokens": 300,
        "topic_count": 32,
        "terms_per_topic": 32,
        "queries": {
            "common": ["common0", "common1"],
            "rare": ["rare0", "rare1"],
        },
        "corpora": [],
    }
    for size in sizes:
        # Restart the seed so smaller corpora are prefixes of larger ones.
        rng = random.Random(seed)
        folder = output / str(size)
        folder.mkdir()
        digest = hashlib.sha256()
        total_tokens = 0
        for doc_id in range(1, size + 1):
            length = rng.randint(100, 300)
            words = ["common0", "common1"]
            if doc_id % 100 == 0:
                words.append("rare0")
            if doc_id % 1000 == 0:
                words.append("rare1")
            topic = (doc_id - 1) % 32
            words.extend(f"topic{topic}word{rng.randrange(32)}"
                         for _ in range(length - len(words)))
            name = f"D{doc_id:09d}.txt"
            data = (" ".join(words) + "\n").encode("ascii")
            (folder / name).write_bytes(data)
            digest.update(name.encode("ascii") + b"\n" + data)
            total_tokens += length

        manifest["corpora"].append({
            "path": str(size),
            "documents": size,
            "total_tokens": total_tokens,
            "mean_tokens": total_tokens / size,
            "sha256": digest.hexdigest(),
            "common_bm25_candidates": size,
            "rare_bm25_candidates": size // 100,
            "common_and_matches": size,
            "rare_and_matches": size // 1000,
        })
        print(f"Generated {size:,} documents ({total_tokens:,} tokens)", flush=True)

    path = output / "manifest.json"
    path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Manifest: {path}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--sizes", type=int, nargs="+", default=[1000, 10000, 100000])
    parser.add_argument("--seed", type=int, default=538)
    args = parser.parse_args()
    if any(size <= 0 or size > 4294967295 for size in args.sizes):
        parser.error("Each corpus size must be a positive uint32 value")
    if len(set(args.sizes)) != len(args.sizes):
        parser.error("Corpus sizes must be unique")
    try:
        generate(args.output, sorted(args.sizes), args.seed)
    except (OSError, ValueError) as error:
        parser.exit(1, f"Error: {error}\n")


if __name__ == "__main__":
    main()
