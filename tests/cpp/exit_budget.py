"""Q-V1.0 workload. These assertions cover host budgets only."""
import sys
from mixed import DAY, MINUTE, SECOND, busy, check, job, route, run


def review(mode, slot=53, *, nodes=10, keep_targets=False, observer=None, recovery_gap=0,
           layout=None, controllers=None, probe_audit=None, maintenance=None):
    check(nodes == 10 or (nodes == 8 and mode in (14,15,24,25)), "scale profile")
    check(not keep_targets or (nodes == 8 and mode == 15), "same-work sensitivity")
    if layout is not None:
        check(nodes == 8 and mode in (15,24,25) and not keep_targets and controllers in (2,4)
              and len(layout) == nodes and layout[0] == 5, "role profile")
    reporting = [n for n in range(nodes) if layout is None or layout[n]]
    batches = 4320*len(reporting)
    requests = 6912 if keep_targets else 8640
    schedule = []
    probes = [] if probe_audit else maintenance
    if mode in (24,25):
        check(nodes == 8 and maintenance == [] and not probe_audit and not recovery_gap,
              "fixed maintenance")
        schedule.extend((at,"H",0,i%nodes,0,0)
                        for i,at in enumerate(range(SECOND//2,3*DAY,6*SECOND)))
    if probe_audit:
        check(layout is not None and controllers == 4 and not recovery_gap and not observer,
              "isolated probe contention")
    changes, recoveries = [], []
    for day in range(3):
        start = day*DAY
        # B takes over, A returns without preemption. Later both disappear.
        switch = start + 360*MINUTE
        down = start + 900*MINUTE
        up = down + 10*MINUTE
        changes.append(switch)
        recoveries.append(up)
        if probe_audit:
            schedule.append((up+60+100*SECOND,"H",0,0,0,0))
        if recovery_gap:
            check(observer and nodes == 8 and mode in (14,15), "recovery budget only")
            # Allow two seconds to finish any in-flight service before 100 s.
            due = up+60+100*SECOND
            schedule.append(busy(due-2*SECOND,due+recovery_gap))
        if mode >= 14:
            from wake import observations
            schedule.extend(observations(start))
        else:
            schedule.extend((route(switch, 2), route(switch+MINUTE, 3), route(down, 0),
                             route(up, 1), route(up+MINUTE, 3)))
    for minute in range(3*1440):
        start = minute*MINUTE
        for n in reporting:
            schedule.append(job(start+SECOND*(2+5*n), "S", minute, 30*MINUTE,
                                int((minute+n)%97 == 0), n))
        # Legacy profiles use one shared busy interval. WOR charges each attempt.
        at = start+3*SECOND
        if probe_audit and minute%1440 == 911:
            # Move this minute's existing pair, preserving the submission clock.
            at = start+60+40*SECOND+48
        if mode < 14:
            schedule.append(busy(at, at+2*SECOND))
        for index in range(2):
            n = (minute*2+index) % (10 if keep_targets else nodes)
            if layout is not None:
                n = nodes-controllers+(minute*2+index)%controllers
            if n >= nodes:
                continue
            loss = 2 if (minute+n)%199 == 0 else int((minute+n)%37 == 0)
            if probe_audit and minute == 911 and n == 6:
                loss = 1
            schedule.append(job(at, "C", minute, 10*SECOND, loss, n))

    spans = [] if observer else None
    label = f"service{mode}-slot{slot}"
    if maintenance is not None:
        label += "-concentrated" if layout else "-standard"
    rows, starts, (samples, controls) = run(label, schedule, 3*DAY,
                                          nodes, 12, slot, mode, spans=spans, layout=layout, probes=probes)
    if probe_audit:
        probe_audit(rows,starts,probes)
    if keep_targets:
        for n in range(nodes):
            submitted = {i for node,k,i in rows if node == n and k == "C"}
            check(submitted == set(range(n//2,4320,5)), "changed target sequence", n)
    print(samples, controls, flush=True)
    check(samples["generated"] == batches and controls["generated"] == requests, "Q1")
    delivered = [(key, when, saved) for key, (status, when, saved, _) in rows.items()
                 if key[1] == "S" and status == "delivered"]
    timely = sum(t - (i*MINUTE+(2+5*n)*SECOND) <= MINUTE for (n, _, i), t, _ in delivered)
    check(1000*len(delivered) >= 999*batches and 100*timely >= 99*batches, "Q2 samples")
    check(samples["saved"] > 0 and 100*samples["saved_ok"] >= 99*samples["saved"], "Q2 saved")
    reliable = (1000*controls["delivered"] >= 985*requests and 10000*controls["unknown"] <= 75*requests
          and 100*controls["expired"] <= requests)
    if mode == 19:
        check(not reliable and controls["unknown"] == 274, "expected missed deadlines")
    else:
        check(reliable, "Q2 control")
    if mode in (17,18,19):
        check(controls["p95"] > 5*SECOND, "expected wake overrun", mode)
    elif mode == 11:
        check((controls["p95"],controls["p99"]) == (204,308), "expected slow storage overrun")
    elif mode == 5:
        check((controls["p95"], controls["p99"]) == (208,320), "expected H1 overrun")
    else:
        check(controls["p95"] <= 5*SECOND and controls["p99"] <= 8*SECOND, "Q3 latency")
    for (n, kind, i), (status, _, _, effects) in rows.items():
        if kind == "C":
            offline = 900 <= i % 1440 < 910
            lost = (i+n)%199 == 0 or (mode == 19 and (i+n)%37 == 0)
            expected = "expired" if offline else "unknown" if lost else "delivered"
            check(status == expected and effects == int(not offline), "control", n, i, status)
            if offline:
                check(not starts.get((n, kind, i)), "offline transmission")
    for when in changes+recoveries:
        # Every node must deliver fresh data. Do not count historical packets.
        first = [min((t-when for (n, _, i), t, _ in delivered
                      if n == node and i*MINUTE >= when and t < when+DAY), default=None)
                 for node in reporting]
        print("fresh", when, first)
        check(all(t is not None and 0 <= t <= MINUTE for t in first), "Q3 recovery", first)
    drains = []
    for up in recoveries:
        history = [t-up for (_, _, i), t, saved in delivered
                   if saved and up-10*MINUTE <= i*MINUTE < up]
        print("recovery", up, len(history), max(history, default=None))
        check(len(history) == 10*len(reporting), "missing history")
        drains.append(max(history))
    if slot == 60:
        check(drains[0] == 23904, "expected phase collision", drains)
    else:
        check(max(drains) <= 5*MINUTE, "Q3 drain", drains)
    check(not samples["pending"] and not controls["pending"], "Q5 pending")
    print("timely", timely, "of", batches)
    if mode >= 14:
        from wake import audit
        power = audit(mode,rows,starts,changes,recoveries,nodes,layout)
        if observer:
            check(sum(b-a for a,b in spans) == samples["active_steps"], "occupied")
            observer(mode,rows,starts,spans,power,recovery_gap)
        return samples,controls,max(drains),power
    elif mode >= 8:
        from storage_budget import account
        account(mode, rows, starts, samples, controls)


if __name__ == "__main__":
    if "--storage" in sys.argv:
        for mode in range(8,14):
            review(mode)
        raise SystemExit
    if "--forwarding" in sys.argv:
        for mode in (4,5,6,7):
            review(mode)
        raise SystemExit
    review(2, 60)  # Negative control, exceeds the five-minute deadline.
    for mode in (2, 3):
        review(mode)
