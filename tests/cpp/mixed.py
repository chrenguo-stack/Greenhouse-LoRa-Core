"""DESIGN-05: independent per-key audit of the host replay executable."""
from collections import Counter, defaultdict
import csv
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from simulator.capacity import Case, DAY, MINUTE, SECOND, workload
from design_budgets import replay


def check(ok, *context):
    if not ok:
        raise AssertionError(context)


def rank(values, p):
    return sorted(values)[(len(values)*p+99)//100-1] if values else "-"


def job(t, kind, i, life=40, lost=0, node=0):
    return (t, kind, node, i, life, lost)


def route(t, mask):
    return (t, "P", 0, mask, 0, 0)


def busy(t, end):
    return (t, "B", 0, end, 0, 0)


def run(name, events, end, nodes=1, cap=4, slot=0, timed=False, recovery=None,
        local=(), burst=2):
    events = sorted(events, key=lambda e: (e[0], "PBCS".index(e[1]), e[2], e[3]))
    issued = {}
    for event in events:
        t, k, n, i, life, lost = event
        if k in "CS":
            key = (n, k, i)
            check(key not in issued and t < end, name, event)
            issued[key] = (t, life, lost)
    check(not set(local).intersection(issued) and len(set(local)) == len(local), name, "UART")
    lines = [f"{nodes} {end} {cap} {slot} {int(timed)} {burst}"]
    lines.extend(" ".join(map(str, event)) for event in events)
    data = subprocess.check_output([sys.argv[1]], input="\n".join(lines)+"\n", text=True)
    starts, rows, peaks = defaultdict(list), {}, Counter()
    free = occupied = 0
    stats = None
    for line in data.splitlines():
        fields = line.split()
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
            check(size == (68 if kind == "C" else 128), name, line)
            want = ((size+23)//24+2)*(2 if kind == "C" else 1) if timed else (4 if kind == "C" else 6)
            check(duration == want, name, line)
            if saved and slot:
                check(now % slot == 0 and now//slot % nodes == int(n), name, line)
            free = now + duration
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
    check(rows.keys() == issued.keys() and stats, name, "missing", list(issued.keys()-rows.keys())[:1])
    check(occupied <= end, name, occupied)
    print(name, "resource", stats, "busy_steps", occupied, flush=True)
    summary = []
    for kind in "SC":
        keys = [k for k in rows if k[1] == kind]
        if not keys:
            continue
        statuses = Counter(rows[k][0] for k in keys)
        good = [k for k in keys if rows[k][0] == "delivered"]
        saved = [k for k in keys if rows[k][2]]
        lags = [rows[k][1]-issued[k][0] for k in good]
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
            effects=sum(rows[k][3] for k in keys), peak=peaks[kind],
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
    local = []
    for day in range(2):
        batch = workload(case, day)
        for n, node in enumerate(case.names()):
            local.extend((n,"S",i) for i in batch.drops[node])
        for r in batch.reports:
            n = int(r.node[1:])
            events.append(job(r.ready+day*DAY,"S",r.message_id,30*MINUTE,
                              int((r.message_id+n)%97 == 0),n))
    check(len(local) == 38 and len(events)-3 == 54682, "CORE-05 input")
    for i,t in enumerate(range(3*SECOND, 2*DAY, 5*MINUTE)):
        for n in range(19):
            losses = 2 if (i+n)%199 == 0 else int((i+n)%37 == 0)
            events.append(job(t,"C",i,240,losses,n))
    for slot in (0,10,11,12):
        _, _, summary = run(f"slot{slot}",events,2*DAY,19,16,slot,True,recovery,local)
        check(all(not r["pending"] and r["first"] != "-" for r in summary), summary)
        check(summary[0]["saved_ok"] > 0 and summary[1]["unknown"] > 0, summary)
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
