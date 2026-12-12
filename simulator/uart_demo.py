"""Replay RX corruption and independent TX queues without opening a port."""

import csv
import sys

from .frames import HEADER, MAX_LENGTH, Frame, decode, encode
from .transactions import Command
from .uart import RxStream, TxQueue


def _wire(sequence: int, payload="sample") -> bytes:
    return encode(Frame(1, sequence, 1, Command("node", sequence, payload, 0, 50)))


def replay(stream):
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow("tick input_bytes rx_sequences buffered peak discarded timeouts "
                    "a_busy a_events a_pending b_events".split())
    rx = RxStream(gap=4)
    a = TxQueue(capacity=2, wait=4)
    b = TxQueue()
    damaged = bytearray(_wire(12))
    damaged[-1] ^= 1
    # A valid maximum-length header stalls the short frame behind it until the gap.
    payload_size = MAX_LENGTH - len(_wire(99, "x")) + 1
    prefix = _wire(99, "x" * payload_size)[:HEADER.size]
    chunks = {
        0: b"noiseG",
        1: _wire(11)[1:20],
        2: _wire(11)[20:] + bytes(damaged) + _wire(13) + _wire(14),
        3: prefix + _wire(15),
        7: _wire(16),
        8: _wire(17)[:10],
        9: _wire(17)[10:],
    }
    submit = {0: 1, 1: 2, 2: 3, 6: 4, 7: 5, 8: 6}

    def describe(events):
        return " ".join(f"{e.action}({decode(e.data).sequence})" for e in events)

    for tick in range(10):
        chunk = chunks.get(tick, b"")
        received = rx.feed(tick, chunk)
        busy = tick < 6 or tick == 7
        events_a = a.step(tick, busy=busy, submit=_wire(submit[tick]) if tick in submit else None)
        events_b = b.step(tick, busy=False, submit=_wire(101 + tick))
        writer.writerow([tick, len(chunk), " ".join(str(decode(f).sequence) for f in received),
                         rx.buffered, rx.peak, rx.discarded, rx.timeouts, int(busy),
                         describe(events_a), a.pending, describe(events_b)])


if __name__ == "__main__":
    replay(sys.stdout)
