"""SIM-11. Bounded per-node admission and paced replay on a shared channel."""

from collections import defaultdict
from dataclasses import dataclass, field
from heapq import heappop, heappush
from typing import Iterable

from .channel import Attempt, Report, Retry
from .listening import Network


@dataclass(frozen=True)
class Limits:
    capacity: int
    wait: int
    slot: int = 0  # Zero selects the unpaced control.

    def __post_init__(self):
        if any(type(v) is not int for v in (self.capacity, self.wait, self.slot)):
            raise ValueError("expected integer limits")
        if self.capacity < 1 or self.wait < 1 or self.slot < 0:
            raise ValueError("invalid limits")


@dataclass(frozen=True)
class Record:
    report: Report
    final: str
    tick: int
    saved: bool
    attempts: tuple[Attempt, ...]
    in_service: bool = False


@dataclass(frozen=True)
class Result:
    rows: list[Record]
    peaks: dict[str, int]

    def count(self, status):
        return sum(row.final == status for row in self.rows)


@dataclass
class _Item:
    report: Report
    saved: bool
    attempts: list[Attempt] = field(default_factory=list)
    eligible: int = 0
    backoff: int = 0

    def record(self, final, tick, in_service=False):
        return Record(self.report, final, tick, self.saved, tuple(self.attempts), in_service)


@dataclass
class _Flight:
    item: _Item
    began: int
    start: int
    end: int
    collided: bool = False
    interrupted: bool = False


class _Queue:
    def __init__(self, limits, index, nodes):
        self.limits = limits
        self.phase = index * limits.slot
        self.period = nodes * limits.slot
        self.waiting: list[_Item] = []
        self.peak = 0

    def admit(self, report, offline, busy):
        removed = None
        if len(self.waiting) + busy == self.limits.capacity:
            oldest = next((i for i, item in enumerate(self.waiting) if item.saved), None)
            if oldest is None:
                return _Item(report, False).record("full", report.ready)
            removed = self.waiting.pop(oldest).record("replaced", report.ready)
        self.waiting.append(_Item(report, offline))
        self.peak = max(self.peak, len(self.waiting) + busy)
        return removed

    def expire(self, now, offline):
        keep = []
        expired = []
        for item in self.waiting:
            deadline = item.report.ready + self.limits.wait
            if deadline <= now:
                expired.append(item.record("timeout", now))
            else:
                item.saved |= offline
                keep.append(item)
        self.waiting = keep
        return expired

    def dispatch(self, now):
        index = next((i for i, item in enumerate(self.waiting) if not item.saved), 0)
        item = self.waiting[index]
        tick = max(now, item.eligible)
        if item.saved and self.period:
            tick += (self.phase - tick) % self.period
        if tick > now:
            return None, tick
        self.waiting.pop(index)
        start = now + item.report.uart
        return _Flight(item, now, start, start + item.report.airtime), None


def _complete(flight, network, retry, queue):
    item = flight.item
    gateway = miss = None
    if network is not None:
        gateway, miss = network(item.report, flight.start, flight.end)
        route = network.routes.get(item.report.node)
        if route:
            selected, change = route.lookup(flight.began, flight.end)
            if change:
                gateway, miss = selected, "changed"
    attempt = Attempt(item.backoff, flight.start, flight.end, flight.collided, gateway, miss)
    item.attempts.append(attempt)
    if attempt.reason == "delivered":
        return item.record("delivered", flight.end)
    if len(item.attempts) > retry.max_retries:
        return item.record("radio_failed", flight.end)
    item.backoff = retry.backoff(item.report, len(item.attempts))
    item.eligible = flight.end + item.backoff
    item.saved |= flight.interrupted
    queue.waiting.append(item)
    queue.waiting.sort(key=lambda x: (x.report.ready, x.report.message_id))
    return None


def replay(reports: Iterable[Report], until: int, limits: Limits, retry: Retry = Retry(),
           *, network: Network | None = None) -> Result:
    """Settle events through 'until'. Admit only reports in [0, until)."""
    if type(until) is not int or until < 1 or (network and network.until < until):
        raise ValueError("invalid observation horizon")
    ordered = sorted(reports, key=lambda r: (r.ready, r.node, r.message_id))
    ids = {(r.node, r.message_id) for r in ordered}
    if len(ids) != len(ordered) or any(r.ready >= until for r in ordered):
        raise ValueError("duplicate ID or arrival outside observation")
    routes = network.routes if network else {}
    names = sorted(routes or {r.node for r in ordered})
    queues = {n: _Queue(limits, i, len(names)) for i, n in enumerate(names)}
    active: dict[str, _Flight] = {}
    events, scheduled = [], set()
    arrivals = defaultdict(list)
    records = {}

    def wake(tick, node):
        event = tick, node
        if tick <= until and event not in scheduled:
            heappush(events, event)
            scheduled.add(event)

    def finish(row):
        if row is None:
            return
        key = row.report.node, row.report.message_id
        if key in records:
            raise ValueError("duplicate disposition", key)
        records[key] = row

    for r in ordered:
        if r.node not in queues:
            raise ValueError("missing route")
        arrivals[r.ready, r.node].append(r)
        wake(r.ready, r.node)
    for node in names:
        wake(until, node)
        if node in routes:
            for tick in routes[node].times:
                wake(tick, node)

    while events:
        now, node = heappop(events)
        scheduled.remove((now, node))
        q = queues[node]
        if node in active and active[node].end == now:
            finish(_complete(active.pop(node), network, retry, q))
        route = routes.get(node)
        offline = bool(route and now < until and route.lookup(now, now + 1)[0] is None)
        if offline and node in active:
            active[node].interrupted = True
        for expired in q.expire(now, offline):
            finish(expired)
        for report in arrivals.pop((now, node), ()):
            finish(q.admit(report, offline, node in active))

        if now == until:
            for item in q.waiting:
                finish(item.record("pending", now))
            if node in active:
                finish(active[node].item.record("pending", now, True))
            continue

        if q.waiting and not offline and node not in active:
            flight, later = q.dispatch(now)
            if flight is None:
                wake(later, node)
            else:
                # The UART portion does not occupy the channel. Each pair of
                # overlapping air intervals is checked at the later dispatch.
                for other in active.values():
                    if flight.start < other.end and other.start < flight.end:
                        flight.collided = other.collided = True
                active[node] = flight
                wake(flight.end, node)
        if q.waiting:
            wake(q.waiting[0].report.ready + limits.wait, node)
        if len(q.waiting) + (node in active) > limits.capacity:
            raise ValueError("capacity exceeded", now, node)

    if records.keys() != ids:
        raise ValueError("unaccounted report")
    return Result([records[r.node, r.message_id] for r in ordered],
                  {n: q.peak for n, q in queues.items()})
