"""SIM-09. Event-driven days with continuous routes and absolute message IDs."""

from bisect import bisect_left
from collections import Counter, deque
from dataclasses import asdict, dataclass
from hashlib import sha256

from .channel import Report, Retry, simulate
from .energy import integrate, senders
from .energy_demo import TICK_S, WATTS
from .frames import REQUEST, Frame, Receiver, decode, encode
from .health import Probe
from .listening import Route
from .transactions import Command, Ledger
from .uart import RxStream, TxQueue


SECOND = round(1 / TICK_S)
MINUTE = 60 * SECOND
DAY = 1440 * MINUTE
FAULTS = (("A", 480 * MINUTE), ("B", 960 * MINUTE))
DOWN = 10 * MINUTE
TOPOLOGIES = ((1, 1), (5, 1), (10, 1), (19, 1), (18, 2))


@dataclass(frozen=True)
class Case:
    nodes: int
    gateways: int
    seed: int
    mode: str

    def __post_init__(self):
        if (self.nodes, self.gateways) not in TOPOLOGIES or self.mode not in ("sync", "stagger"):
            raise ValueError("unknown capacity scenario")

    def names(self):
        return [f"n{i:02d}" for i in range(self.nodes)]


def matrix():
    for n, g in TOPOLOGIES:
        for seed in (7, 23, 61):
            for mode in ("sync", "stagger"):
                yield Case(n, g, seed, mode)


def routes(case, days):
    until = days * DAY
    faults = FAULTS[:case.gateways]
    signals = {"A": -50, "B": -70}
    probes = {0: [Probe(g, 0, signals[g]) for g, _ in faults]}
    for day in range(days):
        for g, tick in faults:
            start = day * DAY + tick
            for t in (start, start + 30 * SECOND):
                probes[t] = [Probe(g, t)]
            probes[start + DOWN] = [Probe(g, start + DOWN, signals[g])]
    return [Route(node, until, probes, ttl=until + 1) for node in case.names()]


def audit_paths(route):
    """Each segment must have exactly one scalar selection or no selection."""
    if (len(route.times) != len(route.gateways) or not route.times
            or route.times[0] != 0 or route.times[-1] >= route.until
            or any(a >= b for a, b in zip(route.times, route.times[1:]))
            or any(g not in (None, "A", "B") for g in route.gateways)):
        raise ValueError("ambiguous route timeline")


def audit_command(node, day, gateways, receiver=None, ledger=None):
    receiver = receiver or Receiver()
    ledger = ledger or Ledger()
    receiver.register(node, REQUEST, 1)
    tick = day * DAY + 60 * MINUTE
    cmd = Command(node, day, "sample", tick, tick + SECOND)
    first = encode(Frame(1, 2 * day, 1, cmd))
    retry = encode(Frame(1, 2 * day + 1, 2, cmd))
    other = "B" if gateways == 2 else "A"
    stream = RxStream(gap=4)
    actions = []
    for i, (gateway, wire) in enumerate((("A", first), (other, first), (other, retry))):
        raw, = stream.feed(tick + i, wire)
        received = receiver.receive(gateway, raw)
        if received is None:
            actions.append("duplicate")
        else:
            action, _ = ledger.accept(received.frame.command, tick + i)
            actions.append(action)
    if actions != ["execute", "duplicate", "cached"]:
        raise ValueError("unexpected execution history", node, day, actions)
    return actions.count("execute")


@dataclass
class Batch:
    reports: list[Report]
    drops: dict
    peak: dict
    offsets: dict


def workload(case, day):
    batch = Batch([], {}, {}, {})
    for i, node in enumerate(case.names()):
        offset = 2 * SECOND
        if case.mode == "stagger":
            offset += i * 48 * SECOND // case.nodes
        batch.offsets[node] = offset
        batch.drops[node] = {}
        queue = TxQueue(capacity=2, wait=90 * SECOND)
        peak = 0
        for minute in range(1440):
            mid = day * 1440 + minute
            ready = minute * MINUTE + offset
            if not 720 <= minute <= 722:
                # An empty, ready UART immediately hands off the report.
                batch.reports.append(Report(node, mid, ready, 4, 2))
                continue
            issued = day * DAY + ready
            cmd = Command(node, mid, "sample01", issued, issued + 90 * SECOND)
            data = encode(Frame(1, mid, 1, cmd))
            for event in queue.step(ready, busy=True, submit=data):
                batch.drops[node][decode(event.data).sequence] = event.action
            peak = max(peak, queue.pending)
        release = 720 * MINUTE + offset + 125 * SECOND
        for tick in (release, release + 1):
            for event in queue.step(tick, busy=False):
                mid = decode(event.data).sequence
                if event.action == "sent":
                    batch.reports.append(Report(node, mid, tick, 4, 2))
                else:
                    batch.drops[node][mid] = event.action
        if queue.pending:
            raise ValueError("undrained UART")
        batch.peak[node] = peak
    return batch


def channel_day(case, day, paths, reports):
    attempts = Counter()
    failures = dict(FAULTS[:case.gateways])

    def receive(report, start, end):
        g, miss = paths[report.node].lookup(day * DAY + start, day * DAY + end)
        attempts[report] += 1
        if miss:
            return g, miss
        if start < failures[g] + DOWN and end > failures[g]:
            return g, "offline"
        key = f"{case.seed}:{report.node}:{report.message_id}:{attempts[report]}"
        erased = int.from_bytes(sha256(key.encode()).digest()[:2], "big") % 100 == 0
        return g, "erased" if erased else None

    return simulate(reports, Retry(2, 4, 127, case.seed), receiver=receive)


@dataclass
class Result:
    summary: dict
    nodes: list[dict]
    outages: list[dict]
    trace: list[dict]


MISSES = ("collision", "no_path", "offline", "changed", "erased")


def metrics(counts, latencies):
    generated = counts["generated"]
    delivered = counts["delivered"]
    attempts = generated - counts["timeout"] - counts["full"] + counts["retries"]
    if (delivered + sum(counts[m] for m in MISSES) != attempts
            or sum(latencies.values()) != delivered):
        raise ValueError("attempt imbalance")
    result = {key: counts[key] for key in ("generated", "delivered", "timeout", "full",
                                           "retries", *MISSES, "executions")}
    result.update(dropped=generated - delivered, delivery_pct=round(100 * delivered / generated, 6))
    for p in (50, 95, 99):
        rank = (delivered * p + 99) // 100
        value = None
        for latency in sorted(latencies):
            rank -= latencies[latency]
            if rank <= 0:
                value = round(latency * TICK_S * 1000)
                break
        result[f"p{p}_ms"] = value
    return result


def outage_rows(case, day, route, successes):
    for gateway, tick in FAULTS[:case.gateways]:
        start = day * DAY + tick
        end = start + DOWN
        # Clip actual route intervals to the injected outage.
        gaps = [(max(a, start), min(b, end)) for a, b, g in
                zip(route.times, route.times[1:] + [route.until], route.gateways)
                if g is None and a < end and b > start]
        i = bisect_left(successes, start)
        yield dict(node=route.node, gateway=gateway, start_s=start // SECOND,
                   end_s=end // SECOND, selected_after_30s=route.lookup(
                       start + 30 * SECOND, start + 30 * SECOND + 1)[0],
                   no_path_s=sum(b - a for a, b in gaps) / SECOND,
                   no_path_intervals_ticks=" ".join(f"{a}-{b}" for a, b in gaps),
                   recovery_s=(successes[i] - start) / SECOND if i < len(successes) else None)


def record_day(case, day, batch, rows, paths, counts, latency, last, peaks, trace_node):
    energy = senders(rows, DAY, TICK_S, WATTS)  # Also rejects unfinished service at midnight.
    histories = {n: {} for n in paths}
    for row in rows:
        node, mid = row.report.node, row.report.message_id
        if mid in histories[node] or mid in batch.drops[node] or not 1 <= len(row.attempts) <= 3:
            raise ValueError("invalid report history", node, mid)
        histories[node][mid] = row

    outages, trace = [], []
    for node, path in paths.items():
        c = counts[node]
        c["wh"] += energy[node].wh
        peaks[node] = max(peaks[node], batch.peak[node])
        successes = []
        pending = deque()
        history = histories[node]
        if len(history) + len(batch.drops[node]) != 1440:
            raise ValueError("missing or extra reports", node, day)
        for minute in range(1440):
            mid = day * 1440 + minute
            ready = mid * MINUTE + batch.offsets[node]
            c["generated"] += 1
            row = history.get(mid)
            if row is None:
                status = batch.drops[node][mid]
                c[status] += 1
            else:
                # FIFO completion times are ordered. Include service in the radio depth.
                while pending and pending[0] <= row.report.ready:
                    pending.popleft()
                pending.append(row.attempts[-1].end)
                c["radio_peak"] = max(c["radio_peak"], len(pending))
                status = row.attempts[-1].reason
                c["retries"] += len(row.attempts) - 1
                for attempt in row.attempts:
                    c[attempt.reason] += 1
                if row.delivered:
                    end = day * DAY + row.attempts[-1].end
                    successes.append(end)
                    latency[node][end - ready] += 1
                    c["gap"] = max(c["gap"], end - last[node])
                    last[node] = end
            if node == trace_node:
                detail = " ".join(f"{day * DAY + a.start}-{day * DAY + a.end}/"
                                  f"{a.gateway or '-'}/{a.reason}" for a in row.attempts) if row else ""
                trace.append(dict(node=node, message_id=mid, ready_tick=ready,
                                  handoff_tick=day * DAY + row.report.ready if row else None,
                                  attempts=detail, final=status))
        outages.extend(outage_rows(case, day, path, successes))
    return outages, trace


def run(case, days=1, trace_node=None):
    if type(days) is not int or not 1 <= days <= 30:
        raise ValueError("expected 1 to 30 virtual days")
    paths = {r.node: r for r in routes(case, days)}
    for path in paths.values():
        audit_paths(path)
    if trace_node is not None and trace_node not in paths:
        raise ValueError("unknown trace node")
    counts = {n: Counter() for n in paths}
    latency = {n: Counter() for n in paths}
    last, peaks = Counter(), Counter()
    receiver, ledger = Receiver(), Ledger()
    params = dict(**asdict(case), days=days)
    outages, trace = [], []
    for day in range(days):
        for node in paths:
            counts[node]["executions"] += audit_command(node, day, case.gateways, receiver, ledger)
        batch = workload(case, day)
        rows = channel_day(case, day, paths, batch.reports)
        faults, detail = record_day(case, day, batch, rows, paths, counts, latency,
                                    last, peaks, trace_node)
        outages.extend({**params, **f} for f in faults)
        trace.extend({**params, **t} for t in detail)
        del rows, batch

    nodes = []
    for node, c in counts.items():
        gap = max(c["gap"], days * DAY - last[node])
        nodes.append(dict(**params, node=node, **metrics(c, latency[node]),
                          queue_peak=peaks[node], radio_peak=c["radio_peak"],
                          max_gap_s=gap / SECOND, wh=round(c["wh"], 9)))
    total = sum(counts.values(), Counter())
    if total["executions"] != days * case.nodes or total["generated"] != days * case.nodes * 1440:
        raise ValueError("incomplete replay")
    gateway_wh = integrate(DAY, TICK_S, WATTS, rx=DAY - DOWN).wh * case.gateways * days
    summary = dict(**params, **metrics(total, sum(latency.values(), Counter())),
                   queue_peak=max(peaks.values()), radio_peak=max(c["radio_peak"] for c in counts.values()),
                   max_gap_s=max(n["max_gap_s"] for n in nodes),
                   sender_wh=round(total["wh"], 9), gateway_wh=round(gateway_wh, 9))
    return Result(summary, nodes, outages, trace)
