"""Deterministic SIM-06 delay grid and failure traces."""

import argparse
import csv
import sys
from collections import defaultdict
from dataclasses import replace
from itertools import product

from .channel import Retry
from .health import Probe
from .listening import Listener, Route
from .transactions import Command, Delivery, exchange


def cases():
    """Yield independent scenarios. Every run starts with an empty ledger."""
    initial = {1: [Probe("A", 1, -50), Probe("B", 1, -70)]}
    stable = Route("node", 60, initial, ttl=80)
    switch = Route("node", 60, {**initial, 9: [Probe("A", 2)], 10: [Probe("A", 3)]},
                   ttl=80)
    retry = Retry(max_retries=1, delay=1)

    def run(cmd, *plans, route=stable, **options):
        return exchange(cmd, route, timeout=20, retry=retry, plans=plans, **options)

    cmd = Command("node", 0, "sample", 6, 60)
    drop_request = Delivery(requests=())
    drop_ack = Delivery(acks=())
    sleeping = Listener(60, period=27, width=1)
    for number, (down, up) in enumerate(product(range(10), repeat=2), 1):
        command = replace(cmd, number=number)
        delivery = Delivery((down,), (up,))
        yield "normal", number, run(command, delivery)
        yield "request_loss", number, run(command, drop_request, delivery)
        yield "ack_loss", number, run(command, drop_ack, delivery)
        duplicate = Delivery((down, down + 1), (up, up + 1))
        yield "duplicates", number, run(command, duplicate)
        yield "handoff", number, run(command, Delivery(acks=(20, 41)), delivery, route=switch)
        yield "sleep", number, run(command, Delivery(), delivery, node_listener=sleeping)

    yield "all_requests_lost", 0, run(cmd, drop_request, drop_request)
    yield "all_acks_lost", 0, run(cmd, drop_ack, drop_ack)
    yield "expired_in_flight", 0, run(replace(cmd, expires=7))
    yield "no_path", 0, run(cmd, route=Route(cmd.node, 60, {}))
    yield "expired_before_send", 0, run(cmd, start=cmd.expires)


def percentiles(values):
    """Nearest rank over confirmed transactions only, without interpolation."""
    ordered = sorted(values)
    if not ordered:
        return None, None, None
    return tuple(ordered[(p * len(ordered) - 1) // 100] for p in (50, 95, 99))


def summary(name, results):
    latencies = [r.latency for r in results if r.latency is not None]
    return [
        name, len(results), len(latencies),
        sum(r.status == "unknown" for r in results),
        sum(r.status == "not_sent" for r in results),
        sum(r.status == "expired" for r in results),
        sum(r.timeouts > 0 for r in results), sum(r.timeouts for r in results),
        sum(r.executions for r in results),
        sum(r.status == "unknown" and r.executions > 0 for r in results),
        sum(r.executions > 1 for r in results),
        *percentiles(latencies),
    ]


def replay(stream, *, trace=False):
    writer = csv.writer(stream, lineterminator="\n")
    if trace:
        writer.writerow("case number time attempt gateway action".split())
        for name, number, result in cases():
            for e in result.trace:
                writer.writerow([name, number, e.time, e.attempt, e.gateway, e.action])
        return

    writer.writerow("case samples confirmed unknown not_sent expired timed_out_transactions "
                    "timeout_rounds executions unknown_executed repeated p50 p95 p99".split())
    groups = defaultdict(list)
    for name, _, result in cases():
        groups[name].append(result)
    writer.writerow(summary("normal", groups.pop("normal")))
    writer.writerow(summary("fault_total", [r for group in groups.values() for r in group]))
    for name, group in groups.items():
        writer.writerow(summary(name, group))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trace", action="store_true", help="show every logical event")
    replay(sys.stdout, trace=parser.parse_args().trace)
