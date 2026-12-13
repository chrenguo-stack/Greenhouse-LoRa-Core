import unittest
from itertools import product

from simulator.channel import Report, Retry, simulate


class ChannelTests(unittest.TestCase):
    def setUp(self):
        self.pair = [Report(node, 1, 0, 4) for node in "AB"]

    def test_empty_and_single(self):
        self.assertEqual(simulate([]), [])
        result, = simulate([Report("A", 1, 7, 4, uart=2)], Retry(max_retries=3))
        self.assertTrue(result.delivered)
        self.assertEqual(result.latency, 6)
        attempt, = result.attempts
        self.assertEqual((attempt.start, attempt.end), (9, 13))

    def test_half_open_intervals(self):
        for t, success in [(3, False), (4, True), (5, True)]:
            with self.subTest(t=t):
                rows = simulate([self.pair[0], Report("B", 1, t, 4)])
                self.assertEqual([r.delivered for r in rows], [success] * 2)

    def test_uart_overlap_alone_is_harmless(self):
        rows = simulate([Report("A", 1, 0, 4, uart=2), Report("B", 1, 0, 4, uart=6)])
        self.assertTrue(all(r.delivered for r in rows))

    def test_exhaustive_three_frame_overlap_against_pairwise_oracle(self):
        # Includes containment, simultaneous ends, and A-B-C chains.
        for starts in product(range(6), repeat=3):
            reports = [Report(n, 1, t, d) for n, t, d in zip("ABC", starts, (1, 3, 2))]
            for row in simulate(reports):
                a = row.report
                overlap = any(a != b and a.ready < b.ready + b.airtime
                              and b.ready < a.ready + a.airtime for b in reports)
                self.assertEqual(row.delivered, not overlap, reports)

    def test_default_no_feedback(self):
        for row in simulate(self.pair):
            self.assertFalse(row.delivered)
            self.assertEqual(len(row.attempts), 1)

    def test_lockstep_retry_exhaustion(self):
        for row in simulate(self.pair, Retry(max_retries=2, delay=1)):
            self.assertFalse(row.delivered)
            self.assertEqual([a.start for a in row.attempts], [0, 5, 10])
            self.assertEqual(row.latency, 14)

    def test_zero_delay_retry_reenters_busy_channel(self):
        short, long = simulate([Report("A", 1, 0, 1), Report("B", 1, 0, 3)],
                               Retry(max_retries=2))
        self.assertEqual([a.collided for a in short.attempts], [True] * 3)
        self.assertEqual([a.collided for a in long.attempts], [True, False])

    def test_jitter_replay_and_permutation(self):
        policy = Retry(max_retries=2, delay=1, jitter=15, seed=2)
        rows = simulate(self.pair, policy)
        self.assertEqual(rows, simulate(reversed(self.pair), policy))
        self.assertEqual(rows, simulate(self.pair, policy))
        self.assertEqual([r.attempts[-1].start for r in rows], [8, 16])
        for row in rows:
            self.assertTrue(row.delivered)
            self.assertEqual([a.collided for a in row.attempts], [True, False])

    def test_retry_hits_another_first_attempt(self):
        first, second, third = simulate(self.pair + [Report("C", 1, 9, 2)],
                                        Retry(max_retries=1, delay=1, jitter=15, seed=2))
        self.assertFalse(first.delivered)
        self.assertTrue(second.delivered)
        self.assertTrue(third.attempts[0].collided)

    def test_fifo_ties_and_no_self_collision(self):
        rows = simulate([Report("A", 9, 0, 2), Report("A", 2, 0, 3), Report("A", 1, 1, 2)])
        self.assertEqual([r.report.message_id for r in rows], [2, 9, 1])
        self.assertEqual([r.queued for r in rows], [0, 3, 4])
        self.assertTrue(all(r.delivered for r in rows))

    def test_retry_blocks_fifo_and_repeats_uart(self):
        reports = [Report(node, 1, 0, 4, uart=2) for node in "AB"]
        first, second, last = simulate(reports + [Report("A", 2, 1, 1)],
                                       Retry(max_retries=1, delay=3))
        self.assertEqual([a.start for a in first.attempts], [2, 11])
        self.assertEqual(last.queued, 14)
        self.assertTrue(last.delivered)
        self.assertFalse(second.delivered)

    def test_accounting_and_bounds(self):
        reports = [Report(str(i), j, 5 * j, 3, uart=i % 2)
                   for i in range(8) for j in range(6)]
        for cap in (0, 1, 3):
            rows = simulate(reports, Retry(max_retries=cap, delay=2, jitter=20))
            self.assertCountEqual([r.report for r in rows], reports)
            for row in rows:
                attempts = row.attempts
                self.assertTrue(1 <= len(attempts) <= cap + 1)
                self.assertTrue(all(a.collided for a in attempts[:-1]))
                if not row.delivered:
                    self.assertEqual(len(attempts), cap + 1)
                cost = sum(a.backoff + row.report.uart + row.report.airtime for a in attempts)
                self.assertEqual(row.latency, row.queued + cost)

    def test_reject_invalid_input(self):
        for args in [("", 1, 0, 1), ("A", -1, 0, 1), ("A", 1, True, 1),
                     ("A", 1, 0, 0), ("A", 1, 0, 1.1), ("A", 1, 0, 1, -1)]:
            with self.assertRaises(ValueError):
                Report(*args)
        for options in [dict(max_retries=-1), dict(jitter=True), dict(delay=-1), dict(seed=1.0)]:
            with self.assertRaises(ValueError):
                Retry(**options)
        with self.assertRaises(ValueError):
            simulate(self.pair + [Report("A", 1, 9, 1)])


class DemoTests(unittest.TestCase):
    def test_summary_matches_trace(self):
        from csv import DictReader
        from io import StringIO

        from simulator.uplink_demo import replay

        def read(trace):
            stream = StringIO()
            replay(stream, trace=trace)
            stream.seek(0)
            return list(DictReader(stream))

        summary = read(False)
        trace = read(True)
        self.assertEqual([r["case"] for r in summary], ["once", "fixed", "spread", "staggered"])
        self.assertEqual([int(r["delivered"]) for r in summary], [0, 0, 10, 30])
        for row in summary:
            attempts = [a for a in trace if a["case"] == row["case"]]
            self.assertEqual(int(row["delivered"]) + int(row["dropped"]), 30)
            self.assertEqual(len(attempts), 30 + int(row["retries"]))
            self.assertEqual(sum(int(a["collided"]) for a in attempts), int(row["collisions"]))
            elapsed = sum(int(a["end"]) - int(a["start"]) + int(a["uart"])
                          + int(a["queue"]) + int(a["backoff"]) for a in attempts)
            self.assertEqual(row["mean_latency"], f"{elapsed / 30:.2f}")
