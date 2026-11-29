import argparse
import json
import math
import random
import subprocess
import tempfile
from collections import Counter
from pathlib import Path

from reference_search import search_and, search_bm25, tokenize


QUERIES = ["heap", "queue", "heap queue", "HEAP!! queue", "heap heap",
           "graph sorting", "missing", "", "term0", "term2199"]


def quoted(value):
    return json.dumps(str(value))


class Session:
    def __init__(self, cli):
        self.cli = cli
        self.steps = []
        self.documents = {}

    def command(self, command, prefix):
        self.steps.append((command, "prefix", prefix))

    def check(self):
        for query in QUERIES:
            terms = sorted(set(tokenize(query)))
            self.steps.append((f"search --and {quoted(query)}", "and",
                               search_and(self.documents, terms)))
            for k in (1, 2, 5, 100):
                self.steps.append((f"search --top {k} {quoted(query)}", "bm25",
                                   search_bm25(self.documents, terms, k)))

    def run(self):
        commands = [step[0] for step in self.steps] + ["quit"]
        result = subprocess.run(
            [str(self.cli)], input="\n".join(commands) + "\n", text=True,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            timeout=60, check=True,
        )
        responses = result.stdout.split("docsearch> ")[1:]
        if len(responses) != len(commands):
            raise AssertionError("Unexpected CLI prompt count: " + result.stdout[-2000:])
        comparisons = 0
        for (command, kind, expected), response in zip(self.steps, responses):
            output = response.strip()
            if kind == "prefix":
                if not output.startswith(expected):
                    raise AssertionError(f"{command}: expected {expected!r}, got {output!r}")
                continue
            if "Error:" in output:
                raise AssertionError(f"{command}: {output}")
            if kind == "and":
                actual = [int(line) for line in output.splitlines()]
                if actual != expected:
                    raise AssertionError(f"{command}: {actual} != {expected}")
            else:
                actual = [line.split() for line in output.splitlines()]
                if len(actual) != len(expected):
                    raise AssertionError(f"{command}: result count differs")
                for row, want in zip(actual, expected):
                    if (len(row) != 2 or int(row[0]) != want["doc_id"] or
                            not math.isclose(float(row[1]), want["score"],
                                             rel_tol=1e-10, abs_tol=1e-12)):
                        raise AssertionError(f"{command}: {row} != {want}")
            comparisons += 1
        if responses[-1].strip():
            raise AssertionError("Unexpected output after quit")
        return comparisons


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cli", type=Path, default=Path("/tmp/ee538-build/docsearch"))
    args = parser.parse_args()
    cli = args.cli.resolve()
    if not cli.is_file():
        parser.error(f"CLI executable does not exist: {cli}")

    with tempfile.TemporaryDirectory(prefix="docsearch workflow ") as temporary:
        root = Path(temporary)
        corpus = root / "corpus"
        corpus.mkdir()
        initial = ["Heap priority queue.", "heap heap sorting", "queue graph routing"]
        for doc_id, text in enumerate(initial, 1):
            (corpus / f"D{doc_id}.txt").write_text(text, encoding="utf-8")
        session = Session(cli)
        session.command(f"build {quoted(corpus)}", "Index built from ")
        session.documents = {i: Counter(tokenize(text))
                             for i, text in enumerate(initial, 1)}
        session.check()
        serial = 0

        def update(operation, doc_id, text):
            nonlocal serial
            serial += 1
            path = root / f"document {serial}.txt"
            path.write_text(text, encoding="utf-8")
            verb = "added" if operation == "add" else "replaced"
            session.command(f"{operation} {doc_id} {quoted(path)}",
                            f"Document {doc_id} {verb}")
            session.documents[doc_id] = Counter(tokenize(text))
            session.check()

        def delete(doc_id):
            session.command(f"delete {doc_id}", f"Document {doc_id} deleted")
            del session.documents[doc_id]
            session.check()

        update("add", 9, "HEAP, queue! graph graph 123")
        update("replace", 1, "graph sorting")
        delete(2)
        update("add", 2, "heap queue")
        update("add", 20, "")
        update("replace", 9, "")
        snapshot = root / "saved index.txt"
        session.command(f"save {quoted(snapshot)}", "Index saved to ")
        saved = {i: counts.copy() for i, counts in session.documents.items()}
        delete(1)
        session.command(f"load {quoted(snapshot)}", "Index loaded from ")
        session.documents = {i: counts.copy() for i, counts in saved.items()}
        session.check()

        malformed = root / "malformed.txt"
        malformed.write_text("not an index\n", encoding="utf-8")
        invalid = root / "invalid snapshot.txt"
        invalid.write_text('DOCSEARCH 1\nDOCUMENTS 1\n7 1\nTERMS 1\n"heap" 1\n99 1\n',
                           encoding="utf-8")
        absent = quoted(root / "does not exist")
        for command in (f"add 1 {quoted(corpus / 'D1.txt')}",
                        f"replace 1 {absent}", "delete 999", f"load {absent}",
                        f"build {absent}", f"load {quoted(malformed)}",
                        f"load {quoted(invalid)}", 'search --top 0 "heap"'):
            session.command(command, "Error: ")
            session.check()

        rng = random.Random(538)
        vocabulary = ["heap", "queue", "graph", "sorting", "path", "123"]
        for _ in range(32):
            available = [i for i in range(1, 31) if i not in session.documents]
            operation = rng.choice(["add", "replace", "delete"])
            if not session.documents:
                operation = "add"
            if operation == "add" and not available:
                operation = "replace"
            if operation == "delete":
                delete(rng.choice(sorted(session.documents)))
            else:
                doc_id = rng.choice(available if operation == "add"
                                    else sorted(session.documents))
                text = " ".join(rng.choices(vocabulary, k=rng.randint(0, 40)))
                update(operation, doc_id, text)

        update("add", 100, " ".join(f"term{i}" for i in range(2200)))
        update("replace", 100, "heap queue")
        delete(100)
        for doc_id in sorted(session.documents):
            delete(doc_id)
        update("add", 7, "")
        update("replace", 7, "heap heap queue")
        session.command(f"save {quoted(snapshot)}", "Index saved to ")
        count = session.run()
        print(f"PASS: mutations, rejected commands, hash resizing ({count} comparisons)")

        restarted = Session(cli)
        restarted.command(f"load {quoted(snapshot)}", "Index loaded from ")
        restarted.documents = session.documents
        restarted.check()
        count += restarted.run()
        print("PASS: reload in a fresh process")
        print(f"All {count} CLI search comparisons passed.")


if __name__ == "__main__":
    main()
