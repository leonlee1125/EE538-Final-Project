"""Plot production search timings; requires Matplotlib."""

import argparse
import csv
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import FixedLocator, FuncFormatter


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    with (args.results / "summary.csv").open(encoding="utf-8") as stream:
        rows = list(csv.DictReader(stream))
    plt.rcParams.update({"font.family": "DejaVu Sans", "font.size": 10,
                         "axes.spines.top": False, "axes.spines.right": False,
                         "svg.fonttype": "none"})
    figure, axes = plt.subplots(1, 2, figsize=(10, 4.7))
    for axis, query, title in zip(axes, ("common", "rare"),
                                 ("Common terms: all documents are candidates",
                                  "Rare terms: 1% of documents are candidates")):
        for method, label, color, marker in (
                ("heap", "Heap", "#1565C0", "o"),
                ("full_sort", "FullSort", "#C25100", "s")):
            selected = sorted((row for row in rows if row["phase"] == "search"
                               and row["k"] == "20" and row["query"] == query
                               and row["method"] == method),
                              key=lambda row: int(row["documents"]))
            sizes = [int(row["documents"]) for row in selected]
            if not sizes:
                raise ValueError(f"No production search data for {query}/{method}")
            axis.plot(sizes, [float(row["median_ms_per_op"]) for row in selected],
                      color=color, marker=marker, linewidth=2, label=label)
            axis.fill_between(sizes,
                              [float(row["min_ms_per_op"]) for row in selected],
                              [float(row["max_ms_per_op"]) for row in selected],
                              color=color, alpha=0.13)
        axis.set_xscale("log")
        axis.set_yscale("log")
        axis.xaxis.set_major_locator(FixedLocator(sizes))
        axis.xaxis.set_major_formatter(FuncFormatter(lambda value, _: f"{value / 1000:g}k"))
        axis.set_xlabel("Documents (log scale)")
        axis.set_ylabel("Mean search time per call (ms, log scale)")
        axis.set_title(title, fontsize=10, pad=12)
        axis.grid(axis="y", which="major", alpha=0.2)
        axis.legend(frameon=False)
    figure.suptitle("Production BM25 search · K = 20", fontsize=15, fontweight="bold")
    figure.text(0.5, 0.025,
                "Points: median of 5 process batch means. Shading: min–max. "
                "Synthetic corpus; WSL2; Release -O3.",
                ha="center", fontsize=8.5, color="#444444")
    figure.tight_layout(rect=(0, 0.07, 1, 0.93), w_pad=3)
    args.output.mkdir(parents=True, exist_ok=True)
    for extension in ("png", "svg", "pdf"):
        path = args.output / f"search_k20.{extension}"
        figure.savefig(path, dpi=180, facecolor="white")
        print(path)
    plt.close(figure)


if __name__ == "__main__":
    main()
