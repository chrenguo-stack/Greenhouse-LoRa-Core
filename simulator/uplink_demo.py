"""Replay the SIM-03 workload and emit CSV summary or per-attempt trace."""

import argparse
import csv
import sys

from .channel import Report, Retry, simulate


def cases():
    """Shared batches and policies for SIM-03 and listening comparisons."""
    def workload(offset):
        return [Report(f"leaf-{i}", j, 40 * j + offset * i, 4, uart=1)
                for i in range(6) for j in range(5)]

    reports = workload(0)
    return [
        ("once", reports, Retry()),
        ("fixed", reports, Retry(max_retries=2, delay=1)),
        ("spread", reports, Retry(max_retries=2, delay=1, jitter=31, seed=2)),
        ("staggered", workload(5), Retry()),
    ]


def replay(stream, *, trace=False):
    writer = csv.writer(stream, lineterminator="\n")
    if trace:
        writer.writerow("case node id attempt queue backoff uart start end collided".split())
    else:
        writer.writerow("case delivered dropped delivery_pct collisions retries mean_latency".split())

    for name, batch, policy in cases():
        rows = simulate(batch, policy)
        if trace:
            for row in rows:
                r = row.report
                for index, a in enumerate(row.attempts, 1):
                    writer.writerow([name, r.node, r.message_id, index,
                                     row.queued if index == 1 else 0, a.backoff,
                                     r.uart, a.start, a.end, int(a.collided)])
            continue
        total = len(rows)
        delivered = sum(row.delivered for row in rows)
        collisions = sum(a.collided for row in rows for a in row.attempts)
        retries = sum(len(row.attempts) - 1 for row in rows)
        latency = sum(row.latency for row in rows) / total
        writer.writerow([name, delivered, total - delivered, f"{100 * delivered / total:.2f}",
                         collisions, retries, f"{latency:.2f}"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trace", action="store_true", help="print all attempts")
    replay(sys.stdout, trace=parser.parse_args().trace)
