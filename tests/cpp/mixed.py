"""DESIGN-05: independent per-key audit of the host replay executable."""
from collections import Counter, defaultdict
import csv
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from simulator.capacity import Case, DAY, MINUTE, SECOND, workload
from simulator.energy_demo import WATTS
from design_budgets import replay


def check(ok, *context):
    if not ok:
        raise AssertionError(context)


def wake_ticks(mode):
    return {16:40,17:40,18:80,19:80}.get(mode,20)


def rank(values, p):
    return sorted(values)[(len(values)*p+99)//100-1] if values else "-"


def job(t, kind, i, life=40, lost=0, node=0):
    return (t, kind, node, i, life, lost)


def route(t, mask):
    return (t, "P", 0, mask, 0, 0)


def busy(t, end):
    return (t, "B", 0, end, 0, 0)


def run(name, events, end, nodes=1, cap=4, slot=0, timed=False, recovery=None,
        local=(), burst=2, sampled=None, spans=None, layout=None, probes=None):
    events = sorted(events, key=lambda e: (e[0], "FAPBHCS".index(e[1]), e[2], e[3]))
    issued = {}
    for event in events:
        t, k, n, i, life, lost = event
        if k in "CS":
            key = (n, k, i)
            check(key not in issued and t < end, name, event)
            issued[key] = (t, life, lost)
    check(not set(local).intersection(issued) and len(set(local)) == len(local), name, "UART")
    lines = [f"{nodes} {end} {cap} {slot} {int(timed)} {burst}"]
    origins = sampled or {}
    for event in events:
        t, k, n, i, _, _ = event
        lines.append(" ".join(map(str, (*event, origins.get((n,k,i), t)))))
    args = [sys.argv[1]] + (["measure"] if "measure" in sys.argv[3:] else [])
    if layout is not None:
        check(len(args) == 1 and len(layout) == nodes and timed in (15,24,25), "layout")
        args.extend(["items","".join(map(str,layout))])
    data = subprocess.check_output(args, input="\n".join(lines)+"\n", text=True)
    starts, rows, peaks = defaultdict(list), {}, Counter()
    free = occupied = 0
    last_saved_slot = None
    stats = None
    attempts_by_node = Counter()
    active_route = 1
    def observations():
        misses = [0,0]
        valid = 3
        # Initial discovery began five ticks before the workload.
        last = [-5,-5]
        probes = [(e[0],e[3],e[1]) for e in events if e[1] in "AP"]
        for t, mask, kind in probes + [(end+1,None,None)]:
            if timed < 14:
                if mask is not None:
                    yield t, mask
                continue
            for expiry in sorted({v+125*SECOND for v in last if v is not None}):
                if expiry >= t:
                    break
                for n in (0,1):
                    if last[n] == expiry-125*SECOND:
                        valid &= ~(1 << n)
                        last[n] = None
                yield expiry, valid
            if mask is None:
                break
            for n in (0,1):
                bit = 1 << n
                if kind == "A" and n == 1:
                    if last[n] is not None and t-last[n] >= 125*SECOND:
                        valid &= ~bit
                        last[n] = None
                    continue
                if mask & bit:
                    misses[n] = 0
                    last[n] = t
                    valid |= bit
                else:
                    misses[n] += 1
                    if last[n] is not None and t-last[n] >= 125*SECOND:
                        last[n] = None
                    if misses[n] >= 2 or last[n] is None:
                        valid &= ~bit
            yield t, valid

    routes = observations()
    change = next(routes, None)
    for line in data.splitlines():
        fields = line.split()
        if fields[0] == "H":
            at,node,width = map(int,fields[1:])
            check(probes is not None and free <= at and at+width <= end, "overlap",line)
            probes.append((at,node,width))
            free = at+width
            continue
        if fields[0] == "G":
            check(timed >= 14 and change and change[0] == int(fields[1]), "probe time", line)
            mask = change[1]
            if not (mask & active_route):
                active_route = mask & -mask
            check(int(fields[2]) == active_route, "wrong grant", line)
            change = next(routes, None)
            continue
        if fields[0] == "M":
            stats = list(map(int, fields[1:]))
            continue
        op, n, kind, i, *values = fields
        key = int(n), kind, int(i)
        check(key in issued and key not in rows, name, "unexpected key", line)
        t, life, lost = issued[key]
        if op == "S":
            now, duration, gateway, saved, size = map(int, values)
            check(free <= now < t+life and t <= now and gateway in (1, 2), name, key, line, free)
            while timed < 14 and change and change[0] <= now:
                mask = change[1]
                if not (mask & active_route):
                    active_route = mask & -mask
                change = next(routes, None)
            check(gateway == active_route, name, line, active_route)
            attempts_by_node[int(n),kind] += 1
            control_size = 84 if timed >= 4 else 68
            sample_size = 128 if layout is None else 83+9*layout[int(n)]
            check(size == (control_size if kind == "C" else sample_size), name, line)
            want = ((size+23)//24+2)*(2 if kind == "C" else 1) if timed else (4 if kind == "C" else 6)
            if timed >= 2:
                uart = 144 if timed == 23 else 96 if timed >= 12 else 48 if timed >= 6 else 24
                prefix = 3 if timed >= 14 else 0
                phases = (size+prefix+uart-1)//uart + (2*size+14)//15
                want = phases*(2 if kind == "C" else 1)*(1 + timed%2)
            if timed >= 8:
                delay = 1 if timed in (8,9) else 2
                prior = len(starts[key])
                if kind == "S":
                    check(now >= t+delay, name, "uncommitted sample", key)
                    if timed >= 24:
                        want += ((18+3+uart-1)//uart + (18*8*SECOND+2399)//2400)*(1+timed%2)+4
                    want += 2*delay if prior >= lost else (delay if timed >= 24 else 0)
                else:
                    if timed >= 14:
                        want += 3*delay + wake_ticks(timed)
                    else:
                        want += delay if prior else 3*delay
            check(duration == want, name, line)
            if saved and slot:
                check(now//slot % nodes == int(n), name, line)
                check(now//slot != last_saved_slot if timed >= 24 else now%slot == 0, name, line)
                last_saved_slot = now//slot
            free = now + duration
            if spans is not None:
                spans.append((now,free))
            occupied += min(end, free) - now
            starts[key].append((now, gateway))
            continue
        check(op == "R", name, line)
        outcome, when, saved, effects, peak = values
        when, saved, effects, peak = map(int, (when, saved, effects, peak))
        check(t <= when <= end and effects in (0, 1) and peak <= (2 if kind == "C" else cap),
              name, line)
        peaks[kind] = max(peaks[kind], peak)
        attempts = len(starts[key])
        check(attempts <= (2 if kind == "C" else 3), name, key, starts[key])
        valid = {"delivered", "full", "expired", "pending"}
        valid.update({"unknown"} if kind == "C" else {"replaced", "failed"})
        check(outcome in valid and (kind == "C" or not effects), name, line)
        if outcome == "delivered":
            check(attempts > lost and (kind == "S" or (effects == 1 and when < t+life)),
                  name, line)
        if outcome == "pending":
            check(when == end, name, line)
        if outcome == "unknown":
            check(attempts > 0, name, line)
        if outcome == "full":
            check(not attempts, name, line)
        if outcome == "expired":
            check(when == t+life, name, line)
        rows[key] = (outcome, when, saved, effects)
    check(timed < 14 or change is None, "unprocessed probe")
    check(rows.keys() == issued.keys() and stats, name, "missing", list(issued.keys()-rows.keys())[:1])
    check(occupied <= end, name, occupied)
    # Reconstruct occupancy independently from intervals [admission, disposition).
    changes = []
    for key, (status, when, _, _) in rows.items():
        if status != "full":
            changes.append((issued[key][0], 1, key))
            changes.append((when, -1, key))
    depth = Counter()
    total = high = 0
    for at, delta, key in sorted(changes):
        n, kind, _ = key
        depth[n,kind] += delta
        total += delta
        high = max(high, total)
        check(0 <= depth[n,kind] <= (cap if kind == "S" else 2), name, key, at, depth)
    check(total == 0 and high == stats[0], name, high, stats)
    print(name, "resource", stats, "busy_steps", occupied, flush=True)
    if timed == 1:
        # Sensitivity model: one UART phase + radio per leg, all other steps asleep.
        wh = []
        for node in range(nodes):
            s, c = attempts_by_node[node,"S"], attempts_by_node[node,"C"]
            states = dict(uart=6*s+6*c, tx=2*s+2*c, rx=2*c, sleep=end-8*s-10*c)
            check(min(states.values()) >= 0 and sum(states.values()) == end, name, states)
            wh.append(sum(WATTS[k]*v for k,v in states.items()) / SECOND / 3600)
        print(name, "node Wh", min(wh), max(wh), flush=True)
    summary = []
    for kind in "SC":
        keys = [k for k in rows if k[1] == kind]
        if not keys:
            continue
        statuses = Counter(rows[k][0] for k in keys)
        good = [k for k in keys if rows[k][0] == "delivered"]
        saved = [k for k in keys if rows[k][2]]
        lags = [rows[k][1]-origins.get(k,issued[k][0]) for k in good]
        saved_lags = [rows[k][1]-origins.get(k,issued[k][0]) for k in good if rows[k][2]]
        restored = [rows[k][1]-recovery for k in good
                    if recovery is not None and rows[k][1] >= recovery]
        history = [rows[k][1]-recovery for k in saved if recovery is not None]
        drops = len(local) if kind == "S" else 0
        delivered_saved = sum(rows[k][2] for k in good)
        summary.append(dict(case=name, kind=kind, generated=len(keys)+drops, local=drops,
            delivered=len(good), full=statuses["full"], replaced=statuses["replaced"],
            expired=statuses["expired"], failed=statuses["failed"], unknown=statuses["unknown"],
            pending=statuses["pending"], saved=len(saved), saved_ok=delivered_saved,
            live_ok=len(good)-delivered_saved, retries=sum(max(0,len(starts[k])-1) for k in keys),
            effects=sum(rows[k][3] for k in keys), peak=peaks[kind], total_peak=stats[0],
            saved_p95=rank(saved_lags,95), saved_p99=rank(saved_lags,99),
            p95=rank(lags, 95), p99=rank(lags, 99), worst=max(lags, default="-"),
            first=min(restored, default="-"), drain=max(history, default="-")
            if all(rows[k][0] != "pending" for k in saved) else "-",
            active_steps=occupied, horizon=end))
    return rows, starts, summary


def edges():
    check(rank([4,1,3,2], 50) == 2 and rank([], 95) == "-", "rank")
    rows, _, _ = run("in_service", [job(0,"S",0),job(1,"S",1)], 4, cap=1)
    check(rows[0,"S",0][:2] == ("pending",4) and rows[0,"S",1][0] == "full", rows)
    rows, _, _ = run("offline", [route(0,0),job(0,"S",0),job(1,"S",1),
                                  job(2,"C",0,4)], 10, cap=1)
    check(rows[0,"S",0][0] == "replaced" and rows[0,"C",0][0] == "expired", rows)
    rows, _, metrics = run("never", [busy(0,100),job(0,"C",0,8),job(1,"S",0,6)], 20, recovery=2)
    check(all(r[0] == "expired" for r in rows.values()) and
          all(m["first"] == "-" for m in metrics), rows)
    rows, starts, _ = run("switch", [job(0,"C",0),route(3,2),route(7,3)], 20)
    check(starts[0,"C",0] == [(0,1),(5,2)] and rows[0,"C",0] == ("delivered",9,0,1), rows, starts)
    rows, starts, _ = run("flap", [job(0,"S",0), route(2,0), route(4,1)], 30, slot=11)
    check(starts[0,"S",0] == [(0,1),(11,1)] and rows[0,"S",0][2], rows, starts)
    rows, starts, _ = run("lost", [job(0,"C",0,40,2),job(10,"S",1,40,3)], 45)
    check(rows[0,"C",0] == ("unknown",9,0,1) and rows[0,"S",1][0] == "failed", rows)
    rows, _, _ = run("expiry", [job(0,"C",0,4)], 10)
    check(rows[0,"C",0] == ("unknown",4,0,1), rows)
    rows, starts, _ = run("fair", [job(0,"C",0),job(0,"C",1),job(0,"S",0),job(4,"C",2)], 25)
    check(starts[0,"S",0] == [(8,1)], starts)
    rows, starts, _ = run("cut", [job(0,"S",0),route(2,0),route(8,1)], 30, slot=11)
    check(starts[0,"S",0] == [(0,1),(11,1)] and rows[0,"S",0] == ("delivered",17,1,0), rows)


def matrix():
    result = []
    for spacing in (10, 6):
        events = [job(t,"S",t) for t in range(0,600,spacing)]
        events += [job(t,"C",t,16) for t in range(3,600,20)]
        events += [busy(t,t+10) for t in range(30,600,100)]
        _, _, summary = run(f"base{spacing}", events, 650)
        for row in summary:
            reference = replay(True, spacing)["control" if row["kind"] == "C" else "sample"]
            check(tuple(row[k] for k in ("delivered","full","expired","peak","worst"))
                  == reference[:5], "DESIGN-01", row, reference)
        result.extend(summary)
    events = [job(t,"S",t) for t in range(0,600,2)]
    events += [job(t,"C",t,16) for t in range(600)]
    for burst in (1, 2, 4):
        _, _, summary = run(f"burst{burst}", events, 650, burst=burst)
        check(all(r["delivered"] > 0 and r["full"] > 0 and not r["pending"]
                  for r in summary), summary)
        result.extend(summary)
    case = Case(19, 1, 7, "stagger")
    recovery = DAY + 5*MINUTE
    events = [route(DAY-5*MINUTE,0),route(recovery,2),route(recovery+MINUTE,3)]
    local, sampled = [], {}
    for day in range(2):
        batch = workload(case, day)
        for n, node in enumerate(case.names()):
            local.extend((n,"S",i) for i in batch.drops[node])
        for r in batch.reports:
            n = int(r.node[1:])
            sampled[n,"S",r.message_id] = r.message_id*MINUTE + batch.offsets[r.node]
            events.append(job(r.ready+day*DAY,"S",r.message_id,30*MINUTE,
                              int((r.message_id+n)%97 == 0),n))
    check(len(local) == 38 and len(events)-3 == 54682, "CORE-05 input")
    check(set(local) | sampled.keys() == {(n,"S",i) for n in range(19) for i in range(2880)},
          "input identity")
    for i,t in enumerate(range(3*SECOND, 2*DAY, 5*MINUTE)):
        for n in range(19):
            losses = 2 if (i+n)%199 == 0 else int((i+n)%37 == 0)
            events.append(job(t,"C",i,240,losses,n))
    reference = {}
    for slot in (0,10,11,12):
        rows, _, summary = run(f"slot{slot}",events,2*DAY,19,16,slot,True,recovery,local,sampled=sampled)
        check(all(not r["pending"] and r["first"] != "-" for r in summary), summary)
        check(summary[0]["saved_ok"] == summary[0]["saved"] == 190, summary)
        check(summary[1]["unknown"] > 0, summary)
        dispositions = {key:row[0] for key,row in rows.items() if key[1] == "C"}
        if not slot:
            reference = dispositions
        else:
            print("control changes vs slot0",slot,[(k,reference[k],v)
                  for k,v in dispositions.items() if reference[k] != v], flush=True)
        result.extend(summary)
    return result


if __name__ == "__main__":
    if sys.argv[2] == "edges":
        edges()
    else:
        rows = matrix()
        path = ROOT / "docs/DESIGN_05_results.csv"
        if sys.argv[2] == "record":
            with path.open("w", newline="") as stream:
                writer = csv.DictWriter(stream, fieldnames=rows[0], lineterminator="\n")
                writer.writeheader()
                writer.writerows(rows)
        else:
            with path.open() as stream:
                for actual, expected in zip(rows, csv.DictReader(stream), strict=True):
                    check({k:str(v) for k,v in actual.items()} == expected, "first drift", actual, expected)
