"""Plot production search timings; requires Matplotlib."""

import argparse
import csv
import math
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import FixedLocator, FuncFormatter


K_VALUES = (5, 20, 100)
DOCUMENT_COUNTS = (1000, 10000, 100000)
QUERIES = (("common", "Common terms: all documents are candidates"),
           ("rare", "Rare terms: 1% of documents are candidates"))


def search_data(rows):
    """Validate all plotted series before writing any figures."""
    series = {}
    for k in K_VALUES:
        for query, _ in QUERIES:
            for method in ("heap", "full_sort"):
                selected = sorted((row for row in rows if row["phase"] == "search"
                                   and row["workload"] == "query_only"
                                   and int(row["k"]) == k and row["query"] == query
                                   and row["method"] == method),
                                  key=lambda row: int(row["documents"]))
                if tuple(int(row["documents"]) for row in selected) != DOCUMENT_COUNTS:
                    raise ValueError(f"Missing or duplicate search data: K={k}/{query}/{method}")
                for row in selected:
                    low, median, high = (float(row[key]) for key in
                                         ("min_ms_per_op", "median_ms_per_op", "max_ms_per_op"))
                    if (int(row["repetitions"]) != 5
                            or not all(math.isfinite(value) and value > 0
                                       for value in (low, median, high))
                            or not low <= median <= high):
                        raise ValueError(f"Invalid timing summary: K={k}/{query}/{method}")
                series[k, query, method] = selected
    return series


def plot_row(axes, series, k):
    for axis, (query, title) in zip(axes, QUERIES):
        for method, label, color, marker in (
                ("heap", "Heap", "#1565C0", "o"),
                ("full_sort", "FullSort", "#C25100", "s")):
            selected = series[k, query, method]
            sizes = [int(row["documents"]) for row in selected]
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
        axis.set_title(f"K = {k} · {title}", fontsize=10, pad=12)
        axis.grid(axis="y", which="major", alpha=0.2)
        axis.legend(frameon=False)


def save_figure(figure, output, stem, title, combined=False):
    figure.suptitle(title, fontsize=15, fontweight="bold")
    figure.text(0.5, 0.025,
                "Points: median of 5 process batch means. Shading: min–max. "
                "Synthetic corpus; WSL2; Release -O3.",
                ha="center", fontsize=8.5, color="#444444")
    figure.tight_layout(rect=(0, 0.05 if combined else 0.07,
                             1, 0.95 if combined else 0.93), w_pad=3, h_pad=3)
    output.mkdir(parents=True, exist_ok=True)
    for extension in ("png", "svg", "pdf"):
        path = output / f"{stem}.{extension}"
        figure.savefig(path, dpi=180, facecolor="white")
        if extension == "svg":
            # Keep generated SVGs clean under git diff --check.
            path.write_text("\n".join(line.rstrip() for line in
                                      path.read_text(encoding="utf-8").splitlines()) + "\n",
                            encoding="utf-8")
        print(path)
    plt.close(figure)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    with (args.results / "summary.csv").open(encoding="utf-8") as stream:
        series = search_data(list(csv.DictReader(stream)))
    plt.rcParams.update({"font.family": "DejaVu Sans", "font.size": 10,
                         "axes.spines.top": False, "axes.spines.right": False,
                         "svg.fonttype": "none"})
    for k in K_VALUES:
        figure, axes = plt.subplots(1, 2, figsize=(10, 4.7))
        plot_row(axes, series, k)
        save_figure(figure, args.output, f"search_k{k}",
                    f"Production BM25 search · K = {k}")

    # Share vertical scales within each query column for comparisons across K.
    figure, axes = plt.subplots(3, 2, figsize=(10, 11), sharey="col")
    for row_axes, k in zip(axes, K_VALUES):
        plot_row(row_axes, series, k)
    save_figure(figure, args.output, "search_all_k",
                "Production BM25 search · K = 5, 20, 100", combined=True)


if __name__ == "__main__":
    main()
