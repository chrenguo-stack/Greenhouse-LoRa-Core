"""Bounded receive windows and per-node routes on the shared virtual clock."""

from bisect import bisect_right
from typing import Iterable, Mapping

from .channel import Outcome, Report
from .health import Monitor, Probe


def _check_time(*times):
    if any(type(t) is not int or t < 0 for t in times):
        raise ValueError("expected nonnegative integer ticks")


class Listener:
    """Index READY intervals once, including partial periods at the horizon."""

    def __init__(self, until: int, *, period: int | None = None, width: int | None = None,
                 offsets=(0,), wake=0):
        period = until if period is None else period
        width = period if width is None else width
        offsets = tuple(offsets)
        _check_time(until, period, width, wake, *offsets)
        if not until or not period or not offsets or wake > width or max(offsets) + width > period:
            raise ValueError("invalid listening schedule")

        self.until = until
        self.waking = self.listening = 0
        self._windows: list[tuple[int, int]] = []
        self._wakes: list[tuple[int, int]] = []
        for i, base in enumerate(range(0, until, period)):
            start = base + offsets[i % len(offsets)]
            if start >= until:
                break
            ready = min(until, start + wake)
            close = min(until, start + width)
            if start < ready:
                self._wakes.append((start, ready))
                self.waking += ready - start
            if ready < close:
                self.listening += close - ready
                if self._windows and self._windows[-1][1] == ready:
                    ready = self._windows.pop()[0]
                self._windows.append((ready, close))

    def miss(self, start: int, end: int) -> str | None:
        _check_time(start, end)
        if not start < end <= self.until:
            raise ValueError("frame outside observation interval")
        i = bisect_right(self._windows, start, key=lambda w: w[0]) - 1
        if i >= 0 and start < self._windows[i][1]:
            return None if end <= self._windows[i][1] else "cutoff"
        i = bisect_right(self._wakes, start, key=lambda w: w[0]) - 1
        return "waking" if i >= 0 and start < self._wakes[i][1] else "sleep"


class Route:
    """Replay scheduled probe evidence independently of ordinary uplinks."""

    def __init__(self, node: str, until: int, probes: Mapping[int, Iterable[Probe]], **options):
        _check_time(until, *probes)
        if not until or any(t >= until for t in probes):
            raise ValueError("probe outside observation interval")
        self.node = node
        self.until = until
        monitor = Monitor(node, **options)
        # Advance through unobserved expiries. At discovery close the final
        # snapshot, after all observations, governs a frame starting there.
        snapshots = {}
        for t in [*sorted(probes), until]:
            for row in monitor.step(t, *probes.get(t, ())):
                if row.time < until:
                    snapshots[row.time] = row.active
        self.times = [0]
        self.gateways: list[str | None] = [None]
        for t, name in snapshots.items():
            if name != self.gateways[-1]:
                self.times.append(t)
                self.gateways.append(name)

    def lookup(self, start: int, end: int) -> tuple[str | None, str | None]:
        _check_time(start, end)
        if not start < end <= self.until:
            raise ValueError("frame outside observation interval")
        i = bisect_right(self.times, start) - 1
        gateway = self.gateways[i]
        if gateway is None:
            return None, "no_path"
        if i + 1 < len(self.times) and self.times[i + 1] < end:
            return gateway, "changed"
        return gateway, None

    def recoveries(self, rows: Iterable[Outcome]) -> list[tuple[int, int | None]]:
        """Return loss and first delivered frame end, coalescing ongoing outages."""
        delivered = sorted(r.attempts[-1].end for r in rows
                           if r.report.node == self.node and r.delivered)
        result = []
        recovered_at = 0
        for loss, previous in zip(self.times[1:], self.gateways):
            if previous is None or loss < recovered_at:
                continue
            # A frame ending at the transition still belongs to the old path.
            index = bisect_right(delivered, loss)
            if index == len(delivered):
                result.append((loss, None))
                break
            recovered_at = delivered[index]
            result.append((loss, recovered_at))
        return result


class Network:
    """Resolve a fixed gateway or explicit, per-node paths for simulate()."""

    def __init__(self, listeners: Mapping[str, Listener], routes: Iterable[Route] = ()):
        if not listeners or any(not isinstance(k, str) or not k for k in listeners):
            raise ValueError("expected named gateways")
        self.listeners = dict(listeners)
        self.until = next(iter(listeners.values())).until
        if any(r.until != self.until for r in listeners.values()):
            raise ValueError("inconsistent observation intervals")
        self.routes = {}
        for route in routes:
            if route.node in self.routes or route.until != self.until:
                raise ValueError("duplicate or incompatible route")
            if any(g is not None and g not in listeners for g in route.gateways):
                raise ValueError("missing listener")
            self.routes[route.node] = route
        if not self.routes and len(listeners) != 1:
            raise ValueError("multiple gateways require explicit routes")

    def __call__(self, report: Report, start: int, end: int) -> tuple[str | None, str | None]:
        if end > self.until:
            raise ValueError("extend the observation interval to include all attempts")
        if self.routes:
            if report.node not in self.routes:
                raise ValueError("missing node route")
            gateway, miss = self.routes[report.node].lookup(start, end)
            if miss:
                return gateway, miss
        else:
            gateway = next(iter(self.listeners))
        return gateway, self.listeners[gateway].miss(start, end)
