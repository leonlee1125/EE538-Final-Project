"""Run a checked CLI demonstration using temporary snapshot storage."""

import argparse
import json
import math
import subprocess
import tempfile
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cli", type=Path, default=Path("/tmp/ee538-build/docsearch"))
    args = parser.parse_args()
    cli = args.cli.resolve()
    if not cli.is_file():
        parser.error(f"CLI executable does not exist: {cli}")
    repository = Path(__file__).resolve().parents[1]
    template = (repository / "examples/demo_commands.txt").read_text(encoding="utf-8")
    expected = [
        ("prefix", "Index built from "),
        ("ids", [1]),
        ("rank", [(2, 0.6462549902128863), (1, 0.4700036292457355)]),
        ("prefix", "Document 9 added"),
        ("ids", [3, 9]),
        ("prefix", "Document 9 replaced"),
        ("ids", [3]),
        ("ids", [2, 9]),
        ("prefix", "Document 2 deleted"),
        ("ids", [9]),
        ("prefix", "Index saved to "),
        ("prefix", "Document 9 deleted"),
        ("ids", []),
        ("prefix", "Index loaded from "),
        ("ids", [9]),
        ("prefix", "Error: "),
        ("ids", [9]),
        ("ids", []),
    ]
    with tempfile.TemporaryDirectory(prefix="docsearch demo ") as temporary:
        snapshot = Path(temporary) / "index.txt"
        commands = template.replace("@SNAPSHOT@", json.dumps(str(snapshot))).splitlines()
        if len(commands) != len(expected):
            raise ValueError("Demo template and expected results have different lengths")
        result = subprocess.run([str(cli)], input="\n".join(commands) + "\n",
                                cwd=repository, text=True, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=30, check=True)
        parts = result.stdout.split("docsearch> ")
        if len(parts) - 1 != len(commands):
            raise ValueError("Unexpected CLI prompt count")
        print(parts[0].strip())
        for command, output, (kind, want) in zip(commands, parts[1:], expected):
            output = output.strip()
            if kind == "prefix":
                if not output.startswith(want):
                    raise ValueError(f"{command}: unexpected output {output!r}")
            elif kind == "ids":
                if [int(line) for line in output.splitlines()] != want:
                    raise ValueError(f"{command}: unexpected IDs {output!r}")
            else:
                actual = [line.split() for line in output.splitlines()]
                if len(actual) != len(want):
                    raise ValueError(f"{command}: unexpected rank count")
                for values, (doc_id, score) in zip(actual, want):
                    if (len(values) != 2 or int(values[0]) != doc_id
                            or not math.isclose(float(values[1]), score,
                                                rel_tol=1e-10, abs_tol=1e-12)):
                        raise ValueError(f"{command}: unexpected rank {values}")
            print(f"docsearch> {command}")
            if output:
                print(output)
            elif command != "quit":
                print("[no matches]")
        print("PASS: build, AND/BM25, add, replace, delete, save/load, and error recovery.")


if __name__ == "__main__":
    main()
