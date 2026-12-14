import unittest
from dataclasses import replace

from simulator.channel import Report, Retry, simulate
from simulator.health import Probe
from simulator.listening import Listener, Network, Route
from simulator.uplink_demo import cases


class WindowTests(unittest.TestCase):
    def test_edges_and_first_frame(self):
        radio = Listener(25, period=10, width=6, offsets=(2,), wake=2)
        self.assertEqual(radio.miss(1, 5), "sleep")
        self.assertEqual(radio.miss(2, 5), "waking")
        self.assertIsNone(radio.miss(4, 8))
        self.assertEqual(radio.miss(7, 9), "cutoff")
        self.assertEqual(radio.miss(8, 9), "sleep")
        self.assertEqual(radio.miss(4, 15), "cutoff")
        self.assertEqual((radio.listening, radio.waking), (9, 6))

    def test_contiguous_windows_and_clipped_wake(self):
        radio = Listener(11, period=5, width=3, offsets=(2, 0))
        self.assertIsNone(radio.miss(2, 8))
        self.assertEqual(radio.listening, 6)
        cold = Listener(11, period=5, width=3, wake=3)
        self.assertEqual((cold.listening, cold.waking), (0, 7))

    def test_alternating_windows_against_tick_oracle(self):
        for wake in range(5):
            radio = Listener(29, period=7, width=4, offsets=(0, 3, 1), wake=wake)
            ticks = {t for t in range(29) if wake <= t % 7 - (0, 3, 1)[t // 7 % 3] < 4}
            self.assertEqual(radio.listening, len(ticks))
            for a in range(29):
                for b in range(a + 1, 30):
                    self.assertEqual(radio.miss(a, b) is None, set(range(a, b)) <= ticks)

    def test_reject_invalid_schedule_or_truncated_run(self):
        for args in [dict(period=0), dict(width=11), dict(wake=-1),
                     dict(width=2, wake=3), dict(offsets=()), dict(wake=True),
                     dict(period=6, width=4, offsets=(0, 3))]:
            with self.assertRaises(ValueError):
                Listener(10, **args)
        with self.assertRaises(ValueError):
            simulate([Report("a", 0, 8, 3)], receiver=Network({"A": Listener(10)}))


class ListeningTests(unittest.TestCase):
    def test_always_on_matches_all_four_original_traces(self):
        for name, reports, policy in cases():
            with self.subTest(case=name):
                baseline = simulate(reports, policy)
                rows = simulate(reports, policy, receiver=Network({"A": Listener(400)}))
                attributed = [replace(r, attempts=tuple(replace(a, gateway="A") for a in r.attempts))
                              for r in baseline]
                self.assertEqual(rows, attributed)

    def test_sleep_does_not_remove_interference(self):
        radio = Listener(10, period=5, width=2, offsets=(3,))
        rows = simulate([Report("x", 1, 0, 4), Report("y", 1, 3, 1)],
                        receiver=Network({"A": radio}))
        first, second = [r.attempts[0] for r in rows]
        self.assertTrue(first.collided and second.collided)
        self.assertEqual(first.miss, "sleep")
        self.assertIsNone(second.miss)
        self.assertEqual(first.reason, "collision")

    def test_retry_rechecks_listener_at_airtime(self):
        net = Network({"A": Listener(10, period=5, width=2, offsets=(3,))})
        reports = [Report("x", 1, 0, 1, uart=1)]
        row, = simulate(reports, receiver=net)
        self.assertFalse(row.delivered)
        self.assertEqual(len(row.attempts), 1)
        row, = simulate(reports, Retry(max_retries=1), receiver=net)
        self.assertTrue(row.delivered)
        self.assertEqual([a.reason for a in row.attempts], ["sleep", "delivered"])


class RecoveryTests(unittest.TestCase):
    def setUp(self):
        self.events = {1: [Probe("A", 1, -50), Probe("B", 1, -70)],
                       8: [Probe("A", 2)], 10: [Probe("A", 3)]}
        self.route = Route("x", 30, self.events, ttl=40)
        self.net = Network({"A": Listener(30), "B": Listener(30)}, [self.route])

    def test_route_change_inside_or_at_end(self):
        for start, reason, gateway in [(3, "no_path", None), (8, "delivered", "A"),
                                       (9, "changed", "A"), (10, "delivered", "B")]:
            row, = simulate([Report("x", 0, start, 2)], receiver=self.net)
            a, = row.attempts
            self.assertEqual((a.reason, a.gateway), (reason, gateway))

    def test_backup_asleep_and_first_success(self):
        net = Network({"A": Listener(30), "B": Listener(30, period=10, width=5,
                                                       wake=1, offsets=(0, 5))}, [self.route])
        rows = simulate([Report("x", t, t, 2) for t in (6, 10, 14, 18)], receiver=net)
        self.assertEqual([r.attempts[0].reason for r in rows],
                         ["delivered", "sleep", "sleep", "delivered"])
        self.assertEqual(self.route.recoveries(rows), [(10, 20)])
        self.assertEqual(self.route.recoveries(rows[:-1]), [(10, None)])

    def test_total_loss_reselection_and_node_isolation(self):
        events = {1: [Probe("A", 1, -50)], 16: [Probe("B", 1, -70)]}
        x = Route("x", 30, events, ttl=10)
        y = Route("y", 30, {1: events[1]}, ttl=40)
        net = Network({"A": Listener(30), "B": Listener(30)}, [x, y])
        reports = [Report("x", 1, 11, 1), Report("y", 1, 12, 2), Report("x", 2, 17, 2)]
        rows = simulate(reports, receiver=net)
        self.assertEqual([r.delivered for r in rows], [False, True, True])
        self.assertEqual(x.recoveries(rows), [(11, 19), (26, None)])
        self.assertEqual(y.recoveries(rows), [])

    def test_no_probe_and_ordinary_misses_do_not_force_failover(self):
        route = Route("x", 30, {1: self.events[1], 8: [Probe("A", 2)]}, ttl=40)
        net = Network({"A": Listener(30, period=10, width=2), "B": Listener(30)}, [route])
        rows = simulate([Report("x", t, t, 1) for t in (6, 7, 10)], receiver=net)
        self.assertEqual([r.delivered for r in rows], [False, False, True])
        self.assertEqual(rows[-1].attempts[0].gateway, "A")
        self.assertEqual(route.recoveries(rows), [])

    def test_multiple_switches_before_recovery_are_one_outage(self):
        events = {**self.events, 11: [Probe("A", 4, -55), Probe("B", 2)],
                  12: [Probe("B", 3)]}
        route = Route("x", 30, events, ttl=40)
        net = Network({"A": Listener(30), "B": Listener(30)}, [route])
        rows = simulate([Report("x", 0, 9, 5), Report("x", 1, 14, 1)], receiver=net)
        self.assertEqual(rows[0].attempts[0].reason, "changed")
        self.assertEqual(route.recoveries(rows), [(10, 15)])

    def test_retry_uses_new_gateway(self):
        row, = simulate([Report("x", 1, 9, 2)], Retry(max_retries=1), receiver=self.net)
        self.assertEqual([a.gateway for a in row.attempts], ["A", "B"])
        self.assertEqual(self.route.recoveries([row]), [(10, 13)])

    def test_invalid_route_inputs(self):
        with self.assertRaises(ValueError):
            Route("x", 8, self.events)
        with self.assertRaises(ValueError):
            Network({"A": Listener(30)}, [self.route])
        with self.assertRaises(ValueError):
            Network({"A": Listener(30), "B": Listener(20)}, [self.route])
        with self.assertRaises(ValueError):
            simulate([Report("unknown", 0, 1, 1)], receiver=self.net)


class ReplayTests(unittest.TestCase):
    def test_summary_and_trace_agree(self):
        from collections import Counter, defaultdict
        from csv import DictReader
        from io import StringIO

        from simulator.listening_demo import replay

        def read(trace):
            stream = StringIO()
            replay(stream, trace=trace)
            stream.seek(0)
            return list(DictReader(stream))

        traces = defaultdict(list)
        for a in read(True):
            traces[a["case"], a["mode"]].append(a)
        summary = read(False)
        self.assertEqual(len(summary), 24)
        self.assertEqual(summary, read(False))
        for row in summary:
            attempts = traces.pop((row["case"], row["mode"]))
            counts = Counter(a["reason"] for a in attempts)
            for cause in "collision no_path changed sleep waking cutoff delivered".split():
                self.assertEqual(int(row[cause]), counts[cause])
            messages = 6 if row["case"] == "handoff" else 30
            self.assertEqual(len(attempts), messages + int(row["retries"]))
            self.assertEqual(messages, int(row["dropped"]) + counts["delivered"])
            nodes = {a["node"] for a in attempts if a["reason"] == "delivered"}
            self.assertEqual(int(row["reached"]), len(nodes))
        self.assertFalse(traces)
        self.assertEqual([r["recovery"] for r in summary if r["case"] == "handoff"],
                         ["2", "14", "10", "unrecovered"])
        self.assertEqual([(r["delivered"], r["reached"]) for r in summary
                          if r["case"] == "staggered"],
                         [("30", "6"), ("20", "4"), ("20", "6"), ("15", "3"), ("15", "5")])
