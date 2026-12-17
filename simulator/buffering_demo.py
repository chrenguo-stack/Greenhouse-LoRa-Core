"""SIM-11 reproducible queue, midnight outage and recovery comparisons."""

import argparse
import csv
import sys
from dataclasses import replace

from .buffering import Limits, replay
from .capacity import Case, DAY, MINUTE, SECOND, workload
from .channel import Report, Retry
from .health import Probe
from .listening import Listener, Network, Route


def _network(nodes, until, changes):
    probes = {tick: [Probe("A", tick, -50 if up else None)] for tick, up in changes}
    routes = [Route(n, until, probes, window=1, failures=1, ttl=until + 1) for n in nodes]
    return Network({"A": Listener(until)}, routes)


def examples():
    for n in (60, 600):
        reports = [Report("n", i, i, 4, 2) for i in range(n)]
        for end in (n, n + 24):
            yield f"load_{n}_{end}", Limits(4, 60), Retry(), 0, replay(reports, end, Limits(4, 60))

    for name, ticks, limits, changes in (
        ("short", (0, 10), Limits(2, 20), [(10, True)]),
        ("expired", (0, 10), Limits(2, 10), [(10, True)]),
        ("overflow", (0, 1, 2, 10), Limits(2, 30), [(10, True)]),
        ("flap", (0, 1, 2), Limits(3, 19, 5), [(5, True), (7, False), (20, True)]),
    ):
        reports = [Report("n", i, t, 1) for i, t in enumerate(ticks)]
        net = _network(["n"], 40, changes)
        yield name, limits, Retry(), 0, replay(reports, 40, limits, network=net)


def midnight():
    case = Case(19, 1, 7, "stagger")
    reports, local = [], 0
    for day in range(2):
        batch = workload(case, day)
        local += sum(len(drops) for drops in batch.drops.values())
        reports.extend(replace(r, ready=r.ready + day * DAY) for r in batch.reports)
    net = _network(case.names(), 2 * DAY, [(0, True), (DAY - 5 * MINUTE, False),
                                           (DAY + 5 * MINUTE, True)])
    for seed in (7, 23, 61):
        retry = Retry(2, 4, 127, seed)
        for capacity, slot in ((16, 0), (16, SECOND), (4, SECOND)):
            limits = Limits(capacity, 30 * MINUTE, slot)
            result = replay(reports, 2 * DAY, limits, retry, network=net)
            yield "midnight", limits, retry, local, result


def summary(name, limits, retry, local, result):
    rows = result.rows
    counts = {s: result.count(s) for s in
              ("delivered", "full", "replaced", "timeout", "radio_failed", "pending")}
    if sum(counts.values()) != len(rows):
        raise ValueError("unclassified outcome")
    saved = [r for r in rows if r.saved]
    delivered = [r for r in saved if r.final == "delivered"]
    last = max((r.tick for r in delivered), default=None)
    recovery = DAY + 5 * MINUTE
    return dict(case=name, seed=retry.seed, capacity=limits.capacity, wait=limits.wait,
                slot=limits.slot, generated=len(rows) + local, local_drop=local,
                admitted_or_refused=len(rows), **counts, peak=max(result.peaks.values()),
                saved=len(saved), saved_delivered=len(delivered),
                live_delivered=counts["delivered"] - len(delivered),
                collisions=sum(a.collided for r in rows for a in r.attempts),
                retries=sum(max(0, len(r.attempts) - 1) for r in rows),
                last_saved_s=(last - recovery) / SECOND if name == "midnight" and last else None)


def write(stream, trace=False):
    if trace:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow("case node id ready saved status tick attempts".split())
        for name, _, _, _, result in examples():
            if not name.startswith("load"):
                for r in result.rows:
                    writer.writerow([name, r.report.node, r.report.message_id, r.report.ready,
                                     int(r.saved), r.final, r.tick, len(r.attempts)])
        return
    writer = None
    for cases in (examples(), midnight()):
        for case in cases:
            row = summary(*case)
            if writer is None:
                writer = csv.DictWriter(stream, list(row), lineterminator="\n")
                writer.writeheader()
            writer.writerow(row)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trace", action="store_true")
    write(sys.stdout, parser.parse_args().trace)
