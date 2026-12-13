import json
import unittest
from dataclasses import replace
from pathlib import Path

from simulator.frames import MAX_LENGTH, REQUEST, FrameError, Receiver, decode, encode
from simulator.uart import RxStream, TxEvent, TxQueue


VECTORS = json.loads((Path(__file__).parent / "vectors/sim07.json").read_text(encoding="utf-8"))
VALID = [bytes.fromhex(v["hex"]) for v in VECTORS["valid"]]
REQUEST_WIRE, RECEIPT_WIRE, SHORTEST, UTF8, LONGEST = VALID


class StreamTests(unittest.TestCase):
    def test_all_splits(self):
        for data in VALID:
            for i in range(len(data) + 1):
                with self.subTest(length=len(data), split=i):
                    rx = RxStream()
                    self.assertEqual(rx.feed(0, data[:i]) + rx.feed(1, data[i:]), [data])
                    self.assertEqual((rx.buffered, rx.discarded), (0, 0))

    def test_concatenated_stream_at_every_split_and_bytewise(self):
        batch = b"".join(VALID)
        for i in range(len(batch) + 1):
            rx = RxStream()
            self.assertEqual(rx.feed(0, batch[:i]) + rx.feed(0, batch[i:]), VALID)
        rx = RxStream()
        rows = []
        for t, b in enumerate(batch):
            rows.extend(rx.feed(t, bytes([b])))
        self.assertEqual(rows, VALID)
        self.assertEqual(rx.peak, MAX_LENGTH)

    def test_payload_with_embedded_marker_and_plausible_header(self):
        base = decode(REQUEST_WIRE)
        marker = SHORTEST[:16].decode("ascii")
        data = encode(replace(base, message=replace(base.command, payload=marker + "GL" * 20)))
        rx = RxStream()
        self.assertEqual(rx.feed(0, data[:-1]), [])
        self.assertEqual(rx.feed(1, data[-1:] + SHORTEST), [data, SHORTEST])

    def test_noise_overlap_split_marker_and_trailing_g(self):
        rx = RxStream()
        self.assertEqual(rx.feed(1, b"\x00\xffGG"), [])
        self.assertEqual(rx.buffered, 1)
        self.assertEqual(rx.feed(2, REQUEST_WIRE[1:] + b"xG"), [REQUEST_WIRE])
        self.assertEqual(rx.feed(2, RECEIPT_WIRE[1:]), [RECEIPT_WIRE])
        self.assertEqual((rx.buffered, rx.discarded), (0, 4))

    def test_all_invalid_vectors_then_valid(self):
        # Two datagram errors are valid prefixes with one extra byte on a stream.
        extra = {"trailing": [REQUEST_WIRE], "overlong": [LONGEST]}
        for v in VECTORS["invalid"]:
            with self.subTest(label=v["label"]):
                data = bytes.fromhex(v["hex"]) + UTF8
                rx = RxStream()
                rows = rx.feed(0, data) + rx.feed(4)
                self.assertEqual(rows, extra.get(v["label"], []) + [UTF8])
                self.assertEqual(rx.discarded + sum(map(len, rows)), len(data))

    def test_every_truncation_followed_by_good_frame(self):
        for raw in VALID:
            for i in range(len(raw)):
                rx = RxStream()
                frames = rx.feed(1, raw[:i] + SHORTEST) + rx.feed(5)
                self.assertEqual(frames, [SHORTEST], (len(raw), i))
                self.assertEqual((rx.discarded, rx.buffered), (i, 0))

    def test_overstated_length_releases_complete_suffix_on_timeout(self):
        rx = RxStream(gap=3)
        self.assertEqual(rx.feed(0, LONGEST[:16] + SHORTEST + RECEIPT_WIRE), [])
        self.assertEqual(rx.feed(2), [])
        self.assertEqual(rx.feed(3, UTF8), [SHORTEST, RECEIPT_WIRE, UTF8])
        self.assertEqual((rx.timeouts, rx.buffered, rx.discarded), (1, 0, 16))

    def test_gap_before_exact_and_after(self):
        for gap in (3, 4, 5):
            rx = RxStream(gap=4)
            rx.feed(10, UTF8[:20])
            rx.feed(12)
            result = rx.feed(10 + gap, UTF8[20:] + LONGEST)
            self.assertEqual(result, [UTF8, LONGEST] if gap == 3 else [LONGEST])
            self.assertEqual(rx.timeouts, int(gap >= 4))

    def test_repeated_false_headers_and_large_chunk_are_bounded(self):
        rx = RxStream()
        noise = b"GL\x01\x01\xff\xff" * 12000 + b"x" * 65536
        batch = b"".join(VALID * 20)
        self.assertEqual(rx.feed(0, noise + batch), VALID * 20)
        self.assertEqual(rx.peak, MAX_LENGTH)
        self.assertEqual((rx.buffered, rx.discarded), (0, len(noise)))

    def test_stream_and_receiver_keep_separate_responsibilities(self):
        receiver = Receiver()
        receiver.register("node", REQUEST, decode(REQUEST_WIRE).session)
        broken = REQUEST_WIRE[:-1] + bytes([REQUEST_WIRE[-1] ^ 1])
        a, b = RxStream(), RxStream()
        a.feed(1, broken + REQUEST_WIRE[:10])
        b.feed(1, REQUEST_WIRE[:16])
        first, = b.feed(2, REQUEST_WIRE[16:])
        second, = a.feed(3, REQUEST_WIRE[10:])
        self.assertIsNotNone(receiver.receive("B", first))
        self.assertIsNone(receiver.receive("A", second))

    def test_bad_input_cannot_advance_clock_or_damage_partial_frame(self):
        rx = RxStream()
        rx.feed(2, SHORTEST[:1])
        for t, data in [(1, b""), (True, b""), (10, "GL")]:
            with self.assertRaises(ValueError):
                rx.feed(t, data)
        self.assertEqual(rx.feed(3, SHORTEST[1:]), [SHORTEST])


class BusyTests(unittest.TestCase):
    def test_immediate_and_transient_busy(self):
        q = TxQueue(wait=5)
        self.assertEqual(q.step(0, busy=False, submit=UTF8), [TxEvent(0, "sent", UTF8)])
        self.assertEqual(q.step(1, busy=True, submit=LONGEST), [])
        self.assertEqual(q.step(5, busy=False), [TxEvent(5, "sent", LONGEST)])
        self.assertEqual(q.pending, 0)

    def test_expire_before_ready_and_accept_new(self):
        q = TxQueue(wait=3, capacity=1)
        q.step(2, busy=True, submit=UTF8)
        self.assertEqual(q.step(5, busy=False, submit=LONGEST),
                         [TxEvent(5, "timeout", UTF8), TxEvent(5, "sent", LONGEST)])
        self.assertEqual(q.step(6, busy=False), [])

    def test_skipped_ticks_keep_original_deadlines(self):
        q = TxQueue(wait=5)
        q.step(1, busy=True, submit=UTF8)
        q.step(3, busy=True, submit=SHORTEST)
        self.assertEqual(q.step(20, busy=False),
                         [TxEvent(6, "timeout", UTF8), TxEvent(8, "timeout", SHORTEST)])
        self.assertEqual(q.pending, 0)

    def test_full_rejects_new_and_preserves_fifo(self):
        q = TxQueue(capacity=2, wait=10)
        q.step(0, busy=True, submit=UTF8)
        q.step(1, busy=True, submit=LONGEST)
        self.assertEqual(q.step(2, busy=True, submit=SHORTEST), [TxEvent(2, "full", SHORTEST)])
        self.assertEqual(q.pending, 2)
        self.assertEqual(q.step(3, busy=False, submit=REQUEST_WIRE), [TxEvent(3, "sent", UTF8)])
        self.assertEqual(q.step(4, busy=False), [TxEvent(4, "sent", LONGEST)])
        self.assertEqual(q.step(5, busy=False), [TxEvent(5, "sent", REQUEST_WIRE)])

    def test_other_queue_and_rx_progress_during_continuous_busy(self):
        stalled, ready, rx = TxQueue(wait=4), TxQueue(), RxStream()
        for t in range(12):
            events = stalled.step(t, busy=True, submit=LONGEST if t == 0 else None)
            self.assertEqual(events, [TxEvent(4, "timeout", LONGEST)] if t == 4 else [])
            self.assertEqual(ready.step(t, busy=False, submit=SHORTEST),
                             [TxEvent(t, "sent", SHORTEST)])
            self.assertEqual(rx.feed(t, UTF8), [UTF8])
        self.assertEqual(stalled.step(12, busy=False, submit=UTF8), [TxEvent(12, "sent", UTF8)])

    def test_invalid_step_is_atomic(self):
        q = TxQueue()
        q.step(1, busy=True, submit=UTF8)
        with self.assertRaises(FrameError):
            q.step(9, busy=False, submit=SHORTEST[:-1])
        for t, busy in [(1, False), (0, False), (2, 1), (2.0, True)]:
            with self.assertRaises(ValueError):
                q.step(t, busy=busy)
        self.assertEqual(q.step(2, busy=False), [TxEvent(2, "sent", UTF8)])

    def test_invalid_limits(self):
        for invalid in (0, -1, True, 1.5):
            for constructor, key in [(TxQueue, "wait"), (TxQueue, "capacity"), (RxStream, "gap")]:
                with self.assertRaises(ValueError):
                    constructor(**{key: invalid})


class RecoveryTests(unittest.TestCase):
    def test_all_single_bit_corruptions_then_valid(self):
        for raw in VALID:
            for bit in range(len(raw) * 8):
                bad = bytearray(raw)
                bad[bit // 8] ^= 1 << (bit % 8)
                rx = RxStream()
                rows = rx.feed(0, bytes(bad) + UTF8) + rx.feed(4)
                self.assertEqual(rows, [UTF8], (len(raw), bit))
                self.assertEqual((rx.buffered, rx.discarded), (0, len(raw)))

    def test_mixed_stream_is_independent_of_chunk_boundaries(self):
        from random import Random

        # Without idle gaps even a bad length spanning chunks must resynchronize.
        stream = (b"xGG" + REQUEST_WIRE + LONGEST[:16] + UTF8 + RECEIPT_WIRE
                  + LONGEST + b"GL" + SHORTEST + b"G")
        expected = [REQUEST_WIRE, UTF8, RECEIPT_WIRE, LONGEST, SHORTEST]
        for seed in range(32):
            rng = Random(seed)
            rx = RxStream()
            offset = tick = 0
            frames = []
            while offset < len(stream):
                chunk = stream[offset:offset + rng.randint(1, 80)]
                frames.extend(rx.feed(tick, chunk))
                offset += len(chunk)
                tick += 1
            frames.extend(rx.feed(tick + 4))
            self.assertEqual(frames, expected)
            self.assertEqual(rx.discarded + sum(map(len, frames)), len(stream))
            self.assertEqual(rx.buffered, 0)
            self.assertLessEqual(rx.peak, MAX_LENGTH)

    def test_long_busy_run_accounts_for_every_submission(self):
        q = TxQueue(wait=7, capacity=3)
        submitted = []
        closed = []
        full = 0
        for tick in range(1000):
            raw = encode(replace(decode(REQUEST_WIRE), sequence=tick))
            submitted.append(raw)
            events = q.step(tick, busy=True, submit=raw)
            self.assertLessEqual(q.pending, 3)
            for e in events:
                self.assertIn(e.action, ("timeout", "full"))
                self.assertEqual(e.tick - decode(e.data).sequence, 7 if e.action == "timeout" else 0)
                full += e.action == "full"
                closed.append(e.data)
        remaining = q.step(1010, busy=False)
        self.assertTrue(all(e.action == "timeout" for e in remaining))
        self.assertCountEqual(closed + [e.data for e in remaining], submitted)
        self.assertEqual(full, 571)
        self.assertEqual(q.pending, 0)

    def test_published_replay(self):
        from csv import DictReader
        from io import StringIO
        from simulator.uart_demo import replay

        stream = StringIO()
        replay(stream)
        path = Path(__file__).resolve().parents[1] / "docs/SIM_08_trace.csv"
        self.assertEqual(stream.getvalue(), path.read_text(encoding="utf-8"))
        stream.seek(0)
        rows = list(DictReader(stream))
        self.assertEqual([r["a_events"] for r in rows if r["a_events"]],
                         ["full(3)", "timeout(1)", "timeout(2)", "sent(4)", "sent(5)", "sent(6)"])
        self.assertEqual([r["b_events"] for r in rows], [f"sent({i})" for i in range(101, 111)])
        self.assertEqual([r["rx_sequences"] for r in rows if r["rx_sequences"]],
                         ["11 13 14", "15 16", "17"])
