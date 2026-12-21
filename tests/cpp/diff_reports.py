"""Compare every radio disposition, attempt and per-node peak in the 48 h matrix."""
import csv
from dataclasses import replace
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root))
from simulator.buffering import Limits, replay
from simulator.buffering_demo import midnight, summary, _network
from simulator.capacity import Case, DAY, MINUTE, workload
from simulator.channel import Report, Retry


def compare(names, until, limits, retry, changes, reports, result):
    index = {name: i for i, name in enumerate(names)}
    params = (len(names), until, limits.capacity, limits.wait, limits.slot,
              retry.seed, retry.max_retries, retry.delay, retry.jitter, len(changes))
    lines = [" ".join(map(str, params)), " ".join(names)]
    lines.extend(f"{t} {int(up)}" for t, up in changes)
    for r in reports:
        lines.append(f"{r.ready} {index[r.node]} {r.message_id} {r.uart} {r.airtime}")
    output = subprocess.check_output([sys.argv[1]], text=True, input="\n".join(lines))
    actual = {}
    for line in output.splitlines():
        first, second, rest = line.split(" ", 2)
        key = first, second
        if key in actual:
            raise AssertionError(("duplicate", params, key))
        actual[key] = rest
    for row in result.rows:
        r = row.report
        key = str(index[r.node]), str(r.message_id)
        got = actual.pop(key, None)
        attempts = [f"{a.start}:{a.end}:{int(a.collided)}" for a in row.attempts]
        want = " ".join([row.final, str(row.tick), str(int(row.saved)),
                         str(int(row.in_service)), str(len(attempts)), *attempts])
        if want != got:
            raise AssertionError(("first message mismatch", params, changes, r, want, got))
    for name, peak in result.peaks.items():
        got = actual.pop(("peak", str(index[name])), None)
        if got != str(peak) or peak > limits.capacity:
            raise AssertionError(("peak", params, name, peak, got))
    if actual or len(result.rows) != len(reports):
        raise AssertionError(("unaccounted", params, len(actual)))


def matrix():
    case = Case(19, 1, 7, "stagger")
    reports = [replace(r, ready=r.ready + day * DAY)
               for day in range(2) for r in workload(case, day).reports]
    changes = [(1, True), (DAY - 5 * MINUTE, False), (DAY + 5 * MINUTE, True)]
    with (root / "docs/SIM_11_results.csv").open() as stream:
        archive = [row for row in csv.DictReader(stream) if row["case"] == "midnight"]
    if len(archive) != 9:
        raise AssertionError("incomplete archive")
    for args, archived in zip(midnight(), archive, strict=True):
        _, limits, retry, _, result = args
        if {k: str(v) for k, v in summary(*args).items()} != archived:
            raise AssertionError(("archive drift", archived))
        compare(case.names(), 2 * DAY, limits, retry, changes, reports, result)
        print(retry.seed, limits, len(result.rows), "reports", len(result.peaks), "peaks",
              sum(len(row.attempts) for row in result.rows), "attempts", flush=True)


def interruption():
    changes = [(1, True)]
    reports = [Report("n", 0, 1, 4)]
    limits = Limits(1, 10)
    for until, schedule, retry in (
        (4, changes, Retry()),
        (12, changes + [(3, False)], Retry()),
        (30, changes + [(3, False), (4, True)], Retry(1, 4)),
    ):
        network = _network(["n"], until, schedule)
        result = replay(reports, until, limits, retry, network=network)
        compare(["n"], until, limits, retry, schedule, reports, result)


if sys.argv[2] == "matrix":
    matrix()
else:
    interruption()
