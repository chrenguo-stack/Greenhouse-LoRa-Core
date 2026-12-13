"""Deterministic uplink simulation for a shared channel with optional receiver schedules."""

from collections import defaultdict, deque
from dataclasses import dataclass
from hashlib import sha256
from heapq import heappop, heappush
from typing import Callable, Iterable


def _nonnegative(*values: int) -> None:
    if any(type(value) is not int or value < 0 for value in values):
        raise ValueError("expected nonnegative integers")


@dataclass(frozen=True)
class Report:
    node: str
    message_id: int
    ready: int
    airtime: int
    uart: int = 0

    def __post_init__(self):
        _nonnegative(self.message_id, self.ready, self.airtime, self.uart)
        if not isinstance(self.node, str) or not self.node or self.airtime == 0:
            raise ValueError("expected a node name and positive airtime")


@dataclass(frozen=True)
class Retry:
    """A positive limit enables synthetic, instantaneous failure feedback."""

    max_retries: int = 0
    delay: int = 0
    jitter: int = 0
    seed: int = 0

    def __post_init__(self):
        _nonnegative(self.max_retries, self.delay, self.jitter, self.seed)

    def backoff(self, report: Report, retry: int) -> int:
        if not retry:
            return 0
        key = f"{self.seed}:{report.message_id}:{retry}:{report.node}"
        offset = int.from_bytes(sha256(key.encode()).digest(), "big") % (self.jitter + 1)
        return self.delay + offset


@dataclass(frozen=True)
class Attempt:
    backoff: int
    start: int
    end: int
    collided: bool
    gateway: str | None = None
    miss: str | None = None

    @property
    def reason(self) -> str:
        return "collision" if self.collided else self.miss or "delivered"


@dataclass(frozen=True)
class Outcome:
    report: Report
    attempts: tuple[Attempt, ...]

    @property
    def delivered(self) -> bool:
        return self.attempts[-1].reason == "delivered"

    @property
    def queued(self) -> int:
        return self.attempts[0].start - self.report.uart - self.report.ready

    @property
    def latency(self) -> int:
        return self.attempts[-1].end - self.report.ready


# Heap order resolves tied timestamps, including retries with zero delay.
_END, _START = range(2)


# Inspect an entire air interval at completion. Return (gateway, reception failure).
Receiver = Callable[[Report, int, int], tuple[str | None, str | None]]


def simulate(reports: Iterable[Report], policy: Retry = Retry(), *,
             receiver: Receiver | None = None) -> list[Outcome]:
    """Drain each node's FIFO. Return one outcome per report in arrival order."""
    ordered = sorted(reports, key=lambda r: (r.ready, r.node, r.message_id))
    queues: dict[str, deque[Report]] = defaultdict(deque)
    history: dict[Report, list[Attempt]] = {}
    seen = set()
    for report in ordered:
        key = report.node, report.message_id
        if key in seen:
            raise ValueError("duplicate message ID for node")
        seen.add(key)
        queues[report.node].append(report)
        history[report] = []

    events: list[tuple[int, int, str, int]] = []
    active: set[str] = set()
    collided: set[str] = set()

    def schedule(node: str, available: int):
        head = queues[node][0]
        wait = policy.backoff(head, len(history[head]))
        start = max(available, head.ready) + wait + head.uart
        heappush(events, (start, _START, node, wait))

    for node in queues:
        schedule(node, 0)

    while events:
        time, kind, node, wait = heappop(events)
        head = queues[node][0]
        if kind == _START:
            # With two or more frames on air, all are already marked.
            if len(active) == 1:
                collided.update(active)
            if active:
                collided.add(node)
            active.add(node)
            heappush(events, (time + head.airtime, _END, node, wait))
            continue

        active.remove(node)
        start = time - head.airtime
        gateway, miss = receiver(head, start, time) if receiver is not None else (None, None)
        attempt = Attempt(wait, start, time, node in collided, gateway, miss)
        collided.discard(node)
        attempts = history[head]
        attempts.append(attempt)
        if attempt.reason == "delivered" or len(attempts) > policy.max_retries:
            queues[node].popleft()
        if queues[node]:
            schedule(node, time)

    return [Outcome(r, tuple(history[r])) for r in ordered]
