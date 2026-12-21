"""Logical request/receipt exchanges on a virtual clock, without hardware I/O."""

from dataclasses import dataclass, field
from heapq import heappop, heappush
from typing import Mapping

from .channel import Report, Retry
from .listening import Listener, Route


def _ticks(*values):
    if any(type(v) is not int or v < 0 for v in values):
        raise ValueError("expected nonnegative integer ticks or IDs")


@dataclass(frozen=True)
class Command:
    node: str
    number: int
    payload: str
    issued: int
    expires: int

    def __post_init__(self):
        _ticks(self.number, self.issued, self.expires)
        if not all(isinstance(s, str) and s for s in (self.node, self.payload)):
            raise ValueError("missing node or payload")
        if self.issued >= self.expires:
            raise ValueError("empty validity interval")


@dataclass(frozen=True)
class Receipt:
    command: Command
    executed_at: int


class Ledger:
    """The insertion itself is the simulated effect. Never keyed by gateway."""

    def __init__(self):
        self._receipts: dict[tuple[str, int], Receipt] = {}

    def accept(self, cmd: Command, now: int) -> tuple[str, Receipt | None]:
        _ticks(now)
        if not cmd.issued <= now < cmd.expires:
            return "expired_request", None
        key = cmd.node, cmd.number
        previous = self._receipts.get(key)
        if previous is not None:
            if now < previous.executed_at:
                raise ValueError("cannot replay a ledger before execution")
            if previous.command != cmd:
                return "conflict", None
            return "cached", previous
        receipt = Receipt(cmd, now)
        self._receipts[key] = receipt
        return "execute", receipt


@dataclass(frozen=True)
class Delivery:
    """Additional delays for copies of each leg. Empty means lost."""

    requests: tuple[int, ...] = (0,)
    acks: tuple[int, ...] = (0,)

    def __post_init__(self):
        if not isinstance(self.requests, tuple) or not isinstance(self.acks, tuple):
            raise ValueError("expected tuples of delays")
        _ticks(*self.requests, *self.acks)


@dataclass(frozen=True)
class Step:
    time: int
    attempt: int
    gateway: str | None
    action: str


@dataclass(frozen=True)
class Result:
    status: str
    start: int
    end: int
    receipt: Receipt | None
    trace: tuple[Step, ...]

    @property
    def latency(self) -> int | None:
        return self.end - self.start if self.status == "confirmed" else None

    @property
    def executions(self):
        return sum(s.action == "execute" for s in self.trace)

    @property
    def sent(self):
        return sum(s.action == "send" for s in self.trace)

    @property
    def timeouts(self):
        return sum(s.action == "timeout" for s in self.trace)


# At the same tick expiry wins. A valid ACK beats its timeout.
_EXPIRE, _REQUEST, _ACK, _TIMEOUT, _SEND = range(5)


@dataclass(order=True, frozen=True)
class _Event:
    time: int
    kind: int
    attempt: int
    receipt: Receipt | None = field(default=None, compare=False)


def exchange(cmd: Command, route: Route, *, start: int | None = None, timeout: int = 6,
             retry: Retry = Retry(), plans: tuple[Delivery, ...] = (),
             ledger: Ledger | None = None, node_listener: Listener | None = None,
             gateways: Mapping[str, Listener] | None = None) -> Result:
    """Run one bounded transaction. Late arrivals remain observable after closure."""
    start = cmd.issued if start is None else start
    _ticks(start, timeout)
    if start < cmd.issued or not timeout or route.node != cmd.node:
        raise ValueError("invalid start, timeout or route")
    if start >= cmd.expires:
        return Result("expired", start, start, None, ())
    gateways = {} if gateways is None else gateways
    if route.until < cmd.expires or any(
            radio.until < cmd.expires for radio in (node_listener, *gateways.values())
            if radio is not None):
        raise ValueError("observation must cover the command lifetime")
    if len(plans) > retry.max_retries + 1:
        raise ValueError("more delivery plans than attempts")
    if ledger is None:
        ledger = Ledger()

    # Keep the SIM-03 retry key stable across gateway changes.
    key = Report(cmd.node, cmd.number, start, 1)
    events = [_Event(start, _SEND, 1), _Event(cmd.expires, _EXPIRE, 0)]
    trace = []
    sent: dict[int, tuple[int, str]] = {}
    pending = None
    status = None
    receipt = None
    default = Delivery()

    while events:
        event = heappop(events)
        t, kind, n = event.time, event.kind, event.attempt
        if status is not None and kind not in (_REQUEST, _ACK):
            continue
        if kind == _EXPIRE:
            status = "unknown" if sent else "expired"
            end = t
            trace.append(Step(t, 0, None, "expired"))
            continue

        plan = plans[n - 1] if n <= len(plans) else default
        began, gateway = sent.get(n, (t, None))
        if kind == _SEND:
            gateway, _ = route.lookup(t, t + 1)
            heappush(events, _Event(t + timeout, _TIMEOUT, n))
            if gateway is None:
                trace.append(Step(t, n, None, "no_path"))
                continue
            pending = n
            sent[n] = t, gateway
            trace.append(Step(t, n, gateway, "send"))
            miss = node_listener.miss(t, t + 1) if node_listener else None
            if miss or not plan.requests:
                trace.append(Step(t, n, gateway, "request_" + (miss or "lost")))
            else:
                for delay in plan.requests:
                    heappush(events, _Event(t + 1 + delay, _REQUEST, n))

        elif kind == _REQUEST:
            # A local timeout does not recall a valid request in flight.
            if t >= cmd.expires:
                trace.append(Step(t, n, gateway, "expired_request"))
                continue
            if route.lookup(began, t + 1)[1]:
                trace.append(Step(t, n, gateway, "stale_request"))
                continue
            action, reply = ledger.accept(cmd, t)
            trace.append(Step(t, n, gateway, action))
            if reply is None:
                continue
            radio = gateways.get(gateway)
            miss = radio.miss(t, t + 1) if radio else None
            if miss or not plan.acks:
                trace.append(Step(t, n, gateway, "ack_" + (miss or "lost")))
            else:
                for delay in plan.acks:
                    heappush(events, _Event(t + 1 + delay, _ACK, n, reply))

        elif kind == _ACK:
            if status is not None or n != pending:
                action = "late_ack"
            elif (route.lookup(began, t + 1)[1] or event.receipt is None
                  or event.receipt.command != cmd):
                action = "stale_ack"
            else:
                status = action = "confirmed"
                receipt = event.receipt
                end = t
            trace.append(Step(t, n, gateway, action))

        elif kind == _TIMEOUT:
            if n in sent:
                trace.append(Step(t, n, gateway, "timeout"))
            pending = None
            if n > retry.max_retries:
                status = "unknown" if sent else "not_sent"
                end = t
            else:
                heappush(events, _Event(t + retry.backoff(key, n), _SEND, n + 1))

    return Result(status, start, end, receipt, tuple(trace))
