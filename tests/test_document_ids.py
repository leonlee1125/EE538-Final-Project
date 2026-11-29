import argparse
import subprocess
import tempfile
from pathlib import Path

from reference_search import read_documents, search_and


def check_case(cli, files, expected):
    with tempfile.TemporaryDirectory(prefix="docsearch_ids_") as tmp:
        folder = Path(tmp)

        for filename, text in files.items():
            (folder / filename).write_text(text, encoding="utf-8")

        # These should not be imported.
        (folder / "ignored.csv").write_text("heap")
        (folder / "ignored.txt").mkdir()
        (folder / "ignored.txt" / "nested.txt").write_text("heap")

        documents = read_documents(folder)
        if len(documents) != len(files):
            raise AssertionError("Python imported unexpected files")

        commands = [f'build "{folder}"']

        for term, expected_id in expected.items():
            actual = search_and(documents, [term])
            if actual != [expected_id]:
                raise AssertionError(
                    f"Python: {term}: {actual} != {[expected_id]}"
                )

            commands.append(f'search --and "{term}"')

        commands.append("quit")

        result = subprocess.run(
            [str(cli)],
            input="\n".join(commands) + "\n",
            text=True,
            capture_output=True,
            timeout=10,
            check=True,
        )

        if result.stderr:
            raise AssertionError(result.stderr)

        responses = result.stdout.split("docsearch> ")[1:]
        if len(responses) != len(commands):
            raise AssertionError("Unexpected CLI output format")

        for response, (term, expected_id) in zip(
            responses[1:-1], expected.items()
        ):
            actual = [int(value) for value in response.split()]
            if actual != [expected_id]:
                raise AssertionError(
                    f"C++: {term}: {actual} != {[expected_id]}"
                )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--cli", type=Path, default=Path("/tmp/ee538-docsearch")
    )
    args = parser.parse_args()
    cli = args.cli.resolve()

    check_case(
        cli,
        {"D1.txt": "heap", "D3.txt": "queue"},
        {"heap": 1, "queue": 2},
    )
    print("PASS: nonconsecutive filenames")

    check_case(
        cli,
        {
            "notes.txt": "graph",
            "D3.txt": "queue",
            "D10.txt": "sorting",
            "D1.txt": "heap",
        },
        {"heap": 1, "sorting": 2, "queue": 3, "graph": 4},
    )
    print("PASS: filename ordering and arbitrary filenames")
    print("All document ID tests passed.")


if __name__ == "__main__":
    main()