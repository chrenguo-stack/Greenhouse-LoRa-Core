import csv
import tempfile
import unittest
from collections import Counter
from pathlib import Path

from simulator.capacity import (DAY, SECOND, Case, audit_command, audit_paths,
                                matrix, routes, run, workload)
from simulator.capacity_demo import replay
from simulator.transactions import Ledger


class CapacityTests(unittest.TestCase):
    def test_matrix(self):
        scenarios = list(matrix())
        self.assertEqual(len(set(scenarios)), 30)
        self.assertEqual(sum(c.nodes * 1440 for c in scenarios), 457920)
        self.assertEqual({(c.nodes, c.gateways) for c in scenarios},
                         {(1, 1), (5, 1), (10, 1), (19, 1), (18, 2)})
        self.assertEqual(len({c.seed for c in scenarios}), 3)

    def test_gate_expiry_and_peak(self):
        batch = workload(Case(1, 1, 7, "sync"), 0)
        self.assertEqual(len(batch.reports), 1439)
        self.assertEqual(batch.drops["n00"], {720: "timeout"})
        self.assertEqual(batch.peak["n00"], 2)
        release = (12 * 3600 + 2 + 125) * SECOND
        self.assertEqual([r.ready for r in batch.reports if r.message_id in (721, 722)],
                         [release, release + 1])

    def test_single_outage_and_dual_failback(self):
        for count in (1, 2):
            case = Case(1 if count == 1 else 18, count, 7, "sync")
            route = routes(case, 2)[0]
            audit_paths(route)
            for day in range(2):
                outage = day * DAY + 8 * 3600 * SECOND
                self.assertEqual(route.lookup(outage, outage + 1)[0], "A")
                after = outage + 30 * SECOND
                self.assertEqual(route.lookup(after, after + 1)[0], None if count == 1 else "B")
                restored = outage + 600 * SECOND
                self.assertEqual(route.lookup(restored, restored + 1)[0], "A" if count == 1 else "B")
                if count == 2:
                    later = day * DAY + (16 * 3600 + 30) * SECOND
                    self.assertEqual(route.lookup(later, later + 1)[0], "A")

    def test_duplicate_and_overlap_guards(self):
        class BrokenLedger(Ledger):
            def accept(self, cmd, now):
                return "execute", None

        with self.assertRaisesRegex(ValueError, "execution history"):
            audit_command("n00", 0, 2, ledger=BrokenLedger())
        self.assertEqual(audit_command("n00", 0, 1), 1)
        route = routes(Case(1, 1, 7, "sync"), 1)[0]
        route.times.insert(2, route.times[1])
        route.gateways.insert(2, "B")
        with self.assertRaises(ValueError):
            audit_paths(route)

    def test_single_node_conservation(self):
        case = Case(1, 1, 7, "sync")
        first = run(case)
        self.assertEqual(first, run(case))
        row = first.nodes[0]
        self.assertEqual(row["generated"], 1440)
        self.assertEqual(row["delivered"] + row["dropped"], 1440)
        self.assertEqual(row["timeout"], 1)
        self.assertEqual(row["collision"], 0)
        self.assertEqual(row["no_path"], 27)
        self.assertEqual(row["offline"], 3)
        self.assertEqual(row["queue_peak"], 2)
        self.assertGreater(row["wh"], 0)
        self.assertEqual(len(first.outages), 1)
        self.assertEqual(first.outages[0]["no_path_s"], 570)

    def test_stagger_and_seed(self):
        a = run(Case(5, 1, 7, "sync"))
        b = run(Case(5, 1, 7, "stagger"))
        c = run(Case(5, 1, 23, "sync"))
        self.assertGreater(a.summary["collision"], b.summary["collision"])
        self.assertGreater(a.summary["retries"], b.summary["retries"])
        self.assertNotEqual(a.summary["retries"], c.summary["retries"])

    def test_day_two_does_not_reuse_ids(self):
        case = Case(1, 1, 7, "sync")
        batch = workload(case, 1)
        self.assertEqual(batch.reports[0].message_id, 1440)
        two = run(case, days=2)
        self.assertEqual(two.summary["generated"], 2880)
        self.assertEqual(len(two.outages), 2)
        self.assertEqual(two.summary["timeout"], 2)

    def test_failure_intervals_are_distinct_from_first_delivery(self):
        result = run(Case(18, 2, 61, "stagger"))
        self.assertEqual(len(result.outages), 36)
        for fault in result.outages:
            self.assertEqual(fault["no_path_s"], 0)
            self.assertNotEqual(fault["selected_after_30s"], fault["gateway"])
            self.assertGreater(fault["recovery_s"], 30)
        self.assertEqual(result.summary["executions"], 18)
        self.assertEqual(result.summary["radio_peak"], 2)

    def test_trace_includes_local_timeout_and_original_wait(self):
        result = run(Case(1, 1, 7, "sync"), trace_node="n00")
        timeout, delayed = result.trace[720:722]
        self.assertEqual(timeout["final"], "timeout")
        self.assertIsNone(timeout["handoff_tick"])
        self.assertEqual(timeout["attempts"], "")
        self.assertEqual(delayed["handoff_tick"] - delayed["ready_tick"], 65 * SECOND)

    def test_invalid_inputs(self):
        case = Case(1, 1, 7, "sync")
        for days in (0, 31, 1.5):
            with self.assertRaises(ValueError):
                run(case, days)
        with self.assertRaises(ValueError):
            run(case, trace_node="absent")
        with self.assertRaises(ValueError):
            Case(19, 1, 7, "unknown")

    def test_baseline_csv_replay(self):
        reference = Path(__file__).resolve().parents[1] / "docs" / "sim09"
        with tempfile.TemporaryDirectory() as folder:
            replay(Path(folder), matrix())
            for name in ("summary", "nodes", "outages", "worst_trace"):
                path = reference / (name + ".csv")
                self.assertEqual((Path(folder) / path.name).read_bytes(), path.read_bytes(), name)

    def test_extended_accounts(self):
        root = Path(__file__).resolve().parents[1] / "docs" / "sim09"
        for days in (7, 30):
            directory = root / f"{days}d"
            with (directory / "summary.csv").open(encoding="utf-8") as stream:
                summary = list(csv.DictReader(stream))
            self.assertEqual(len(summary), 2)
            with (directory / "nodes.csv").open(encoding="utf-8") as stream:
                nodes = list(csv.DictReader(stream))
            with (directory / "outages.csv").open(encoding="utf-8") as stream:
                faults = Counter((r["mode"], r["node"]) for r in csv.DictReader(stream))
            for row in summary:
                group = [n for n in nodes if n["mode"] == row["mode"]]
                self.assertEqual(len(group), int(row["nodes"]))
                for node in group:
                    self.assertEqual(int(node["delivered"]) + int(node["dropped"]), days * 1440)
                    self.assertEqual(int(node["executions"]), days)
                    self.assertEqual(faults[node["mode"], node["node"]], days * int(row["gateways"]))
                for key in ("generated", "delivered", "dropped", "retries", "collision", "timeout"):
                    self.assertEqual(sum(int(n[key]) for n in group), int(row[key]))
