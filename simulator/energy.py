"""Exclusive device states, battery-side energy and steady-load projections."""

from collections import defaultdict
from dataclasses import dataclass
from math import fsum, isfinite
from typing import Iterable, Mapping

from .channel import Outcome
from .listening import Listener


STATES = ("tx", "uart", "idle", "rx", "wake", "sleep")


def _counts(*values):
    if any(type(v) is not int or v < 0 for v in values):
        raise ValueError("expected nonnegative integer counts")


def _quantities(*values):
    if any(type(v) not in (float, int) or not isfinite(v) or v < 0 for v in values):
        raise ValueError("expected finite nonnegative quantities")


def uart_seconds(byte_count: int, baud: int, bits_per_byte: int) -> float:
    """Serialization time for a binary UART including start, parity and stop bits."""
    _counts(byte_count, baud, bits_per_byte)
    if not baud or not bits_per_byte:
        raise ValueError("invalid serial configuration")
    return byte_count * bits_per_byte / baud


@dataclass(frozen=True)
class Reading:
    seconds: Mapping[str, float]
    state_j: Mapping[str, float]
    queue_s: float  # Per-message waiting summed separately, not a power state.

    @property
    def joules(self) -> float:
        return fsum(self.state_j.values())

    @property
    def wh(self) -> float:
        return self.joules / 3600

    @property
    def mean_w(self) -> float:
        return self.joules / fsum(self.seconds.values())


def integrate(until: int, tick_s: float, watts: Mapping[str, float], *,
              queued_ticks: int = 0, **ticks: int) -> Reading:
    """Fill unoccupied ticks with sleep, then integrate one device."""
    _counts(until, queued_ticks, *ticks.values())
    _quantities(tick_s, *watts.values())
    if not until or not tick_s or sum(ticks.values()) > until:
        raise ValueError("invalid or overfull observation interval")
    if set(watts) != set(STATES) or ticks.keys() - set(STATES[:-1]):
        raise ValueError("provide all state powers and only non-sleep tick counts")
    ticks["sleep"] = until - sum(ticks.values())
    seconds = {s: ticks.get(s, 0) * tick_s for s in STATES}
    return Reading(seconds, {s: seconds[s] * watts[s] for s in STATES}, queued_ticks * tick_s)


def gateway(listener: Listener, tick_s: float, watts: Mapping[str, float]) -> Reading:
    return integrate(listener.until, tick_s, watts, rx=listener.listening, wake=listener.waking)


def senders(rows: Iterable[Outcome], until: int, tick_s: float,
            watts: Mapping[str, float]) -> dict[str, Reading]:
    """Validate per-node FIFO timelines before accounting for every attempt."""
    grouped = defaultdict(list)
    for row in rows:
        grouped[row.report.node].append(row)

    result = {}
    for node, batch in grouped.items():
        free = tx = uart = idle = queued = 0
        for row in sorted(batch, key=lambda r: (r.report.ready, r.report.message_id)):
            report = row.report
            if not row.attempts:
                raise ValueError("empty attempt history")
            queued += max(0, free - report.ready)
            free = max(free, report.ready)
            for a in row.attempts:
                _counts(a.backoff, a.start, a.end)
                if (a.start != free + a.backoff + report.uart
                        or a.end - a.start != report.airtime or a.end > until):
                    raise ValueError("inconsistent or truncated sender timeline")
                tx += a.end - a.start
                uart += report.uart
                idle += a.backoff
                free = a.end
        result[node] = integrate(until, tick_s, watts, queued_ticks=queued,
                                 tx=tx, uart=uart, idle=idle)
    return result


@dataclass(frozen=True)
class Supply:
    daily_wh: float
    dark_h: float | None
    panel_w: float | None


def project(mean_w: float, usable_wh: float, sun_h: float, efficiency: float) -> Supply:
    """Steady load only. None means no finite runtime or no finite panel size."""
    _quantities(mean_w, usable_wh, sun_h, efficiency)
    if sun_h > 24 or not 0 < efficiency <= 1:
        raise ValueError("invalid peak-sun hours or charging efficiency")
    daily = 24 * mean_w
    if not mean_w:
        return Supply(0, None, 0)
    return Supply(daily, usable_wh / mean_w, daily / (sun_h * efficiency) if sun_h else None)
