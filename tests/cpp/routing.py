"""Drive the host router and compare every emitted transition with Monitor."""
import csv
from pathlib import Path
import random
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root))
from simulator.health import Monitor, Probe


def run(mode, data=""):
    return subprocess.run([sys.argv[1], mode], input=data, text=True, check=True,
                          stdout=subprocess.PIPE).stdout.splitlines()


cases = []
expected = []


def compare(node, events, window=5, ttl=12, failures=2, tolerance=3):
    model = Monitor(node, window=window, ttl=ttl, failures=failures, tolerance_db=tolerance)
    cases.append(f"{node} {window} {ttl} {failures} {tolerance} {len(events)}")
    active = None
    version = 0
    for tick, probes in events:
        cases.append(f"{tick} {len(probes)}")
        for p in probes:
            signal = "x" if p.signal is None else p.signal
            cases.append(f"{p.gateway} {p.round_id} {signal}")
        for row in model.step(tick, *probes):
            version += row.active != active
            active = row.active
            expected.append(" ".join(map(str, (node, row.time, 1, version, active or "-",
                                               row.reason, *row.eligible))))


a, b = Probe("A", 1, -50), Probe("B", 1, -75)
compare("n", [(0, [a, b]), (5, []), (6, [Probe("A", 2)]), (7, [Probe("A", 3)]),
              (8, [Probe("A", 4, -30)]), (9, [Probe("B", 2)]), (10, [Probe("B", 3)])])
compare("n", [(0, [b]), (5, [a]), (12, [Probe("B", 2, -80)]), (24, []), (25, [b])])
compare("n", [(0, [a]), (4, [b]), (20, [Probe("A", 2, -50)])])
compare("n", [(0, [a]), (5, [Probe("A", 2, -50)])], ttl=5)
compare("n", [(0, [a]), (5, []), (14, [Probe("A", 2, -50)])])
batch = [Probe("A", 1), Probe("A", 1, -90), a, b, Probe("A", 2)]
for order in (batch, batch[::-1]):
    compare("duplicates", [(0, order), (5, []), (6, [Probe("A", 2)]),
                           (7, [Probe("A", 3)]), (8, [a])])
for i in range(24):
    band = [Probe("甲", 0, -50), Probe("乙", 0, -53), Probe("丙", 0, -54)]
    for order in (band, band[::-1]):
        compare(f"节点{i}", [(0, order), (5, [])])

rng = random.Random(61)
for i in range(20):
    events = []
    tick = 0
    for r in range(100):
        tick += rng.randrange(1, 8)
        batch = [Probe(rng.choice("ABC"), max(0, r - rng.randrange(4)),
                       rng.choice([None, None, -51, -50, -54, -70, 0]))
                 for _ in range(rng.randrange(7))]
        events.append((tick, batch))
    compare(f"leaf{i}", events, 1 + i % 6, 2 + i % 15, 1 + i % 3, i % 5)

actual = run("trace", "\n".join(cases))
for i, (got, want) in enumerate(zip(actual, expected, strict=True)):
    if got != want:
        raise AssertionError((i, got, want))
print(len(actual), "matching snapshots")

with (root / "docs/SIM_13_trace.csv").open() as stream:
    rows = list(csv.DictReader(stream))
for row, line in zip(rows, run("authority"), strict=True):
    status = row["result"]
    want = " ".join([row["tick"], row["boot"], row["version"], row["active"] or "-",
                     row["source"], row["seen_boot"], row["seen_version"],
                     "allow" if status in ("execute", "cached") else status])
    if line != want:
        raise AssertionError((line, want))
print(len(rows), "matching path decisions")
