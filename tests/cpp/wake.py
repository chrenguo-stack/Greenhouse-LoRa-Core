"""R06: distinguish actual reachability from qualified routing observations."""
from mixed import DAY, MINUTE, SECOND, WATTS, busy, check, job, route, run, wake_ticks


def physical(at, mask):
    return (at, "F", 0, mask, 0, 0)


def edges():
    # Silence invalidates a grant even without an explicit missed probe.
    rows, starts, _ = run("silent", [route(5,3),job(5005,"C",1,400),
                          job(5005,"S",1,800),route(5500,2)],5600,timed=15)
    check(rows[0,"C",1][:2] == ("expired",5405) and not starts.get((0,"C",1))
          and starts[0,"S",1] == [(5500,2)], "expired evidence")
    # A single timeout with a valid standby is not a handover.
    rows, starts, _ = run("one miss", [route(1,2),job(2,"S",1,400),route(60,3)],
                          150,timed=15)
    check(starts[0,"S",1] == [(4,1)], "single miss")
    # A genuine outage is not visible to the router until both misses arrive.
    rows, starts, _ = run("unobserved", [physical(1,2),route(10,2),route(35,2),
                          job(1,"S",1,400),physical(80,3),route(81,3),job(120,"S",2,400)],
                          200,timed=15)
    check([g for _,g in starts[0,"S",1]] == [1,2] and starts[0,"S",2][0][1] == 2,
          "early switch or preemption")
    check(rows[0,"S",1][0] == "delivered", "retry")
    for loss in (10,65):  # before execution vs after execution but before ACK
        rows, starts, _ = run("in flight", [job(0,"C",1,400),physical(loss,2),
                              route(loss+1,2),route(loss+3,2)],250,timed=15)
        check([g for _,g in starts[0,"C",1]] == [1,2] and rows[0,"C",1][3] == 1
              and rows[0,"C",1][0] == "delivered", "exactly one effect", rows)
    rows, starts, _ = run("too late", [physical(0,2),route(150,2),route(300,2),
                          job(0,"S",1,400)],350,timed=15)
    check(rows[0,"S",1][0] == "failed" and len(starts[0,"S",1]) == 3,
          "late discovery must not invent delivery")
    rows, starts, _ = run("no route", [physical(0,0),route(1,0),route(2,0),
                          job(3,"C",1,400),job(4,"S",1,800),physical(410,1),route(450,1)],
                          600,timed=15)
    check(rows[0,"C",1][:2] == ("expired",403) and not starts.get((0,"C",1))
          and starts[0,"S",1] == [(450,1)], "recovery or expiry")


def phases():
    # Fixed sample cadence. Two independently submitted commands can take the
    # shared service immediately before the next sample becomes eligible.
    for offset in (0,3*SECOND):
        waits, first_success = [], []
        for seconds in range(60):
            fault = 47 + seconds*SECOND  # first batch completed at tick 46
            probes = [route(fault+60,2),route(fault+120,2)]
            events = [job(0,"S",0,1800),job(MINUTE,"S",1,1800),physical(fault,2),*probes]
            events.extend(job(MINUTE+offset,"C",1,400,0,n) for n in (1,2))
            rows, starts, _ = run("phase",events,3100,nodes=3,timed=15)
            end = rows[0,"S",1][1]
            check(rows[0,"S",0][1] == 46 and rows[0,"S",1][0] == "delivered" and
                  starts[0,"S",1][-1][1] == 2, "handover", seconds)
            waits.append(end-fault)
            first_success.append(min(t-fault for key,(status,t,_,_) in rows.items()
                                     if status == "delivered" and starts[key][-1][1] == 2))
        check((max(first_success),sum(t>MINUTE for t in first_success)) ==
              ((2431,1) if not offset else (2399,0)), "first success", first_success)
        print("phase sweep",offset,"max",max(waits),"late",sum(t>MINUTE for t in waits))
        check((max(waits),sum(t>MINUTE for t in waits)) ==
              ((2553,4) if not offset else (2399,0)), "phase sensitivity", waits)

    # On-demand alternative: no observation at the physical failure itself.
    # After a first failed sample, reserve two local verification windows.
    for gap in (0,58*SECOND):
        first_end = gap+46
        events = [physical(0,2),job(gap,"S",0,1800),busy(first_end,first_end+60),
                  route(first_end+30,2),route(first_end+60,2)]
        rows, starts, _ = run("on demand",events,3000,timed=15)
        check(starts[0,"S",0] == [(gap+2,1),(first_end+60,2)] and
              rows[0,"S",0][:2] == ("delivered",gap+150), "on demand", gap)
        check((gap+150 > MINUTE) == bool(gap), "late detection")


def observations(start):
    # Synthetic evidence arrival times, distinct from physical reachability.
    # Ten routers see the same gateway outage. No implied RF polling service.
    mask = 3
    for minute in range(1440):
        t = start + minute*MINUTE
        if minute in (360,361,900,910,911):
            mask = {360:2,361:3,900:0,910:1,911:3}[minute]
            yield physical(t,mask)
            yield route(t+60,mask)
            if minute in (360,900):
                yield route(t+120,mask)
        elif mask:
            yield route(t+1,mask)


def audit(mode, rows, starts, changes, recoveries, nodes, layout=None):
    from collections import Counter
    period = wake_ticks(mode)
    traffic, commits = Counter(), Counter()
    for key, (status, when, _, effects) in rows.items():
        node, kind, minute = key
        attempts = starts[key]
        traffic[node,kind] += len(attempts)
        if kind == "S":
            check(status == "delivered", "missing sample", key)
            commits[node] += 2
        elif attempts:
            commits[node] += 3*effects + len(attempts)-1
            if status == "unknown" and (node+minute)%199:
                check(when >= minute*MINUTE+13*SECOND, "false timeout", key)
    for t in changes + recoveries:
        minute = t//MINUTE
        first = starts[0,"S",minute]
        if t in changes:
            check(first[0] == (t+82,1) and first[-1][1] == 2 and first[-1][0] >= t+120,
                  "old path survived failure", first)
        else:
            check(first[0][1] == 1 and first[0][0] >= t+60, "early restoration", first)
        delivered = min(end-t for (n,k,i),(result,end,_,_) in rows.items()
                        if k == "S" and i == minute and result == "delivered")
        print("physical to detection / delivery", t, 120 if t in changes else 60, delivered)
    total = sum(traffic[n,"C"] for n in range(nodes))
    power = {}
    for all_nodes in (False,True):
        daily = []
        for n in range(nodes):
            s, c = traffic[n,"S"], traffic[n,"C"]
            factor = 1 + mode%2
            air,serial = 18,(1 if mode == 23 else 2)
            if layout is not None:
                size = 83+9*layout[n]
                air,serial = (2*size+14)//15,(size+3+95)//96
            ticks = dict(tx=(air*s+12*c)*factor,rx=12*c*factor,
                         uart=(serial*s+2*c)*factor, storage=2*commits[n],
                         wake=period*(total if all_nodes else c))
            if mode in (24,25):
                # Already awake. Count receipt UART, RX, guard and peer write wait.
                # Reserve a full timeout even on loss. Charge checks through outages.
                probes = 3*DAY//(48*SECOND)
                ticks["tx"] += 12*factor*probes
                ticks["uart"] += factor*(s+2*probes)
                ticks["rx"] += (3*factor+4+2)*s + (12*factor+4)*probes
            ticks["sleep"] = 3*DAY-sum(ticks.values())
            check(min(ticks.values()) >= 0, "negative idle time")
            watts = dict(WATTS,storage=0.33)
            daily.append(sum(watts[k]*t for k,t in ticks.items())/(SECOND*3600*3))
        # Charge a full day of listening checks even when traffic overlaps them.
        penalty = 24*(WATTS["rx"]-WATTS["sleep"])/(period*25)
        power["all" if all_nodes else "target"] = (max(daily)+5*penalty, sum(daily)+nodes*5*penalty)
        print("energy",mode,"all" if all_nodes else "target",total,max(daily),
              "5ms",max(daily)+5*penalty,"break-even ms",(1-max(daily))/penalty)
        if layout is not None or mode >= 24:
            power["all_nodes" if all_nodes else "target_nodes"] = [v+5*penalty for v in daily]
        elif mode in (14,15,20,21,23):
            check(max(daily)+5*penalty <= 1, "Q4 wake sensitivity")
    return power


if __name__ == "__main__":
    from exit_budget import review
    edges()
    phases()
    for mode in range(14,20):
        review(mode)
