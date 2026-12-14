"""SIM-08 byte stream and non-blocking AUX gate on a virtual clock."""

from collections import deque
from dataclasses import dataclass

from .frames import (HEADER, MAGIC, MAX_LENGTH, MIN_LENGTH, RECEIPT, REQUEST,
                     VERSION, FrameError, decode)


def _positive(value: int) -> int:
    if type(value) is not int or value <= 0:
        raise ValueError("expected a positive integer limit")
    return value


class RxStream:
    """One parser per input stream. Return complete SIM-07 datagrams in order."""

    def __init__(self, *, gap: int = 4):
        self._gap = _positive(gap)
        self._clock = -1
        self._last_byte = -1
        self._buffer = bytearray()
        self.peak = 0
        self.discarded = 0
        self.timeouts = 0

    @property
    def buffered(self) -> int:
        return len(self._buffer)

    def feed(self, tick: int, data: bytes = b"") -> list[bytes]:
        """At the gap deadline, finish scanning old bytes before consuming new ones."""
        if type(tick) is not int or tick < 0 or tick < self._clock or not isinstance(data, bytes):
            raise ValueError("expected monotone ticks and bytes")
        self._clock = tick
        frames = []
        if self._buffer and tick - self._last_byte >= self._gap:
            self.timeouts += 1
            self._scan(frames, final=True)
        if data:
            self._last_byte = tick
        for byte in data:
            self._buffer.append(byte)
            self.peak = max(self.peak, self.buffered)
            self._scan(frames, final=False)
        return frames

    def _discard(self, count: int):
        del self._buffer[:count]
        self.discarded += count

    def _scan(self, frames: list[bytes], *, final: bool):
        buf = self._buffer
        while buf:
            pos = buf.find(MAGIC)
            if pos == -1:
                keep = 1 if not final and buf.endswith(MAGIC[:1]) else 0
                self._discard(len(buf) - keep)
                return
            if pos:
                self._discard(pos)
            if len(buf) < HEADER.size:
                if final:
                    self._discard(len(buf))
                return

            _, version, kind, size, *_ = HEADER.unpack_from(buf)
            if version != VERSION or kind not in (REQUEST, RECEIPT) or not MIN_LENGTH <= size <= MAX_LENGTH:
                self._discard(1)
                continue
            if len(buf) < size:
                if not final:
                    return
                # The declared size may have hidden a complete second frame.
                self._discard(1)
                continue

            raw = bytes(buf[:size])
            try:
                decode(raw)
            except FrameError:
                # Never trust a rejected length to locate the next boundary.
                self._discard(1)
                continue
            frames.append(raw)
            del buf[:size]


@dataclass(frozen=True)
class TxEvent:
    tick: int
    action: str
    data: bytes


class TxQueue:
    """One independent FIFO. 'sent' only denotes handoff to the local UART."""

    def __init__(self, *, capacity: int = 4, wait: int = 5):
        self._capacity = _positive(capacity)
        self._wait = _positive(wait)
        self._clock = -1
        self._queue: deque[tuple[int, bytes]] = deque()

    @property
    def pending(self) -> int:
        return len(self._queue)

    def step(self, tick: int, *, busy: bool, submit: bytes | None = None) -> list[TxEvent]:
        """Expire old work first, then release at most one frame if AUX is ready."""
        if type(tick) is not int or tick <= self._clock or type(busy) is not bool:
            raise ValueError("expected increasing ticks and a boolean busy indication")
        if submit is not None:
            decode(submit)
        self._clock = tick
        events = []
        while self._queue and self._queue[0][0] <= tick:
            deadline, data = self._queue.popleft()
            events.append(TxEvent(deadline, "timeout", data))

        if not busy and self._queue:
            _, data = self._queue.popleft()
            events.append(TxEvent(tick, "sent", data))
        elif not busy and submit is not None:
            return events + [TxEvent(tick, "sent", submit)]

        if submit is not None:
            if self.pending == self._capacity:
                events.append(TxEvent(tick, "full", submit))
            else:
                self._queue.append((tick + self._wait, submit))
        return events
