"""Per-node virtual clock. Submit all observations for a tick in one step."""

from dataclasses import dataclass

from .selection import select_gateway


@dataclass(frozen=True)
class Probe:
    gateway: str
    round_id: int
    signal: int | None = None  # None means a scheduled probe timed out.

    def __post_init__(self):
        if not isinstance(self.gateway, str) or not self.gateway:
            raise ValueError("missing gateway")
        if type(self.round_id) is not int or self.round_id < 0:
            raise ValueError("invalid round")
        if self.signal is not None and type(self.signal) is not int:
            raise ValueError("expected integer dBm")


@dataclass(frozen=True)
class Snapshot:
    time: int
    eligible: tuple[str, ...]
    active: str | None
    reason: str


@dataclass
class _Link:
    last_round: int = -1
    misses: int = 0
    signal: int | None = None
    expires: int | None = None

    def clear(self):
        # Retain the round watermark even while disconnected.
        self.signal = self.expires = None


class Monitor:
    def __init__(self, node: str, *, window=5, ttl=12, failures=2, tolerance_db=3):
        select_gateway(node, {}, tolerance_db=tolerance_db)
        if any(type(x) is not int or x < 1 for x in (window, ttl, failures)):
            raise ValueError("expected positive integer thresholds")
        self.node = node
        self.window = window
        self.ttl = ttl
        self.failures = failures
        self.tolerance_db = tolerance_db
        self._time = -1
        self._active = None
        self._links: dict[str, _Link] = {}

    def _observe(self, time, probe):
        link = self._links.setdefault(probe.gateway, _Link())
        if probe.round_id <= link.last_round:
            return
        link.last_round = probe.round_id
        if probe.signal is None:
            link.misses += 1
            if link.misses >= self.failures:
                link.clear()
        else:
            link.signal = probe.signal
            link.expires = time + self.ttl
            link.misses = 0

    def _snapshot(self, time, *, discovering=False):
        candidates = {}
        for name, link in self._links.items():
            if link.expires is not None and link.expires <= time:
                link.clear()
            if link.signal is not None:
                candidates[name] = link.signal

        previous = self._active
        if discovering:
            reason = "discovering"
        else:
            self._active = select_gateway(self.node, candidates, previous, self.tolerance_db)
            if previous == self._active:
                reason = "hold" if previous else "empty"
            elif previous is None:
                reason = "selected"
            else:
                reason = "failover" if self._active else "lost"
        return Snapshot(time, tuple(sorted(candidates)), self._active, reason)

    def step(self, time: int, *probes: Probe) -> list[Snapshot]:
        """Return timer transitions since the last call and the current snapshot."""
        if type(time) is not int or time <= self._time:
            raise ValueError("ticks must be strictly increasing nonnegative integers")
        if not all(isinstance(p, Probe) for p in probes):
            raise ValueError("expected Probe instances")

        timers = {link.expires for link in self._links.values()
                  if link.expires is not None and link.expires < time}
        closing = self._time < self.window <= time
        if closing:
            timers.add(self.window)
        rows = [self._snapshot(t, discovering=t < self.window) for t in sorted(timers)]
        self._time = time
        if closing and time == self.window and not probes:
            return rows

        # Same round: prefer success, then strongest reading. Later ticks
        # cannot change an already settled round.
        def order(p):
            return p.gateway, p.round_id, p.signal is None, -(p.signal or 0)

        for probe in sorted(probes, key=order):
            self._observe(time, probe)
        rows.append(self._snapshot(time, discovering=time < self.window))
        return rows
