"""SIM-04 listening comparisons on shared batches and a separate handoff trace."""

import argparse
import csv
import sys
from collections import Counter

from .channel import Report, simulate
from .health import Probe
from .listening import Listener, Network, Route
from .uplink_demo import cases


def comparisons():
    """Vary receiver timing, keeping sending schedules and retry seeds fixed."""
    for case, reports, policy in cases():
        for mode, options in [
            ("always", {}),
            ("fixed", dict(period=40, width=20)),
            ("rotating", dict(period=40, width=20, offsets=(0, 10))),
            ("fixed_cold", dict(period=40, width=20, wake=2)),
            ("rotating_cold", dict(period=40, width=20, offsets=(0, 10), wake=2)),
        ]:
            radio = Listener(400, **options)
            rows = simulate(reports, policy, receiver=Network({"A": radio}))
            yield case, mode, radio, rows


def handoff_networks():
    """A loses eligibility at 10. Only B's receive schedule varies."""
    route = Route("leaf", 30, {
        1: [Probe("A", 1, -50), Probe("B", 1, -70)],
        8: [Probe("A", 2)], 10: [Probe("A", 3)],
    }, ttl=40)
    reports = [Report("leaf", t, t, 2) for t in range(6, 30, 4)]
    for mode, backup in [
        ("always", Listener(30)),
        ("fixed", Listener(30, period=10, width=5, wake=1)),
        ("rotating", Listener(30, period=10, width=5, offsets=(0, 5), wake=1)),
        ("too_short", Listener(30, period=10, width=2, wake=1)),
    ]:
        network = Network({"A": Listener(30), "B": backup}, [route])
        rows = simulate(reports, receiver=network)
        yield mode, network.listeners, rows, route.recoveries(rows)


def handoffs():
    for mode, listeners, rows, outages in handoff_networks():
        yield mode, listeners["B"], rows, outages


def replay(stream, *, trace=False):
    writer = csv.writer(stream, lineterminator="\n")
    if trace:
        writer.writerow("case mode node id attempt start end gateway collided miss reason".split())
    else:
        writer.writerow("case mode listen wake delivered dropped reached retries collision "
                        "sleep waking cutoff no_path changed loss first_end recovery".split())

    def emit(case, mode, radio, rows, outage=None):
        if trace:
            for r in rows:
                for i, a in enumerate(r.attempts, 1):
                    writer.writerow([case, mode, r.report.node, r.report.message_id, i,
                                     a.start, a.end, a.gateway, int(a.collided), a.miss, a.reason])
            return
        counts = Counter(a.reason for r in rows for a in r.attempts)
        reached = {r.report.node for r in rows if r.delivered}
        loss = first_end = recovery = None
        if outage:
            loss, first_end = outage
            recovery = first_end - loss if first_end is not None else "unrecovered"
        writer.writerow([case, mode, radio.listening, radio.waking, counts["delivered"],
                         len(rows) - counts["delivered"], len(reached), counts.total() - len(rows),
                         counts["collision"], counts["sleep"], counts["waking"], counts["cutoff"],
                         counts["no_path"], counts["changed"], loss, first_end, recovery])

    for case, mode, radio, rows in comparisons():
        emit(case, mode, radio, rows)
    for mode, radio, rows, (outage,) in handoffs():
        emit("handoff", mode, radio, rows, outage)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trace", action="store_true", help="print per-attempt CSV")
    replay(sys.stdout, trace=parser.parse_args().trace)
