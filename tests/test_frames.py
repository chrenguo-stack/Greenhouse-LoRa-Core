import json
import unittest
from dataclasses import replace
from pathlib import Path

from simulator.frames import (REQUEST, RECEIPT, Frame, FrameError, Receiver,
                              decode, encode)
from simulator.transactions import Command, Ledger, Receipt


VECTORS = json.loads((Path(__file__).parent / "vectors/sim07.json").read_text(encoding="utf-8"))
CMD = Command("node", 7, "sample", 6, 26)
BASE = Frame(1, 0, 1, CMD)


def wire(seq=0, **changes):
    return encode(replace(BASE, sequence=seq, **changes))


class CodecTests(unittest.TestCase):
    def test_golden_vectors(self):
        for v in VECTORS["valid"]:
            with self.subTest(label=v["label"]):
                cmd = Command(v["node"], v["number"], v["payload"], v["issued"], v["expires"])
                message = cmd if v["executed_at"] is None else Receipt(cmd, v["executed_at"])
                frame = Frame(v["session"], v["sequence"], v["attempt"], message)
                expected = bytes.fromhex(v["hex"])
                self.assertEqual(encode(frame), expected)
                self.assertEqual(decode(expected), frame)
                self.assertEqual(encode(decode(expected)), expected)

    def test_rejection_vectors(self):
        for v in VECTORS["invalid"]:
            with self.subTest(label=v["label"]), self.assertRaises(FrameError) as error:
                decode(bytes.fromhex(v["hex"]))
            self.assertEqual(str(error.exception), v["reason"])

    def test_every_truncation_and_single_bit_error(self):
        for vector in VECTORS["valid"]:
            data = bytes.fromhex(vector["hex"])
            for size in range(len(data)):
                with self.assertRaises(FrameError):
                    decode(data[:size])
            for bit in range(8 * len(data)):
                corrupt = bytearray(data)
                corrupt[bit // 8] ^= 1 << (bit % 8)
                with self.assertRaises(FrameError):
                    decode(bytes(corrupt))

    def test_utf8_byte_limits_and_equal_request_receipt_capacity(self):
        cmd = replace(CMD, node="林" * 10 + "ab", payload="测" * 19 + "ab")
        for msg in (cmd, Receipt(cmd, 7)):
            raw = wire(message=msg)
            self.assertEqual(len(raw), 128)
            self.assertEqual(decode(raw).message, msg)
        for bad in [replace(cmd, payload=cmd.payload + "x"), replace(CMD, node="林" * 11),
                    replace(CMD, payload="\ud800")]:
            with self.assertRaises(FrameError):
                wire(message=bad)

    def test_unsigned_fields_do_not_wrap(self):
        for changes in [dict(session=0), dict(session=2**32), dict(sequence=-1),
                        dict(sequence=2**32), dict(attempt=0), dict(attempt=65536),
                        dict(sequence=True), dict(attempt=1.0),
                        dict(message=replace(CMD, number=2**32)),
                        dict(message=replace(CMD, expires=2**32)),
                        dict(message=Receipt(CMD, 5)), dict(message=Receipt(CMD, 26)),
                        dict(message=Receipt(CMD, True)), dict(message=b"wrong")]:
            with self.subTest(fields=changes), self.assertRaises(FrameError):
                encode(replace(BASE, **changes))


class ReceiverTests(unittest.TestCase):
    def setUp(self):
        self.rx = Receiver()
        self.rx.register("node", REQUEST, 1)

    def test_two_gateways_share_one_window(self):
        first = self.rx.receive("A", wire())
        self.assertEqual((first.gateway, first.frame), ("A", BASE))
        self.assertIsNone(self.rx.receive("B", wire()))
        self.assertIsNone(self.rx.receive("A", wire()))

    def test_window_is_inclusive_and_bounded(self):
        self.rx.receive("A", wire(100))
        self.assertIsNotNone(self.rx.receive("B", wire(37)))
        self.assertIsNone(self.rx.receive("A", wire(37)))
        with self.assertRaisesRegex(FrameError, "too_old"):
            self.rx.receive("B", wire(36))
        self.rx.receive("B", wire(101))
        with self.assertRaisesRegex(FrameError, "too_old"):
            self.rx.receive("A", wire(37))

    def test_same_sequence_conflict_does_not_replace_first_frame(self):
        self.rx.receive("A", wire(7))
        with self.assertRaisesRegex(FrameError, "conflict"):
            self.rx.receive("B", wire(7, message=replace(CMD, payload="other")))
        self.assertIsNone(self.rx.receive("B", wire(7)))

    def test_bad_input_does_not_advance_or_erase_window(self):
        session = VECTORS["valid"][0]["session"]
        self.rx.register("node", REQUEST, session)
        original = wire(1, session=session)
        self.rx.receive("A", original)
        for v in VECTORS["invalid"]:
            with self.subTest(label=v["label"]), self.assertRaises(FrameError):
                self.rx.receive("B", bytes.fromhex(v["hex"]))
            self.assertIsNone(self.rx.receive("B", original))
        self.assertIsNotNone(self.rx.receive("B", wire(0, session=session)))
        self.assertIsNotNone(self.rx.receive("A", bytes.fromhex(VECTORS["valid"][0]["hex"])))

    def test_boot_change_must_be_explicit_and_monotone(self):
        self.rx.receive("A", wire(2**32 - 1))
        with self.assertRaisesRegex(FrameError, "too_old"):
            self.rx.receive("A", wire(0))
        with self.assertRaisesRegex(FrameError, "session"):
            self.rx.receive("B", wire(0, session=2))
        self.rx.register("node", REQUEST, 1)
        self.assertIsNone(self.rx.receive("A", wire(2**32 - 1)))
        self.rx.register("node", REQUEST, 2)
        self.assertIsNotNone(self.rx.receive("B", wire(0, session=2)))
        with self.assertRaises(FrameError):
            self.rx.register("node", REQUEST, 1)
        with self.assertRaises(FrameError):
            self.rx.receive("A", wire(2**32 - 1))
        self.assertIsNone(self.rx.receive("B", wire(0, session=2)))

    def test_independent_endpoints_and_directions(self):
        other = wire(message=replace(CMD, node="second"))
        ack = wire(message=Receipt(CMD, 7))
        for data in (other, ack):
            with self.assertRaises(FrameError):
                self.rx.receive("B", data)
        self.rx.register("second", REQUEST, 1)
        self.rx.register("node", RECEIPT, 1)
        for data in (wire(), other, ack):
            self.assertIsNotNone(self.rx.receive("A", data))
            self.assertIsNone(self.rx.receive("B", data))
        self.rx.register("node", REQUEST, 2)
        self.assertIsNone(self.rx.receive("B", ack))
        self.assertIsNone(self.rx.receive("A", other))

    def test_link_retry_and_transaction_identity_are_distinct(self):
        ledger = Ledger()
        first = self.rx.receive("A", wire()).frame
        action, original = ledger.accept(first.message, 7)
        self.assertEqual(action, "execute")
        self.assertIsNone(self.rx.receive("B", wire()))
        retry = self.rx.receive("B", wire(1, attempt=2)).frame
        action, replay = ledger.accept(retry.message, 10)
        self.assertEqual((action, replay), ("cached", original))
        self.assertEqual(decode(wire(attempt=2, message=replay)).message.executed_at, 7)

    def test_invalid_registration_and_ingress(self):
        for args in [("", REQUEST, 1), ("node", 3, 1), ("node", True, 1),
                     ("node", REQUEST, 0), ("node", REQUEST, 2**32)]:
            with self.assertRaises(FrameError):
                self.rx.register(*args)
        with self.assertRaises(FrameError):
            self.rx.receive("", wire())
        self.assertIsNotNone(self.rx.receive("B", wire()))


class IntegrationTests(unittest.TestCase):
    def test_every_confirmed_sim06_transaction(self):
        from simulator.transaction_demo import cases

        count = 0
        for _, _, result in cases():
            if result.status != "confirmed":
                continue
            count += 1
            confirmation, = [step for step in result.trace if step.action == "confirmed"]
            for message in (result.receipt.command, result.receipt):
                frame = Frame(1, 0, confirmation.attempt, message)
                self.assertEqual(decode(encode(frame)), frame)
        self.assertEqual(count, 600)

    def test_demo(self):
        from csv import DictReader
        from io import StringIO
        from simulator.frame_demo import replay

        stream = StringIO()
        replay(stream)
        stream.seek(0)
        rows = list(DictReader(stream))
        self.assertEqual([row["outcome"] for row in rows], [
            "execute", "duplicate", "cached", "receipt_delivered", "duplicate",
            "reject_session", "execute", "reject_session", "duplicate",
        ])
        self.assertEqual(rows[3]["executed_at"], "7")

    def test_reordered_stream_against_unbounded_reference(self):
        rx = Receiver()
        rx.register("node", REQUEST, 1)
        delivered = set()
        for index in range(1000):
            seq = (index * 73) % 257
            raw = wire(seq)
            gateway = "A" if index % 2 else "B"
            if delivered and seq < max(delivered) - 63:
                with self.assertRaisesRegex(FrameError, "too_old"):
                    rx.receive(gateway, raw)
            else:
                self.assertEqual(rx.receive(gateway, raw) is not None, seq not in delivered)
                delivered.add(seq)

    def test_corruption_cannot_consume_receipt_sequence(self):
        rx = Receiver()
        rx.register("node", RECEIPT, 2)
        valid = bytes.fromhex(VECTORS["valid"][1]["hex"])
        bad = next(v for v in VECTORS["invalid"] if v["label"] == "receipt_time")
        with self.assertRaisesRegex(FrameError, "receipt_time"):
            rx.receive("A", bytes.fromhex(bad["hex"]))
        self.assertIsNotNone(rx.receive("B", valid))

    def test_maximum_boot_does_not_wrap(self):
        rx = Receiver()
        rx.register("node", REQUEST, 2**32 - 1)
        raw = wire(2**32 - 1, session=2**32 - 1)
        rx.receive("A", raw)
        for attempted in (0, 1, 2**32):
            with self.assertRaises(FrameError):
                rx.register("node", REQUEST, attempted)
        self.assertIsNone(rx.receive("B", raw))
