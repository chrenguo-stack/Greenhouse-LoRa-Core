"""Reproducible CSV outputs for the SIM-09 matrix or selected longer runs."""

import argparse
import csv
from pathlib import Path

from .capacity import Case, matrix, run


def write(path, rows):
    with path.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def rank(row):
    return row["delivered"] / row["generated"], -(row["p99_ms"] or 0)


def replay(output, cases, days=1, save_trace=True):
    output.mkdir(exist_ok=True, parents=True)
    results = [(case, run(case, days)) for case in cases]
    for name in ("summary", "nodes", "outages"):
        rows = [r.summary for _, r in results] if name == "summary" else [
            row for _, r in results for row in getattr(r, name)]
        write(output / (name + ".csv"), rows)
    if save_trace:
        case, worst = min(results, key=lambda pair: rank(pair[1].summary))
        node = min(worst.nodes, key=rank)["node"]
        repeat = run(case, days, node)
        if repeat.summary != worst.summary or repeat.nodes != worst.nodes:
            raise ValueError("worst case changed on replay")
        write(output / "worst_trace.csv", repeat.trace)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--extended-seed", type=int, choices=(7, 23, 61))
    args = parser.parse_args()
    if args.extended_seed is None:
        replay(args.output, matrix())
    else:
        cases = [Case(19, 1, args.extended_seed, "sync"), Case(18, 2, args.extended_seed, "stagger")]
        for days in (7, 30):
            replay(args.output / f"{days}d", cases, days, save_trace=False)
