import unittest

from simulator.health import Monitor, Probe


class HealthTests(unittest.TestCase):
    def setUp(self):
        self.link = Monitor("leaf")
        self.a = Probe("A", 1, -50)
        self.b = Probe("B", 1, -75)

    def start(self):
        self.link.step(0, self.a, self.b)
        self.assertEqual(self.link.step(5)[-1].active, "A")

    def test_staggered_start(self):
        self.assertIsNone(self.link.step(0, self.b)[0].active)
        self.assertIsNone(self.link.step(4, self.a)[0].active)
        self.assertEqual(self.link.step(5)[0].active, "A")

    def test_boundary_closes_before_new_arrival(self):
        self.link.step(0, self.b)
        close, arrival = self.link.step(5, self.a)
        self.assertEqual(close.eligible, ("B",))
        self.assertEqual(arrival.eligible, ("A", "B"))
        self.assertEqual(arrival.active, "B")

    def test_reset_and_stale_timeout(self):
        self.start()
        for t, rssi in [(6, None), (7, -90), (8, None)]:
            row = self.link.step(t, Probe("A", t, rssi), Probe("A", 6))[-1]
            self.assertEqual(row.active, "A")

    def test_exactly_one_switch_and_no_preemption(self):
        self.start()
        failure = Probe("A", 6)
        self.assertEqual(self.link.step(6, failure, failure)[0].active, "A")
        self.assertEqual(self.link.step(7, failure)[0].active, "A")
        row = self.link.step(8, Probe("A", 7))[0]
        self.assertEqual((row.active, row.reason, row.eligible), ("B", "failover", ("B",)))
        self.assertEqual(self.link.step(9, self.a)[0].eligible, ("B",))
        row = self.link.step(10, Probe("A", 8, -25))[0]
        self.assertEqual((row.active, row.eligible), ("B", ("A", "B")))

    def test_expiry_and_recovery(self):
        self.start()
        self.assertEqual(self.link.step(11)[0].active, "A")
        self.assertEqual(self.link.step(12)[0].reason, "lost")
        self.assertIsNone(self.link.step(13, self.a)[0].active)
        self.assertEqual(self.link.step(14, Probe("A", 2, -70))[0].active, "A")

    def test_skipped_time_records_timer_transitions(self):
        self.link.step(0, self.a)
        self.link.step(4, self.b)
        rows = self.link.step(20)
        self.assertEqual([(s.time, s.active) for s in rows],
                         [(5, "A"), (12, "B"), (16, None), (20, None)])

    def test_same_tick_refresh_before_expiry(self):
        self.start()
        row, = self.link.step(12, Probe("A", 2, -65))
        self.assertEqual((row.active, row.eligible), ("A", ("A",)))

    def test_unscheduled_and_node_isolation(self):
        other = Monitor("other", failures=1)
        other.step(0, self.a)
        self.start()
        self.assertIsNone(other.step(6, Probe("A", 2))[-1].active)
        self.assertEqual(self.link.step(6)[0].active, "A")

    def test_batch_replay_and_order(self):
        batch = [Probe("A", 1), self.a, self.b, Probe("A", 2)]
        def trace(events):
            link = Monitor("leaf")
            return link.step(0, *events) + link.step(5)
        self.assertEqual(trace(batch), trace(reversed(batch)))
        self.assertEqual(trace(batch)[-1].active, "A")

    def test_invalid_configuration_and_input(self):
        for options in (dict(ttl=0), dict(failures=True), dict(window=-1)):
            with self.assertRaises(ValueError):
                Monitor("leaf", **options)
        for args in [("", 1), ("A", -1), ("A", True), ("A", 1, False)]:
            with self.assertRaises(ValueError):
                Probe(*args)
        self.start()
        for t in (5, 4, 6.0):
            with self.assertRaises(ValueError):
                self.link.step(t)

    def test_expiry_at_discovery_close(self):
        link = Monitor("leaf", ttl=5)
        link.step(0, self.a, self.b)
        close, new = link.step(5, Probe("B", 2, -75))
        self.assertEqual((close.eligible, close.reason), ((), "empty"))
        self.assertEqual(new.active, "B")

    def test_no_switch_to_expired_backup(self):
        self.start()
        self.link.step(10, Probe("A", 5, -60))
        self.link.step(11, Probe("A", 6))
        row, = self.link.step(12, Probe("A", 7))
        self.assertEqual((row.active, row.reason), (None, "lost"))

    def test_reference_trace(self):
        events = [(0, self.a, self.b), (5,), (6, Probe("A", 6)),
                  (7, Probe("A", 7)), (8, Probe("A", 8, -30))]
        rows = [row for event in events for row in self.link.step(*event)]
        self.assertEqual([(s.time, s.active, s.reason) for s in rows],
                         [(0, None, "discovering"), (5, "A", "selected"),
                          (6, "A", "hold"), (7, "B", "failover"), (8, "B", "hold")])
