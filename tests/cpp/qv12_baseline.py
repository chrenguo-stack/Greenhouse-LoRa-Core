"""DESIGN-05 Q-V1.2 independent host audit and comparison against Q-V1.1."""
from collections import Counter, defaultdict
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from simulator.capacity import DAY, MINUTE, SECOND
from simulator.energy_demo import WATTS

HOUR = 60 * MINUTE

BIN = sys.argv[1]
NODES = 8
BATTERY_NODES = tuple(range(6))
MAINS_NODES = (6, 7)
LAYOUT = (5, 5, 5, 5, 5, 5, 1, 1)  # 6 battery monitoring (128 B) + 2 mains control/mixed (92 B)
STORAGE_TICKS = 2  # 50 ms per R1 commit, matching DESIGN-05 storage budget.


def check(ok, *context):
    if not ok:
        raise AssertionError(context)


def rank(values, pct):
    ordered = sorted(values)
    return ordered[(len(ordered) * pct + 99) // 100 - 1]


def uart_ticks(size):
    return ((size + 3) * 10 * SECOND + 38399) // 38400


def air_ticks(size):
    return (size * 8 * SECOND + 2399) // 2400


def wire_one_way(size, factor):
    return factor * (uart_ticks(size) + air_ticks(size))


def probe_width(factor):
    return 26 * factor + 4  # 84 B bidirectional + 100 ms turnaround (matches R06)


def control_width(factor):
    return 26 * factor + 3 * STORAGE_TICKS  # Mode 0 (wake=0), 84 B req + 68 B ack + 3 R1 commits


def run_replay(name, events, end, factor, nodes=NODES, layout=LAYOUT):
    # Event tuple: (at, kind, node, id, life, loss)
    # Kinds: F=physical mask, P=route probe mask, B=busy until id, T=TS1 sync, H=health probe, C=control, S=sample
    order = {"F": 0, "P": 1, "B": 2, "T": 3, "H": 4, "C": 5, "S": 6}
    events = sorted(events, key=lambda e: (e[0], order[e[1]], e[2], e[3]))
    issued = {}
    for at, kind, node, item_id, life, loss in events:
        if kind in ("C", "S"):
            key = (node, kind, item_id)
            check(key not in issued and 0 <= at < end, name, "duplicate/oob event", key, at)
            issued[key] = (at, life, loss)

    lines = [f"{nodes} {end} {factor} {''.join(map(str, layout))}"]
    for ev in events:
        lines.append(" ".join(map(str, ev)))

    proc = subprocess.run([BIN], input="\n".join(lines) + "\n", text=True, capture_output=True)
    check(proc.returncode == 0, name, "replay exited non-zero", proc.returncode, proc.stderr)

    starts = defaultdict(list)
    rows = {}
    probes = []
    syncs = []
    stale_rejected = 0
    free = 0
    occupied = 0
    stats = None

    for line in proc.stdout.splitlines():
        parts = line.split()
        tag = parts[0]
        if tag == "H":
            at, node, width = map(int, parts[1:])
            check(free <= at and at + width <= end and width == probe_width(factor),
                  name, "bad probe", line)
            probes.append((at, node, width))
            free = at + width
            occupied += width
        elif tag == "T":
            at, node, width, size = map(int, parts[1:])
            check(free <= at and at + width <= end and width == wire_one_way(size, factor),
                  name, "bad TS1", line)
            check(size == 71, name, "TS1 wire size", size)
            syncs.append((at, node, width))
            free = at + width
            occupied += width
        elif tag == "S":
            node, kind, item_id, at, width, gw, size = (
                int(parts[1]), parts[2], int(parts[3]), int(parts[4]),
                int(parts[5]), int(parts[6]), int(parts[7])
            )
            key = (node, kind, item_id)
            check(key in issued and key not in rows, name, "unexpected start", line)
            t0, life, _ = issued[key]
            check(free <= at < t0 + life and t0 <= at and gw in (1, 2), name, "start timing", line)
            if kind == "C":
                check(size == 84 and width == control_width(factor), name, "control width", line)
            else:
                expected_size = 83 + 9 * layout[node]
                check(size == expected_size and width == wire_one_way(size, factor),
                      name, "sample width", line)
            free = at + width
            occupied += min(end, free) - at
            starts[key].append((at, gw))
        elif tag == "R":
            node, kind, item_id, status, when, effects = (
                int(parts[1]), parts[2], int(parts[3]), parts[4], int(parts[5]), int(parts[6])
            )
            key = (node, kind, item_id)
            check(key in issued and key not in rows, name, "unexpected result", line)
            t0, life, loss = issued[key]
            check(t0 <= when <= end and effects in (0, 1), name, "result bounds", line)
            if kind == "S":
                check(status in ("delivered", "lost", "offline", "pending") and effects == 0,
                      name, "sample outcome", line)
                check(len(starts[key]) <= 1, name, "Q-V1.2 sample must not retry", line)
            else:
                check(status in ("delivered", "unknown", "expired", "pending"),
                      name, "control outcome", line)
                check(len(starts[key]) <= 2, name, "control retries", line)
                if status == "delivered":
                    check(effects == 1 and when < t0 + life, name, "control delivery", line)
            rows[key] = (status, when, effects)
        elif tag == "X":
            stale_rejected = int(parts[1])
        elif tag == "M":
            stats = list(map(int, parts[1:]))
        else:
            raise AssertionError((name, "unknown record", line))

    check(rows.keys() == issued.keys() and stats is not None, name, "conservation mismatch")
    check(occupied <= end, name, "channel over 100%")
    return {
        "rows": rows,
        "starts": starts,
        "probes": probes,
        "syncs": syncs,
        "occupied": occupied,
        "stale_rejected": stale_rejected,
        "stats": stats,
    }


def suite_failover():
    """Verify Q-V1.2 worst-case failover: mains <= 30 s, battery <= 120 s, preserve 60 s negative."""
    for factor in (1, 2):
        pw = probe_width(factor)
        # 1) Mains control/mixed node (Mode 0, 20 s probe): A fails at t=0, busy 1.95 s before t=20 s.
        # 3-step verify (A fail, B ok, A fail) takes 3*pw; control issued right after switch.
        busy_end = 20 * SECOND + 78  # 1.95 s unrelated busy block
        verify_start = busy_end
        ready_mains = verify_start + 3 * pw
        ev_mains = [
            (0, "F", 0, 2, 0, 0),
            (20 * SECOND, "B", 0, busy_end, 0, 0),
            (verify_start, "B", 0, ready_mains, 0, 0),
            (verify_start + pw, "P", 0, 2, 0, 0),
            (ready_mains, "P", 0, 2, 0, 0),
            (ready_mains, "T", 0, 1, 0, 0),
            (ready_mains, "C", 0, 1, 10 * SECOND, 0),
        ]
        res_m = run_replay(f"failover-mains-f{factor}", ev_mains, 35 * SECOND, factor,
                           nodes=1, layout=(1,))
        status, done, effects = res_m["rows"][0, "C", 1]
        check(status == "delivered" and effects == 1 and res_m["starts"][0, "C", 1] == [(ready_mains + wire_one_way(71, factor), 2)],
              "mains failover control", status, done)
        check(ready_mains <= 30 * SECOND and done <= 30 * SECOND,
              "Q-V1.2 mains failover <= 30 s", ready_mains / SECOND, done / SECOND)

        # 2) Battery monitoring node (Mode 3, 96 s probe): A fails at t=0, sample at 58 s lost on A.
        # Probe fires at 96 s -> 3*pw verify -> ready at 96 + 3*pw.
        ready_bat = 96 * SECOND + 3 * pw
        # 2a) Pure periodic cadence (next sample at 118 s, unobstructed).
        ev_bat_periodic = [
            (0, "F", 0, 2, 0, 0),
            (58 * SECOND, "S", 0, 1, MINUTE, 0),
            (96 * SECOND, "B", 0, ready_bat, 0, 0),
            (96 * SECOND + pw, "P", 0, 2, 0, 0),
            (ready_bat, "P", 0, 2, 0, 0),
            (118 * SECOND, "S", 0, 2, MINUTE, 0),
        ]
        res_bp = run_replay(f"failover-bat-periodic-f{factor}", ev_bat_periodic, 130 * SECOND, factor,
                            nodes=1, layout=(5,))
        check(res_bp["rows"][0, "S", 1][0] == "lost", "first sample on dead A must be lost")
        st2, done2, _ = res_bp["rows"][0, "S", 2]
        check(st2 == "delivered" and res_bp["starts"][0, "S", 2][-1][1] == 2, "backup delivery")
        check(done2 <= 120 * SECOND, "Q-V1.2 battery periodic <= 120 s", done2 / SECOND)
        # Preserve negative contrast: same silent 58 s node without 48 s polling exceeds old 60 s rule.
        check(done2 > 60 * SECOND, "preserve R06 >60s negative contrast")

        # 2b) Route-switch triggered fresh sample even with a 1.95 s busy block right at ready_bat.
        ev_bat_trig = [
            (0, "F", 0, 2, 0, 0),
            (58 * SECOND, "S", 0, 1, MINUTE, 0),
            (96 * SECOND, "B", 0, ready_bat, 0, 0),
            (96 * SECOND + pw, "P", 0, 2, 0, 0),
            (ready_bat, "P", 0, 2, 0, 0),
            (ready_bat, "B", 0, ready_bat + 78, 0, 0),
            (ready_bat, "S", 0, 2, MINUTE, 0),
        ]
        res_bt = run_replay(f"failover-bat-triggered-f{factor}", ev_bat_trig, 130 * SECOND, factor,
                            nodes=1, layout=(5,))
        st3, done3, _ = res_bt["rows"][0, "S", 2]
        check(st3 == "delivered" and done3 <= 120 * SECOND, "battery triggered <= 120 s", done3 / SECOND)
        print(f"failover f={factor} mains_ready={ready_mains/SECOND:.3f}s mains_ctrl={done/SECOND:.3f}s "
              f"bat_ready={ready_bat/SECOND:.3f}s bat_periodic={done2/SECOND:.3f}s bat_trig={done3/SECOND:.3f}s",
              flush=True)


def suite_burst_2h():
    """Q5-A: 2-hour high-concurrency control burst (2 cmd/min = 240 cmds) + 8-node lightweight samples."""
    horizon = 2 * HOUR
    for factor in (1, 2):
        events = []
        # Initial TS1 sync for mains control/mixed nodes at t=0 and 2h midpoint.
        for idx, n in enumerate(MAINS_NODES):
            events.append((0, "T", n, 1, 0, 0))
            events.append((HOUR, "T", n, 2, 0, 0))
        # Ultra-low-freq probes: battery every 96 s (staggered 16 s), mains every 20 s (staggered 10 s).
        for n in BATTERY_NODES:
            for k, at in enumerate(range(SECOND // 2 + n * 16 * SECOND, horizon, 96 * SECOND), 1):
                events.append((at, "H", n, k, 0, 0))
        for i, n in enumerate(MAINS_NODES):
            for k, at in enumerate(range(5 * SECOND + i * 10 * SECOND, horizon, 20 * SECOND), 1):
                events.append((at, "H", n, k, 0, 0))
        # Keep route healthy via periodic route observations (every 60 s).
        for m in range(120):
            events.append((m * MINUTE + 1, "P", 0, 3, 0, 0))
            for n in range(NODES):
                loss = int((m + n) % 97 == 0)
                events.append((m * MINUTE + (2 + 5 * n) * SECOND, "S", n, m + 1, MINUTE, loss))
            # 2 concurrent controls per minute directed at mains nodes n06, n07.
            at_c = m * MINUTE + 3 * SECOND
            for c_i, n in enumerate(MAINS_NODES):
                seq = m * 2 + c_i
                loss = 2 if seq % 199 == 100 else int(seq % 37 == 5)
                events.append((at_c, "C", n, m + 1, 10 * SECOND, loss))

        res = run_replay(f"burst2h-f{factor}", events, horizon, factor)
        rows = res["rows"]
        c_rows = [(k, v) for k, v in rows.items() if k[1] == "C"]
        s_rows = [(k, v) for k, v in rows.items() if k[1] == "S"]
        check(len(c_rows) == 240 and len(s_rows) == 960, "burst totals")
        c_del = [when - ((item_id - 1) * MINUTE + 3 * SECOND)
                 for (_, _, item_id), (st, when, eff) in c_rows if st == "delivered"]
        c_unk = sum(st == "unknown" for _, (st, _, _) in c_rows)
        c_exp = sum(st == "expired" for _, (st, _, _) in c_rows)
        c_eff = sum(eff for _, (_, _, eff) in c_rows)
        s_del = sum(st == "delivered" for _, (st, _, _) in s_rows)
        p95, p99, worst = rank(c_del, 95), rank(c_del, 99), max(c_del)
        check(p95 <= 5 * SECOND and p99 <= 8 * SECOND, "Q3 burst latency", p95 / SECOND, p99 / SECOND)
        check(1000 * len(c_del) >= 985 * 240 and 10000 * c_unk <= 75 * 240 and c_exp == 0,
              "Q2 burst control", len(c_del), c_unk, c_exp)
        check(c_eff == len(c_del) + c_unk, "exactly one effect per non-expired command")
        check(100 * s_del >= 98 * 960, "Q2 burst sample delivery", s_del)
        check(res["stale_rejected"] > 0, "stale sample rejection active")
        busy_pct = 100.0 * res["occupied"] / horizon
        print(f"burst2h f={factor} busy={busy_pct:.2f}% ctrl_ok={len(c_del)}/240 unk={c_unk} "
              f"p95={p95/SECOND:.3f}s p99={p99/SECOND:.3f}s max={worst/SECOND:.3f}s "
              f"samples_ok={s_del}/960 ({100*s_del/960:.2f}%)", flush=True)


def suite_soak_72h():
    """Q5-B: 72-hour realistic greenhouse soak (1 cmd / 10 min = 432 cmds, daily failover + 10m outage)."""
    horizon = 3 * DAY
    for factor in (1, 2):
        events = []
        # Collect TS1 sync timestamps (t=0, every 2h, and after each dual-outage recovery)
        # then assign strictly monotonic sync_seq in chronological order per node.
        ts_times = [(t, n) for t in range(0, horizon, 2 * HOUR) for n in MAINS_NODES]
        # Ultra-low-freq probes: battery every 96 s (staggered 16 s), mains every 20 s (staggered 10 s).
        for n in BATTERY_NODES:
            for k, at in enumerate(range(SECOND // 2 + n * 16 * SECOND, horizon, 96 * SECOND), 1):
                events.append((at, "H", n, k, 0, 0))
        for i, n in enumerate(MAINS_NODES):
            for k, at in enumerate(range(5 * SECOND + i * 10 * SECOND, horizon, 20 * SECOND), 1):
                events.append((at, "H", n, k, 0, 0))

        # Daily failover (hour 6) and 10-minute dual-gateway outage (hour 15..15:10).
        changes, recoveries = [], []
        for day in range(3):
            base = day * DAY
            sw = base + 360 * MINUTE
            down = base + 900 * MINUTE
            up = down + 10 * MINUTE
            changes.append(sw)
            recoveries.append(up)
            mask = 3
            for m in range(1440):
                t = base + m * MINUTE
                if m in (360, 361, 900, 910, 911):
                    mask = {360: 2, 361: 3, 900: 0, 910: 1, 911: 3}[m]
                    events.append((t, "F", 0, mask, 0, 0))
                    events.append((t + 60, "P", 0, mask, 0, 0))
                    if m in (360, 900):
                        events.append((t + 120, "P", 0, mask, 0, 0))
                    if m == 910:
                        for n in MAINS_NODES:
                            ts_times.append((t + 120, n))
                elif mask:
                    events.append((t + 1, "P", 0, mask, 0, 0))

        sync_seq = Counter()
        for t, n in sorted(ts_times):
            sync_seq[n] += 1
            events.append((t, "T", n, sync_seq[n], 0, 0))

        # 72h samples (every 60 s for all 8 nodes = 34,560 single frames, 1/97 natural RF loss).
        for m in range(3 * 1440):
            for n in range(NODES):
                loss = int((m + n) % 97 == 0)
                events.append((m * MINUTE + (2 + 5 * n) * SECOND, "S", n, m + 1, MINUTE, loss))

        # 72h realistic high-frequency greenhouse controls: 1 cmd every 10 min = 432 cmds.
        for k in range(3 * 144):
            m = k * 10
            n = MAINS_NODES[k % len(MAINS_NODES)]
            loss = 2 if k % 199 == 17 else int(k % 37 == 5)
            events.append((m * MINUTE + 3 * SECOND, "C", n, k + 1, 10 * SECOND, loss))

        res = run_replay(f"soak72h-f{factor}", events, horizon, factor)
        rows = res["rows"]
        starts = res["starts"]
        s_rows = [(k, v) for k, v in rows.items() if k[1] == "S"]
        c_rows = [(k, v) for k, v in rows.items() if k[1] == "C"]
        check(len(s_rows) == 34560 and len(c_rows) == 432, "soak totals")

        # Separate physical dual-outage offline window (900..909 each day = 240 batches) from online window.
        online_s = [(k, v) for k, v in s_rows if not (900 <= (k[2] - 1) % 1440 < 910)]
        offline_s = [(k, v) for k, v in s_rows if 900 <= (k[2] - 1) % 1440 < 910]
        check(len(offline_s) == 240 and len(online_s) == 34320, "online/offline split")
        s_online_del = sum(st == "delivered" for _, (st, _, _) in online_s)
        check(100 * s_online_del >= 98 * len(online_s), "Q-V1.2 online sample delivery >= 98%",
              s_online_del, len(online_s))
        check(all(st in ("offline", "lost") for _, (st, _, _) in offline_s), "no phantom offline delivery")

        # Control reliability & latency.
        c_del_lat = []
        c_unk = c_exp = c_eff = 0
        for (n, _, cid), (st, when, eff) in c_rows:
            m = (cid - 1) * 10
            offline = 900 <= m % 1440 < 910
            c_eff += eff
            if offline:
                check(st == "expired" and eff == 0 and not starts.get((n, "C", cid)),
                      "offline control must expire without TX", n, cid, st)
                c_exp += 1
            elif st == "delivered":
                c_del_lat.append(when - (m * MINUTE + 3 * SECOND))
            else:
                check(st == "unknown" and eff == 1, "unexpected control status", n, cid, st)
                c_unk += 1
        p95, p99 = rank(c_del_lat, 95), rank(c_del_lat, 99)
        check(1000 * len(c_del_lat) >= 985 * 432 and 10000 * c_unk <= 75 * 432 and 100 * c_exp <= 432,
              "Q2 soak control", len(c_del_lat), c_unk, c_exp)
        check(p95 <= 5 * SECOND and p99 <= 8 * SECOND, "Q3 soak latency", p95 / SECOND, p99 / SECOND)
        check(c_eff == len(c_del_lat) + c_unk, "control effect count")

        # Dual-gateway recovery: every node delivers fresh live sample <= 120 s after recovery.
        worst_rec = 0
        for up in recoveries:
            for n in range(NODES):
                fresh = min(
                    (when - up for (node, _, mid), (st, when, _) in s_rows
                     if node == n and st == "delivered" and (mid - 1) * MINUTE >= up and when < up + DAY),
                    default=None,
                )
                check(fresh is not None and 0 <= fresh <= 120 * SECOND,
                      "Q3 dual-outage recovery <= 120 s", up, n, fresh)
                worst_rec = max(worst_rec, fresh)

        # Independent R1 flash-write accounting (0 S1 writes, only R1 control commits!).
        r1_commits = 0
        for (n, _, cid), (st, _, eff) in c_rows:
            att = len(starts.get((n, "C", cid), []))
            if att:
                r1_commits += 3 * eff + (att - 1)
        check(r1_commits < 1500, "R1 commits must be >99% below Q-V1.1 155,614", r1_commits)

        # Independent energy accounting (identical WATTS constants to wake.py / energy_demo.py).
        # Battery nodes (0..5): Mode 3 deep sleep, zero WOR, zero S1 writes, 96 s probes.
        # Mains nodes (6..7): Mode 0 continuous RX, zero WOR, tracked separately (no 1 Wh/day cap).
        probe_counts = Counter(node for _, node, _ in res["probes"])
        sync_counts = Counter(node for _, node, _ in res["syncs"])
        watts = dict(WATTS, storage=0.33)
        bat_wh, mains_wh = [], []
        for n in range(NODES):
            s_tx = sum(len(starts.get((n, "S", m + 1), [])) for m in range(3 * 1440))
            c_tx = sum(len(starts.get((n, "C", k + 1), [])) for k in range(3 * 144))
            p_cnt = probe_counts[n]
            t_cnt = sync_counts[n]
            size = 83 + 9 * LAYOUT[n]
            s_air, s_uart = air_ticks(size), uart_ticks(size)
            c_commits = sum(
                3 * rows[n, "C", k + 1][2] + max(0, len(starts.get((n, "C", k + 1), [])) - 1)
                for k in range(3 * 144) if (n, "C", k + 1) in rows and starts.get((n, "C", k + 1))
            )
            tx = factor * (s_air * s_tx + 12 * c_tx + 12 * p_cnt)
            uart = factor * (s_uart * s_tx + 2 * c_tx + 2 * p_cnt + uart_ticks(71) * t_cnt)
            storage = STORAGE_TICKS * c_commits
            if n in BATTERY_NODES:
                rx = (12 * factor + 4) * p_cnt  # RX only during own 96 s health probes
                sleep = horizon - (tx + rx + uart + storage)
                check(sleep >= 0, "negative battery sleep")
                wh = (watts["tx"] * tx + watts["rx"] * rx + watts["uart"] * uart +
                      watts["storage"] * storage + watts["sleep"] * sleep) / (SECOND * 3600 * 3)
                bat_wh.append(wh)
            else:
                # Mode 0 continuous listen: idle time spends RX power (mains powered, exempt from 1 Wh).
                rx = horizon - (tx + uart + storage)
                check(rx >= 0, "negative mains rx")
                wh = (watts["tx"] * tx + watts["rx"] * rx + watts["uart"] * uart +
                      watts["storage"] * storage) / (SECOND * 3600 * 3)
                mains_wh.append(wh)

        check(max(bat_wh) < 0.85, "battery comm subsystem energy well below 1 Wh/day", max(bat_wh))
        check(res["stale_rejected"] >= 2, "stale/duplicate sample rollback guard")
        busy_pct = 100.0 * res["occupied"] / horizon
        print(f"soak72h f={factor} busy={busy_pct:.2f}% online_s={s_online_del}/{len(online_s)} "
              f"({100*s_online_del/len(online_s):.2f}%) ctrl_ok={len(c_del_lat)}/432 unk={c_unk} "
              f"exp={c_exp} p95={p95/SECOND:.3f}s p99={p99/SECOND:.3f}s rec={worst_rec/SECOND:.2f}s "
              f"r1_commits={r1_commits} bat_max_wh={max(bat_wh):.3f} mains_wh={max(mains_wh):.3f} "
              f"stale_rej={res['stale_rejected']}", flush=True)


if __name__ == "__main__":
    suite_failover()
    suite_burst_2h()
    suite_soak_72h()
