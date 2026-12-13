"""SIM-14: contracts at the host model boundaries."""

import tempfile
import unittest
from dataclasses import replace
from pathlib import Path

from simulator.authority import Authority
from simulator.buffering import Limits, replay
from simulator.channel import Report
from simulator.frames import REQUEST, RECEIPT, Frame, FrameError, Receiver, encode
from simulator.health import Probe
from simulator.listening import Listener, Network, Route
from simulator.recovery import Journal, PowerLoss
from simulator.transactions import Command
from simulator.uart import RxStream


class IntegrationTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "node.db"
        Journal.create(self.path, "n", 4)
        self.effects = []
        self.db = Journal(self.path, "n", self.effects.append)
        self.addCleanup(self.db.db.close)
        Authority.provision(self.db)
        self.a = Authority(self.db, 0, ttl=60)
        self.a.advance(0, self.a.boot, Probe("A", 1, -50), Probe("B", 1, -70))
        self.old = self.a.advance(5, self.a.boot)
        self.cmd = Command("n", 7, "sample", 5, 40)
        self.frame = Frame(1, 1, 1, self.cmd)
        self.raw = encode(self.frame)
        self.rx = self.receiver()

    @staticmethod
    def receiver():
        rx = Receiver()
        rx.register("n", REQUEST, 1)
        return rx

    def switch(self):
        self.a.advance(6, self.a.boot, Probe("A", 2))
        return self.a.advance(7, self.a.boot, Probe("A", 3))

    def test_negative_control_window_before_path_loses_good_copy(self):
        self.switch()
        first = self.rx.receive("A", self.raw)
        self.assertEqual(self.a.receive("A", self.old, first.frame.command)[0], "stale_path")
        self.assertIsNone(self.rx.receive("B", self.raw))
        self.assertEqual(self.effects, [])

    def test_stale_before_current_at_every_split(self):
        current = self.switch()
        bad = bytearray(self.raw)
        bad[-1] ^= 1
        for i in range(len(self.raw) + 1):
            stream = RxStream()
            rx = self.receiver()
            chunks = stream.feed(6, bytes(bad) + self.raw[:i]) + stream.feed(7, self.raw[i:])
            self.assertEqual(chunks, [self.raw])
            self.assertEqual(self.a.receive_frame(rx, "A", self.old, self.raw)[0], "stale_path")
            status, reply = self.a.receive_frame(rx, "B", current, chunks[0])
            self.assertEqual(status, "execute" if i == 0 else "cached")
            self.assertEqual(reply.executed_at, 7)
            self.assertEqual(self.a.receive_frame(rx, "B", current, self.raw)[0], "duplicate")
        self.assertEqual(self.effects, [self.cmd])

    def test_rejected_frames_cannot_advance_window(self):
        current = self.switch()
        high = replace(self.frame, sequence=1000)
        self.assertEqual(self.a.receive_frame(self.rx, "A", self.old, encode(high))[0], "stale_path")
        with self.assertRaises(FrameError):
            self.a.receive_frame(self.rx, "B", current, encode(high)[:-1])
        _, reply = self.a.receive_frame(self.rx, "B", current, self.raw)
        ack = encode(Frame(1, 1000, 1, reply))
        self.assertEqual(self.a.receive_frame(self.rx, "B", current, ack)[0], "wrong_kind")
        self.assertEqual(self.a.receive_frame(self.rx, "B", current, self.raw)[0], "duplicate")

    def test_retry_and_ack_round_after_handoff(self):
        _, original = self.a.receive_frame(self.rx, "A", self.old, self.raw)
        current = self.switch()
        wire = encode(replace(self.frame, sequence=2, attempt=2))
        self.assertEqual(self.a.receive_frame(self.rx, "B", current, wire), ("cached", original))
        ack = Frame(1, 9, 1, original)
        self.rx.register("n", RECEIPT, 1)
        with self.assertRaises(FrameError):
            self.rx.receive("B", encode(replace(ack, session=2)))
        for attempt in (1, 2):
            wire = encode(replace(ack, sequence=attempt, attempt=attempt))
            received = self.rx.receive("B", wire).frame
            self.assertEqual(self.a.matches_ack("B", current, self.cmd, 2, received), attempt == 2)
            self.assertFalse(self.a.matches_ack("A", self.old, self.cmd, attempt, received))
        self.assertEqual(self.effects, [self.cmd])

    def test_restart_cannot_reexecute_uncertain_command(self):
        self.db.cut = "after_effect"
        with self.assertRaises(PowerLoss):
            self.a.receive_frame(self.rx, "A", self.old, self.raw)
        with Journal(self.path, "n", self.effects.append) as db:
            a = Authority(db, 6)
            a.advance(6, a.boot, Probe("A", 1, -50))
            new = a.advance(11, a.boot)
            rx = self.receiver()
            self.assertEqual(a.receive_frame(rx, "A", self.old, self.raw)[0], "stale_path")
            self.assertEqual(a.receive_frame(rx, "A", new, self.raw), ("unknown", None))
        self.assertEqual(self.effects, [self.cmd])

    def test_uplink_and_authority_follow_same_probe_schedule(self):
        probes = {0: [Probe("A", 1, -50), Probe("B", 1, -70)],
                  6: [Probe("A", 2), Probe("B", 2)], 7: [Probe("A", 3), Probe("B", 3)],
                  10: [Probe("B", 4, -60)]}
        route = Route("n", 30, probes, ttl=60)
        net = Network({g: Listener(30) for g in "AB"}, [route])
        result = replay([Report("n", i, t, 1) for i, t in enumerate((5, 7, 10))],
                        30, Limits(2, 15, 2), network=net)
        self.assertEqual(self.old.gateway, route.lookup(5, 6)[0])
        for tick in range(6, 30):
            state = self.a.advance(tick, self.a.boot, *probes.get(tick, ()))
            self.assertEqual(state.gateway, route.lookup(tick, tick + 1)[0])
        self.assertEqual([r.tick for r in result.rows], [6, 13, 11])
        self.assertEqual([r.attempts[0].gateway for r in result.rows], ["A", "B", "B"])
        self.assertEqual((result.count("delivered"), result.peaks["n"]), (3, 2))
