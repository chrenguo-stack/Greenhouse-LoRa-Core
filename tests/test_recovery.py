import io
import sqlite3
import subprocess
import sys
import tempfile
import unittest
from dataclasses import replace
from pathlib import Path

from simulator.health import Probe
from simulator.listening import Route
from simulator.recovery import Journal, PowerLoss
from simulator.recovery_demo import replay
from simulator.transactions import Command, Delivery, exchange


class RecoveryTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "node.db"
        self.cmd = Command("n", 7, "sample", 6, 30)
        self.effects = []
        Journal.create(self.path, "n", 2)

    def boot(self, **kwargs):
        return Journal(self.path, "n", self.effects.append, **kwargs)

    def test_lost_ack_then_handoff(self):
        route = Route("n", 40, {0: [Probe("A", 1, -50), Probe("B", 1, -70)],
                                10: [Probe("A", 2)], 11: [Probe("A", 3)]}, ttl=40)
        with self.boot() as db:
            first = exchange(self.cmd, route, ledger=db, plans=(Delivery(acks=()),))
            self.assertEqual((first.status, first.executions), ("unknown", 1))
        with self.boot() as db:
            second = exchange(self.cmd, route, ledger=db, start=13)
            self.assertEqual(second.trace[0].gateway, "B")
            self.assertEqual((second.status, second.executions), ("confirmed", 0))
            self.assertEqual(second.receipt.executed_at, 7)
        self.assertEqual(self.effects, [self.cmd])

    def test_incomplete_is_not_success(self):
        with self.boot(cut="before_effect") as db:
            with self.assertRaises(PowerLoss):
                db.accept(self.cmd, 7)
        with self.boot() as db:
            self.assertEqual(db.query(self.cmd, 8), ("unknown", None))
            self.assertEqual(db.accept(self.cmd, 9), ("unknown", None))
            self.assertEqual(db.accept(replace(self.cmd, payload="new"), 10)[0], "conflict")
        self.assertEqual(self.effects, [])

    def test_capacity_expiry_and_watermark(self):
        b = replace(self.cmd, number=8, expires=50)
        c = replace(b, number=9)
        with self.boot() as db:
            self.assertEqual(db.query(self.cmd, 6)[0], "absent")
            db.accept(self.cmd, 6)
            db.accept(b, 7)
            self.assertEqual(db.accept(c, 8)[0], "full")
            self.assertEqual(db.query(self.cmd, 29)[1].executed_at, 6)
            self.assertEqual(db.accept(self.cmd, 30)[0], "expired_request")
            self.assertEqual(db.accept(c, 30)[0], "execute")
        with self.boot() as db:
            self.assertEqual(db.accept(replace(b, number=7), 31)[0], "stale")
            self.assertEqual(db.accept(b, 31)[0], "cached")
            self.assertEqual(db.accept(replace(b, expires=60), 31)[0], "conflict")
        self.assertEqual(len(self.effects), 3)

    def test_identity_and_clock(self):
        with self.boot() as db:
            self.assertEqual(db.accept(self.cmd, 5)[0], "expired_request")
            db.accept(self.cmd, 7)
            with self.assertRaises(ValueError):
                db.accept(replace(self.cmd, node="other"), 8)
        with self.boot() as db:
            with self.assertRaises(ValueError):
                db.accept(self.cmd, 6)
        with self.assertRaises(ValueError):
            with Journal(self.path, "other", self.effects.append):
                pass
        with self.assertRaises(FileExistsError):
            Journal.create(self.path, "n", 2)
        self.assertEqual(len(self.effects), 1)

    def test_missing_or_corrupt_never_reinitializes(self):
        self.path.unlink()
        with self.assertRaises(sqlite3.Error):
            with self.boot():
                pass
        self.assertFalse(self.path.exists())
        self.path.write_bytes(b"broken")
        with self.assertRaises(sqlite3.Error):
            with self.boot():
                pass
        self.assertEqual(self.effects, [])

    def test_replay(self):
        out = io.StringIO()
        replay(out)
        path = Path(__file__).resolve().parents[1] / "docs/SIM_12_trace.csv"
        self.assertEqual(out.getvalue(), path.read_text(encoding="utf-8"))

    def test_abrupt_process_exit(self):
        # The observer is independent of the journal and is never used for recovery.
        child = """
import os, sys
from pathlib import Path
from simulator.recovery import Journal
from simulator.transactions import Command

class Crash(Journal):
    def _interrupt(self, point):
        if point == self.cut:
            os._exit(42)

def effect(cmd):
    with Path(sys.argv[2]).open("ab") as observer:
        observer.write(b"x")

with Crash(Path(sys.argv[1]), "n", effect, cut=sys.argv[3]) as db:
    db.accept(Command("n", 7, "sample", 6, 30), 7)
"""
        for point, expected, total in [
            ("before_prepare_commit", "execute", 1),
            ("before_effect", "unknown", 0),
            ("after_effect", "unknown", 1),
            ("before_result_commit", "unknown", 1),
            ("after_result_commit", "cached", 1),
        ]:
            with self.subTest(point=point):
                path = self.path.with_name(point + ".db")
                observer = path.with_suffix(".log")
                observer.touch()
                Journal.create(path, "n", 1)
                process = subprocess.run([sys.executable, "-c", child, path, observer, point],
                                         cwd=Path(__file__).resolve().parents[1], timeout=15)
                self.assertEqual(process.returncode, 42)
                effects = list(observer.read_bytes())
                with Journal(path, "n", effects.append) as db:
                    self.assertEqual(db.accept(self.cmd, 14)[0], expected)
                self.assertEqual(len(effects), total)

    def test_pending_occupies_capacity_until_expiry(self):
        with self.boot(cut="after_effect") as db:
            with self.assertRaises(PowerLoss):
                db.accept(self.cmd, 7)
        with self.boot() as db:
            next_cmd = replace(self.cmd, number=8, expires=40)
            db.accept(next_cmd, 8)
            later = replace(next_cmd, number=9)
            self.assertEqual(db.accept(later, 29)[0], "full")
            self.assertEqual(db.query(self.cmd, 29)[0], "unknown")
            self.assertEqual(db.accept(later, 30)[0], "execute")
            self.assertEqual(db.accept(replace(self.cmd, expires=40), 31)[0], "stale")
