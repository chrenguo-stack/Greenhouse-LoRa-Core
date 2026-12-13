"""Replay one logical command through two gateways and a sender restart."""

import csv
import sys
from dataclasses import replace

from .frames import REQUEST, RECEIPT, Frame, FrameError, Receiver, encode
from .transactions import Command, Ledger


def replay(stream):
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow("tick gateway kind session sequence attempt outcome executed_at".split())
    receiver = Receiver()
    receiver.register("node", REQUEST, 1)
    receiver.register("node", RECEIPT, 1)
    ledger = Ledger()

    def forward(tick, gateway, frame):
        raw = encode(frame)
        reply = None
        try:
            received = receiver.receive(gateway, raw)
        except FrameError as error:
            outcome = f"reject_{error}"
        else:
            if received is None:
                outcome = "duplicate"
            elif received.frame.kind == REQUEST:
                outcome, reply = ledger.accept(received.frame.message, tick)
            else:
                outcome, reply = "receipt_delivered", received.frame.message
        writer.writerow([tick, gateway, "request" if frame.kind == REQUEST else "receipt",
                         frame.session, frame.sequence, frame.attempt, outcome,
                         reply.executed_at if reply else None])
        return reply

    first = Frame(1, 100, 1, Command("node", 7, "sample", 6, 26))
    forward(7, "A", first)
    forward(8, "B", first)
    # The initial response was lost. A retry is a new datagram.
    retry = replace(first, sequence=101, attempt=2)
    cached = forward(14, "B", retry)
    reply = Frame(1, 0, retry.attempt, cached)
    forward(15, "B", reply)
    forward(16, "A", reply)

    restarted = Frame(2, 0, 1, Command("node", 8, "sample", 17, 30))
    forward(18, "B", restarted)
    receiver.register("node", REQUEST, 2)
    forward(19, "B", restarted)
    forward(20, "A", retry)
    forward(21, "A", restarted)


if __name__ == "__main__":
    replay(sys.stdout)
