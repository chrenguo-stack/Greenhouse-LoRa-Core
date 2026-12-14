"""Independent Q-V1.0 write accounting from admitted jobs and observed completions."""
from collections import Counter
from math import ceil
from mixed import DAY, MINUTE, SECOND, WATTS, check


def account(mode, rows, starts, samples, controls):
    # Five items, n00. Include the 32-byte anchor in each commit.
    events = [[] for _ in range(10)]
    node_bytes, node_ops = Counter(), Counter()
    totals, sizes = Counter(), Counter()
    traffic = Counter()
    delay = 1 if mode < 10 else 2
    wire_control = (26 if mode >= 12 else 28) * (1 + mode % 2)
    for (node, kind, i), (status, when, _, effects) in rows.items():
        attempts = starts[node, kind, i]
        traffic[node, kind] += len(attempts)
        if kind == "S":
            check(status == "delivered", "incomplete S1 accounting")
            issued = i*MINUTE + (2+5*node)*SECOND
            # Same-tick retirement precedes new admissions in the replay.
            events[node].extend(((issued, 1, i), (when, -1, i)))
            continue
        if status == "expired":
            check(not attempts and not effects, "offline write")
            continue
        check(effects == 1 and len(attempts) in (1,2), "missing execution")
        for index, (start, _) in enumerate(attempts):
            # At most one command per node per minute, 10 s TTL. Prior results
            # have expired when a new ID reaches the durable clock step.
            count = 1 if index else 3
            end = start + wire_control + count*delay
            if index+1 == len(attempts):
                check(when == end, "wrong control completion", node, i)
            name = "retry" if index else "control"
            size = 199 if index else 145 + 2*199
            totals[name] += count
            sizes[name] += size
            node_bytes[node] += size
            node_ops[node] += count

    for node, timeline in enumerate(events):
        pending, history = set(), set()
        for _, delta, i in sorted(timeline):
            if delta > 0:
                pending.add(i)
                check(len(pending) <= 12 and i-min(pending) < 64, "S1 sender overflow")
                operation = "enqueue"
            else:
                pending.remove(i)
                check(i not in history and i > max(history, default=i)-64, "stale receiver")
                history.add(i)
                floor = max(history)-63
                history = {n for n in history if n >= floor}
                totals["receive"] += 1
                sizes["receive"] += 77 + 65*len(history)
                operation = "confirm"
            size = 77 + 65*len(pending)
            totals[operation] += 1
            sizes[operation] += size
            node_bytes[node] += size
            node_ops[node] += 1
        check(not pending, "unconfirmed", node)

    check(totals == dict(enqueue=43200, receive=43200, confirm=43200,
                         control=3*8580, retry=274), "write count", totals)
    check(sum(node_ops.values()) == 2*samples["delivered"] + 3*controls["effects"] +
          controls["retries"], "endpoint attribution")
    check(sum(node_bytes.values()) + sizes["receive"] == sum(sizes.values()), "byte balance")
    check(sizes["enqueue"] - sizes["confirm"] == 65*43200, "queue snapshot balance")
    print("writes", mode, dict(totals), "bytes", dict(sizes), "sum", sum(sizes.values()))
    print("node", mode, "max_ops", max(node_ops.values()), "max_bytes", max(node_bytes.values()),
          "gateway_bytes", sizes["receive"])
    # A sizing sensitivity, not device characteristics. Three days repeated 365 times.
    for role, size in (("node", max(node_bytes.values())), ("receiver", sizes["receive"])):
        blocks = [ceil(size*365*amp/(4096*10000*0.8)) for amp in (1,4,16)]
        print("wear", mode, role, "4KiB blocks", blocks)
    print("energy", mode, "extra mWh/day at 330 mW",
          round(max(node_ops.values())*delay*330/(SECOND*3600*3), 4))

    # Contrast two wake assumptions. Include radio retries and all local commits.
    # The scheduler's shared busy interval alone cannot determine listening power.
    for wake_all in (False, True):
        daily = []
        for node in range(10):
            s, c = traffic[node, "S"], traffic[node, "C"]
            factor = 1 + mode % 2
            uart_s, uart_c = (2,1) if mode >= 12 else (3,2)
            ticks = dict(tx=(18*s + 12*c)*factor, rx=12*c*factor,
                         uart=(uart_s*s + 2*uart_c*c)*factor,
                         wake=2*SECOND*(4320 if wake_all else 864),
                         storage=node_ops[node]*delay)
            ticks["sleep"] = 3*DAY - sum(ticks.values())
            check(min(ticks.values()) >= 0 and sum(ticks.values()) == 3*DAY, "energy states")
            watts = dict(WATTS, storage=0.33)
            daily.append(sum(watts[k]*t for k,t in ticks.items())/(SECOND*3600*3))
        print("daily Wh", mode, "all" if wake_all else "addressed", min(daily), max(daily))
