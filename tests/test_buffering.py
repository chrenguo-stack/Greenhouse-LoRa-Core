import io
import random
from pathlib import Path
import unittest

from simulator.buffering import Limits, replay
from simulator.buffering_demo import write
from simulator.channel import Report, Retry, simulate
from simulator.health import Probe
from simulator.listening import Listener, Network, Route


def network(until, transitions, node="n"):
    probes = {t: [Probe("A", t, -50 if up else None)] for t, up in transitions}
    route = Route(node, until, probes, window=1, failures=1, ttl=until + 1)
    return Network({"A": Listener(until)}, [route])


class BufferTests(unittest.TestCase):
    def test_overload_then_drain(self):
        for n in (60, 600):
            reports = [Report("n", i, i, 4, 2) for i in range(n)]
            for cutoff in (n, n + 24):
                result = replay(reports, cutoff, Limits(4, 60))
                self.assertEqual(result.peaks["n"], 4)
                self.assertEqual(result.count("pending"), 3 if cutoff == n else 0)
                self.assertEqual(result.count("full"), n - n // 6 - 3)
                self.assertEqual(result.count("delivered"), n // 6 + (3 if cutoff > n else 0))

    def test_capacity_includes_service_and_frees_at_completion(self):
        reports = [Report("n", i, t, 4) for i, t in enumerate([0, 1, 2, 4])]
        r = replay(reports, 12, Limits(2, 20))
        self.assertEqual([(x.final, x.tick) for x in r.rows],
                         [("delivered", 4), ("delivered", 8), ("full", 2), ("delivered", 12)])

    def test_recovery_fresh_first_and_exact_deadline(self):
        reports = [Report("n", 1, 0, 1), Report("n", 2, 10, 1)]
        net = network(20, [(10, True)])
        for ttl, status, end in [(10, "timeout", 10), (11, "timeout", 11), (12, "delivered", 12)]:
            first, second = replay(reports, 20, Limits(2, ttl), network=net).rows
            self.assertEqual((first.final, first.tick), (status, end))
            self.assertEqual((second.final, second.tick), ("delivered", 11))
            self.assertEqual(len(first.attempts), int(ttl == 12))

    def test_full_offline_and_fresh_replacement(self):
        reports = [Report("n", i, i, 1) for i in (0, 1, 2, 10)]
        r = replay(reports, 20, Limits(2, 30), network=network(20, [(10, True)]))
        self.assertEqual([x.final for x in r.rows], ["replaced"] * 2 + ["delivered"] * 2)
        self.assertEqual([x.tick for x in r.rows], [2, 10, 12, 11])
        self.assertEqual(r.peaks, {"n": 2})

    def test_repeated_disconnect_and_pending(self):
        reports = [Report("n", i, i, 1) for i in range(3)]
        net = network(40, [(5, True), (7, False), (20, True)])
        r = replay(reports, 40, Limits(3, 19, 5), network=net)
        self.assertEqual([(x.final, x.tick) for x in r.rows],
                         [("delivered", 6), ("timeout", 20), ("delivered", 21)])
        partial = replay(reports, 8, Limits(3, 19, 5), network=net)
        self.assertEqual(partial.count("pending"), 2)

    def test_path_loss_in_service_preserves_retry_budget(self):
        net = network(40, [(1, True), (3, False), (10, True)])
        reports = [Report("n", 1, 1, 4)]
        r = replay(reports, 40, Limits(1, 20, 5), Retry(1), network=net)
        self.assertEqual([(a.start, a.reason) for a in r.rows[0].attempts],
                         [(1, "changed"), (10, "delivered")])
        self.assertEqual(replay(reports, 40, Limits(1, 20), network=net).count("radio_failed"), 1)

    def test_staggered_recovery(self):
        names = [f"n{i:02}" for i in range(19)]
        routes = [Route(n, 200, {10: [Probe("A", 1, -50)]}, ttl=200) for n in names]
        net = Network({"A": Listener(200)}, routes)
        reports = [Report(n, 0, 0, 4, 2) for n in names]
        sync = replay(reports, 200, Limits(1, 180), network=net)
        spread = replay(reversed(reports), 200, Limits(1, 180, 6), network=net)
        self.assertEqual(sync.count("radio_failed"), 19)
        self.assertEqual(spread.count("delivered"), 19)
        self.assertEqual(len({x.attempts[0].start for x in spread.rows}), 19)

    def test_too_short_slot_still_collides(self):
        routes = [Route(n, 30, {5: [Probe("A", 1, -50)]}, ttl=30) for n in ("a", "b")]
        net = Network({"A": Listener(30)}, routes)
        reports = [Report(n, 1, 0, 4) for n in ("a", "b")]
        self.assertEqual(replay(reports, 30, Limits(1, 20, 2), network=net).count("radio_failed"), 2)

    def test_partial_service_and_wait_expiry_at_horizon(self):
        reports = [Report("n", i, i, 10) for i in range(2)]
        r = replay(reports, 5, Limits(2, 4))
        self.assertTrue(r.rows[0].in_service)
        self.assertEqual(r.rows[0].final, "pending")
        self.assertEqual((r.rows[1].final, r.rows[1].tick), ("timeout", 5))
        self.assertEqual(replay(reports, 10, Limits(2, 4)).rows[0].final, "delivered")

    def test_busy_node_does_not_block_another(self):
        flood = [Report("busy", i, i, 1, 5) for i in range(100)]
        quiet = [Report("quiet", i, i * 6, 2) for i in range(16)]
        r = replay(quiet + flood, 120, Limits(2, 20))
        self.assertEqual(r.peaks, {"busy": 2, "quiet": 1})
        self.assertGreater(r.count("full"), 0)
        self.assertEqual([x.tick for x in r.rows if x.report.node == "quiet" and x.final == "delivered"],
                         [x.ready + 2 for x in quiet])

    def test_retry_wait_can_expire_or_be_interrupted(self):
        reports = [Report(n, 0, 1, 1) for n in ("a", "b")]
        result = replay(reports, 20, Limits(1, 5), Retry(1, 4))
        self.assertEqual(result.count("timeout"), 2)
        self.assertTrue(all(x.tick == 6 and len(x.attempts) == 1 for x in result.rows))
        net = network(50, [(1, True), (4, False), (6, True)])
        r = replay([Report("n", 1, 1, 7)], 50, Limits(1, 40, 10), Retry(1), network=net)
        self.assertTrue(r.rows[0].saved)
        self.assertEqual([a.start for a in r.rows[0].attempts], [1, 10])

    def test_repeated_outage_replaces_oldest_by_original_ready_time(self):
        net = network(50, [(5, True), (6, False), (15, True)])
        rows = replay([Report("n", i, t, 3) for i, t in enumerate([0, 5, 9])],
                      50, Limits(2, 40, 5), Retry(1), network=net).rows
        self.assertEqual([r.final for r in rows], ["replaced", "delivered", "delivered"])
        self.assertEqual([r.tick for r in rows], [9, 18, 23])
        self.assertEqual(rows[2].attempts[0].start, 20)  # Next five-tick slot after 18.

    def test_same_as_original_channel_when_limits_do_not_bind(self):
        for seed in range(12):
            rng = random.Random(seed)
            reports = [Report(n, i, rng.randrange(40), rng.randint(1, 7), rng.randrange(5))
                       for n in ("a", "b", "c") for i in range(12)]
            policy = Retry(2, 0, 7, seed)
            expected = simulate(reports, policy)
            bound = Limits(12, 1000)
            result = replay(reversed(reports), 1000, bound, policy)
            self.assertEqual([(r.report, r.attempts) for r in result.rows],
                             [(r.report, r.attempts) for r in expected])
            self.assertEqual(result, replay(reports, 1000, bound, policy))

    def test_bad_limits_horizon_and_identity(self):
        for args in [(0, 1), (1, 0), (1, 2, -1), (True, 2), (1, 1.5)]:
            with self.assertRaises(ValueError):
                Limits(*args)
        r = Report("n", 1, 2, 1)
        for batch, until in (([r, r], 5), ([r], 2), ([], -1)):
            with self.assertRaises(ValueError):
                replay(batch, until, Limits(1, 2))
        with self.assertRaises(ValueError):
            replay([r], 10, Limits(1, 5), network=network(5, [(1, True)]))
        with self.assertRaises(ValueError):
            replay([r], 10, Limits(1, 5), network=network(10, [(1, True)], node="a"))

    def test_archived_replays(self):
        docs = Path(__file__).resolve().parents[1] / "docs"
        for trace, name in [(True, "trace"), (False, "results")]:
            stream = io.StringIO()
            write(stream, trace)
            self.assertEqual(stream.getvalue().encode(), (docs / f"SIM_11_{name}.csv").read_bytes())
