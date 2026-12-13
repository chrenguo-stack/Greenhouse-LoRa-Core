"""SIM-10 boundary witnesses. Reproduction does not imply bench readiness."""

import unittest

from simulator.capacity import audit_paths
from simulator.channel import Report, Retry, simulate
from simulator.health import Probe
from simulator.listening import Listener, Network, Route
from simulator.transactions import Command, Delivery, Ledger, exchange


class ReviewBoundaries(unittest.TestCase):
    def test_ready_backlog_under_excess_load(self):
        # Count only ready reports still in service or waiting, not future input.
        for horizon in (60, 600):
            for period, pending in ((1, horizon * 5 // 6), (6, 0)):
                with self.subTest(horizon=horizon, period=period):
                    rows = simulate(Report("n", t, t, airtime=4, uart=2)
                                    for t in range(0, horizon, period))
                    self.assertEqual(len(rows), horizon // period)
                    self.assertTrue(all(r.delivered for r in rows))
                    backlog = sum(r.report.ready < horizon < r.attempts[-1].end for r in rows)
                    self.assertEqual(backlog, pending)

    def test_exhausted_report_is_not_replayed_on_recovery(self):
        route = Route("n", 30, {10: [Probe("A", 1, -50)]})
        net = Network({"A": Listener(30)}, [route])
        rows = simulate([Report("n", 1, 0, 1), Report("n", 2, 10, 1)],
                        Retry(max_retries=2), receiver=net)
        self.assertEqual([(a.end, a.reason) for a in rows[0].attempts],
                         [(1, "no_path"), (2, "no_path"), (3, "no_path")])
        self.assertEqual([r.report.message_id for r in rows if r.delivered], [2])

    def test_unknown_after_ack_loss_requires_retained_ledger(self):
        route = Route("n", 40, {0: [Probe("A", 1, -50)]}, ttl=40)
        cmd = Command("n", 1, "sample", 6, 30)
        for retained in (True, False):
            with self.subTest(retained=retained):
                ledger = Ledger()
                first = exchange(cmd, route, ledger=ledger, plans=(Delivery(acks=()),))
                self.assertEqual((first.status, first.executions), ("unknown", 1))
                retry = exchange(cmd, route, start=first.end + 1,
                                 ledger=ledger if retained else Ledger())
                self.assertEqual(retry.status, "confirmed")
                self.assertEqual(first.executions + retry.executions, 1 if retained else 2)
                self.assertEqual(retry.receipt.executed_at, 7 if retained else 14)

    def test_single_route_check_does_not_establish_distributed_agreement(self):
        views = [Route("n", 20, {0: [Probe(g, 1, -50)]}) for g in ("A", "B")]
        listeners = {g: Listener(20) for g in ("A", "B")}
        with self.assertRaisesRegex(ValueError, "duplicate"):
            Network(listeners, views)
        report = Report("n", 1, 6, 1)
        paths = []
        for route in views:
            audit_paths(route)
            isolated = Network(listeners, [route])
            paths.append(isolated(report, 6, 7))
        self.assertEqual(paths, [("A", None), ("B", None)])
