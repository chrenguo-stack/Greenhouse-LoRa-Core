import unittest
from dataclasses import replace
from itertools import product

from simulator.channel import Retry
from simulator.health import Probe
from simulator.listening import Listener, Route
from simulator.transactions import Command, Delivery, Ledger, exchange


def path(switch=False):
    probes = {1: [Probe("A", 1, -50), Probe("B", 1, -70)]}
    if switch:
        probes.update({9: [Probe("A", 2)], 10: [Probe("A", 3)]})
    return Route("leaf", 40, probes, ttl=40)


class TransactionTests(unittest.TestCase):
    def setUp(self):
        self.command = Command("leaf", 7, "sample", 6, 26)
        self.route = path()

    def run_case(self, *plans, **kwargs):
        return exchange(self.command, self.route, plans=plans, **kwargs)

    def test_receipt_identifies_execution(self):
        result = self.run_case()
        self.assertEqual((result.status, result.end, result.executions), ("confirmed", 8, 1))
        self.assertEqual(result.receipt.command, self.command)
        self.assertEqual(result.receipt.executed_at, 7)

    def test_request_loss_vs_ack_loss(self):
        lost = self.run_case(Delivery(requests=()))
        unconfirmed = self.run_case(Delivery(acks=()))
        for r in (lost, unconfirmed):
            self.assertEqual((r.status, r.timeouts, r.receipt), ("unknown", 1, None))
        self.assertEqual((lost.executions, unconfirmed.executions), (0, 1))

    def test_lost_ack_retry_uses_original_result(self):
        result = self.run_case(Delivery(acks=()), retry=Retry(max_retries=1, delay=1))
        self.assertEqual((result.end, result.receipt.executed_at), (15, 7))
        self.assertEqual((result.executions, result.timeouts), (1, 1))
        self.assertIn("cached", [e.action for e in result.trace])

    def test_duplicates_do_not_execute_or_complete_twice(self):
        result = self.run_case(Delivery(requests=(0, 0, 5), acks=(0, 1)))
        events = [e.action for e in result.trace]
        self.assertEqual((result.executions, events.count("confirmed")), (1, 1))
        self.assertEqual(events.count("cached"), 2)
        self.assertEqual(events.count("late_ack"), 5)

    def test_deadline_inclusive_but_expiry_exclusive(self):
        ack = Delivery(acks=(4,))
        result = self.run_case(ack, retry=Retry(max_retries=1))
        self.assertEqual((result.status, result.end, result.timeouts), ("confirmed", 12, 0))
        self.command = replace(self.command, expires=12)
        expired = self.run_case(ack, retry=Retry(max_retries=1))
        self.assertEqual((expired.status, expired.executions, expired.end), ("unknown", 1, 12))
        self.assertIsNone(expired.receipt)

    def test_expired_before_send_and_before_execution(self):
        result = self.run_case(start=26)
        self.assertEqual((result.status, result.executions), ("expired", 0))
        self.command = replace(self.command, expires=7)
        result = self.run_case()
        self.assertEqual((result.status, result.executions), ("unknown", 0))
        self.assertIn("expired_request", [e.action for e in result.trace])

    def test_retry_must_not_extend_lifetime(self):
        self.command = replace(self.command, expires=13)
        result = self.run_case(Delivery(requests=()), retry=Retry(max_retries=1, delay=1))
        self.assertEqual((result.executions, result.end, result.sent), (0, 13, 1))

    def test_timeout_does_not_cancel_in_flight_request(self):
        result = self.run_case(Delivery(requests=(9,)))
        self.assertEqual((result.status, result.end, result.executions), ("unknown", 12, 1))
        self.assertIsNone(result.receipt)
        self.assertEqual(result.trace[-1].action, "late_ack")

    def test_old_ack_during_new_attempt_and_after_success(self):
        self.route = path(True)
        result = self.run_case(Delivery(acks=(6, 11)), retry=Retry(max_retries=1, delay=1))
        self.assertEqual((result.end, result.executions, result.timeouts), (15, 1, 1))
        self.assertEqual([(e.time, e.gateway) for e in result.trace if e.action == "late_ack"],
                         [(14, "A"), (19, "A")])
        self.assertEqual(result.trace[-1].time, 19)
        self.assertEqual(result.receipt.executed_at, 7)

    def test_switch_during_response_and_request(self):
        self.route = path(True)
        stale = self.run_case(Delivery(acks=(2,)))
        self.assertEqual((stale.status, stale.executions), ("unknown", 1))
        self.assertIn("stale_ack", [e.action for e in stale.trace])
        delayed = self.run_case(Delivery(requests=(3,)))
        self.assertEqual((delayed.status, delayed.executions), ("unknown", 0))

    def test_no_path_is_known_unsent(self):
        self.route = Route("leaf", 40, {})
        r = self.run_case(retry=Retry(max_retries=1))
        self.assertEqual((r.status, r.executions, r.sent), ("not_sent", 0, 0))

    def test_receive_window_on_each_leg(self):
        sleepy = Listener(40, width=6)
        a = self.run_case(node_listener=sleepy)
        b = self.run_case(gateways={"A": sleepy})
        self.assertEqual((a.executions, b.executions), (0, 1))
        self.assertEqual((a.status, b.status), ("unknown", "unknown"))

    def test_identity_across_calls_and_conflicting_content(self):
        ledger = Ledger()
        first = self.run_case(ledger=ledger)
        again = self.run_case(ledger=ledger, start=10)
        self.assertEqual((again.executions, again.receipt), (0, first.receipt))
        for edited in [replace(self.command, payload="other"), replace(self.command, expires=30)]:
            result = exchange(edited, self.route, start=14, ledger=ledger)
            self.assertEqual((result.status, result.executions), ("unknown", 0))
            self.assertIn("conflict", [e.action for e in result.trace])
        other = replace(self.command, node="other")
        route = Route("other", 40, {1: [Probe("B", 1, -50)]}, ttl=40)
        self.assertEqual(exchange(other, route, ledger=ledger).executions, 1)

    def test_bad_inputs(self):
        for changes in [dict(node=""), dict(number=True), dict(payload=""), dict(expires=6)]:
            with self.assertRaises(ValueError):
                replace(self.command, **changes)
        for opts in [dict(start=5), dict(timeout=0), dict(timeout=True), dict(start=-1)]:
            with self.assertRaises(ValueError):
                self.run_case(**opts)
        with self.assertRaises(ValueError):
            Delivery(requests=(-1,))
        with self.assertRaises(ValueError):
            exchange(replace(self.command, node="other"), self.route)

    def test_combinations_of_lost_delayed_and_duplicated_legs(self):
        choices = [(), (0,), (8,), (0, 0), (0, 6, 22)]
        for req, ack, req2, ack2 in product(choices, repeat=4):
            result = self.run_case(Delivery(req, ack), Delivery(req2, ack2),
                                   retry=Retry(max_retries=1))
            self.assertLessEqual(result.executions, 1)
            self.assertLessEqual(result.sent, 2)
            if result.status == "confirmed":
                self.assertEqual(result.executions, 1)
                self.assertLess(result.end, self.command.expires)
            for event in result.trace:
                if event.action == "execute":
                    self.assertLess(event.time, self.command.expires)

    def test_switch_back_does_not_revalidate_old_ack(self):
        self.route = Route("leaf", 40, {
            1: [Probe("A", 1, -50), Probe("B", 1, -70)],
            9: [Probe("A", 2)], 10: [Probe("A", 3)],
            11: [Probe("B", 2), Probe("A", 4, -50)], 12: [Probe("B", 3)],
        }, ttl=40)
        self.assertEqual(self.route.lookup(12, 13), ("A", None))
        r = self.run_case(Delivery(acks=(4,)))
        self.assertEqual((r.status, r.executions), ("unknown", 1))
        self.assertIn("stale_ack", [e.action for e in r.trace])

    def test_latency_includes_backoff_but_not_time_before_start(self):
        result = self.run_case(Delivery(requests=()), start=8, retry=Retry(max_retries=1, delay=2))
        self.assertEqual((result.end, result.latency), (18, 10))

    def test_reconcile_unknown_before_expiry_without_reexecution(self):
        ledger = Ledger()
        first = self.run_case(Delivery(acks=()), ledger=ledger)
        self.assertIsNone(first.latency)
        followup = self.run_case(start=first.end + 1, ledger=ledger)
        self.assertEqual((followup.status, followup.executions), ("confirmed", 0))
        self.assertEqual(followup.receipt.executed_at, 7)
        with self.assertRaises(ValueError):
            ledger.accept(self.command, 6)


class ExperimentTests(unittest.TestCase):
    def test_nearest_rank_and_empty_samples(self):
        from simulator.transaction_demo import percentiles
        self.assertEqual(percentiles([]), (None, None, None))
        self.assertEqual(percentiles([4, 2]), (2, 4, 4))
        self.assertEqual(percentiles(range(100, 0, -1)), (50, 95, 99))

    def test_published_summary_and_replay(self):
        from csv import DictReader
        from io import StringIO
        from pathlib import Path
        from simulator.transaction_demo import replay

        stream = StringIO()
        replay(stream)
        expected = Path(__file__).resolve().parents[1] / "docs/SIM_06_results.csv"
        self.assertEqual(stream.getvalue(), expected.read_text(encoding="utf-8"))
        stream.seek(0)
        rows = list(DictReader(stream))
        for row in rows:
            self.assertEqual(row["repeated"], "0")
            self.assertEqual(int(row["samples"]), sum(int(row[k]) for k in
                             ("confirmed", "unknown", "not_sent", "expired")))
        for field in ("samples", "confirmed", "unknown", "not_sent", "expired",
                      "timed_out_transactions", "timeout_rounds", "executions", "unknown_executed"):
            self.assertEqual(int(rows[1][field]), sum(int(r[field]) for r in rows[2:]))
        self.assertEqual([r["p99"] for r in rows[:2]], ["19", "40"])
        self.assertEqual(rows[1]["unknown_executed"], "1")

    def test_each_handoff_ignores_both_old_copies(self):
        from simulator.transaction_demo import cases
        batch = list(cases())
        self.assertEqual(len(batch), 605)
        self.assertEqual(batch, list(cases()))
        handoffs = [r for name, _, r in batch if name == "handoff"]
        self.assertEqual(len(handoffs), 100)
        for result in handoffs:
            self.assertEqual(result.executions, 1)
            self.assertEqual([e.gateway for e in result.trace if e.action == "confirmed"], ["B"])
            self.assertEqual([e.time for e in result.trace if e.action == "late_ack"], [28, 49])
