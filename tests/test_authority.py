import io
import tempfile
import unittest
from dataclasses import replace
from itertools import permutations
from pathlib import Path

from simulator.authority import Authority, View
from simulator.authority_demo import replay
from simulator.health import Probe
from simulator.recovery import Journal, PowerLoss
from simulator.transactions import Command, Receipt


class AuthorityTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "n.db"
        self.effects = []
        self.cmd = Command("n", 1, "sample", 5, 50)
        Journal.create(self.path, "n", 4)
        self.db = Journal(self.path, "n", self.effects.append)
        self.addCleanup(self.db.db.close)
        Authority.provision(self.db)

    def start(self, **options):
        a = Authority(self.db, 0, **options)
        a.advance(0, a.boot, Probe("A", 1, -50), Probe("B", 1, -70))
        a.advance(5, a.boot)
        return a

    def test_disagreement_and_return(self):
        a = self.start()
        old = a.state
        self.assertEqual(old.gateway, "A")
        action, reply = a.receive("A", old, self.cmd)
        self.assertEqual(action, "execute")
        self.assertTrue(a.valid_reply("A", old, self.cmd, reply))
        a.advance(6, a.boot, Probe("A", 2))
        self.assertEqual(a.state, old)
        a.advance(7, a.boot, Probe("A", 3))
        self.assertEqual(a.state.gateway, "B")
        self.assertFalse(a.valid_reply("A", old, self.cmd, reply))
        self.assertEqual(a.receive("B", a.state, self.cmd), ("cached", reply))
        a.advance(8, a.boot, Probe("A", 4, -30))
        self.assertEqual(a.state.gateway, "B")
        a.advance(9, a.boot, Probe("B", 2))
        a.advance(10, a.boot, Probe("B", 3))
        self.assertEqual(a.state.gateway, "A")
        self.assertFalse(a.valid_reply("A", old, self.cmd, reply))
        self.assertEqual(a.receive("A", old, replace(self.cmd, number=99))[0], "stale_path")
        self.assertEqual(a.receive("A", a.state, replace(self.cmd, number=2))[0], "execute")
        self.assertEqual(len(self.effects), 2)

    def test_all_notice_orders_and_conflicts(self):
        a = self.start(ttl=7)
        one = a.state
        a.advance(7, a.boot)
        lost = a.state
        self.assertIsNone(lost.gateway)
        self.assertEqual(a.receive("A", lost, self.cmd)[0], "no_path")
        a.advance(8, a.boot, Probe("B", 2, -60))
        for order in permutations([one, lost, a.state]):
            v = View("n")
            for state in order:
                v.update(state)
            self.assertEqual(v.state, a.state)
            self.assertFalse(v.update(a.state))
            with self.assertRaises(ValueError):
                v.update(replace(a.state, gateway="A"))
            with self.assertRaises(ValueError):
                v.update(replace(a.state, node="other"))

    def test_switch_and_restart(self):
        a = self.start()
        old = a.state
        reply = a.receive("A", old, self.cmd)[1]
        a.advance(6, a.boot, Probe("A", 2))
        a.advance(7, a.boot, Probe("A", 3))
        b = a.state
        with Journal(self.path, "n", self.effects.append) as reopened:
            new = Authority(reopened, 7)
            with self.assertRaises(ValueError):
                new.advance(7, a.boot, Probe("A", 9, -10))
            new.advance(7, new.boot, Probe("B", 1, -50))
            self.assertEqual(new.receive("B", b, self.cmd)[0], "no_path")
            new.advance(12, new.boot)
            self.assertEqual(new.receive("B", b, self.cmd)[0], "stale_path")
            self.assertEqual(new.receive("B", new.state, self.cmd), ("cached", reply))
            self.assertFalse(new.valid_reply("A", old, self.cmd, reply))
            with self.assertRaises(ValueError):
                a.receive("B", b, self.cmd)
        self.assertEqual(self.effects, [self.cmd])

    def test_skipped_outage_changes_version(self):
        a = self.start(ttl=7)
        old = a.state
        a.advance(10, a.boot, Probe("A", 2, -50))
        self.assertEqual(a.state.version, old.version + 2)
        self.assertEqual(a.receive("A", old, self.cmd)[0], "stale_path")

    def test_wrong_source_node_or_receipt(self):
        a = self.start(ttl=80)
        self.assertEqual(a.receive("B", a.state, self.cmd)[0], "stale_path")
        self.assertEqual(a.receive("A", a.state, replace(self.cmd, node="x"))[0], "stale_path")
        self.assertFalse(a.valid_reply("A", a.state, self.cmd, Receipt(self.cmd, 5)))
        reply = a.receive("A", a.state, self.cmd)[1]
        self.assertFalse(a.valid_reply("A", a.state, self.cmd, replace(reply, executed_at=4)))
        a.advance(50, a.boot)
        self.assertFalse(a.valid_reply("A", a.state, self.cmd, reply))

    def test_trace(self):
        out = io.StringIO()
        replay(out)
        self.assertEqual(out.getvalue(), (Path(__file__).resolve().parents[1] /
                                           "docs/SIM_13_trace.csv").read_text(encoding="utf-8"))

    def test_competing_views_in_both_arrival_orders(self):
        a = self.start()
        first = a.state
        a.advance(6, a.boot, Probe("A", 2))
        second = a.advance(7, a.boot, Probe("A", 3))
        a.advance(8, a.boot, Probe("A", 4, -30))
        a.advance(9, a.boot, Probe("B", 2))
        current = a.advance(10, a.boot, Probe("B", 3))
        for number, order in enumerate(permutations(("A", "B")), 1):
            cmd = replace(self.cmd, number=number)
            for left in (first, second, current):
                for right in (first, second, current):
                    views = {"A": left, "B": right}
                    results = {g: a.receive(g, views[g], cmd)[0] for g in order}
                    self.assertEqual(results["B"], "stale_path")
                    self.assertEqual(results["A"] in ("execute", "cached"), left == current)
        self.assertEqual([cmd.number for cmd in self.effects], [1, 2])

    def test_uncertain_effect_cannot_repeat_after_restart_and_handoff(self):
        a = self.start()
        self.db.cut = "after_effect"
        with self.assertRaises(PowerLoss):
            a.receive("A", a.state, self.cmd)
        with Journal(self.path, "n", self.effects.append) as reopened:
            new = Authority(reopened, 6)
            new.advance(6, new.boot, Probe("B", 1, -50))
            new.advance(11, new.boot)
            self.assertEqual(new.receive("A", a.state, self.cmd)[0], "stale_path")
            self.assertEqual(new.receive("B", new.state, self.cmd), ("unknown", None))
            self.assertFalse(new.valid_reply("B", new.state, self.cmd, Receipt(self.cmd, 5)))
        self.assertEqual(self.effects, [self.cmd])

    def test_clock_and_boot_regression(self):
        a = self.start()
        with self.assertRaises(ValueError):
            Authority(self.db, 4)
        with self.assertRaises(ValueError):
            a.advance(5, a.boot)
        with self.assertRaises(ValueError):
            replace(a.state, boot=True)
        with self.assertRaises(ValueError):
            replace(a.state, version=False)
        self.assertEqual(a.receive("A", a.state, self.cmd)[0], "execute")
