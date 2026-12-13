"""DESIGN-05: handover contention and serialized, paid probe windows."""
from mixed import MINUTE, SECOND, WATTS, busy, check, job, rank, route, run
from wake import physical


def collision(offset, mode=21):
    waits, commands = [], []
    for second in range(60):
        fault = (45 if mode == 23 else 47) + SECOND*second
        events = [job(0,"S",0,1800),job(MINUTE,"S",1,1800),physical(fault,2),
                  route(fault+60,2),route(fault+120,2)]
        events.extend(job(MINUTE+offset,"C",1,400,0,n) for n in (1,2))
        rows, starts, _ = run("tie",events,3100,nodes=3,timed=mode)
        check(all(r[0] == "delivered" for r in rows.values()), "lost job", rows)
        check(all(rows[n,"C",1][3] == 1 for n in (1,2)), "control effect")
        success = min(t for k,(_,t,_,_) in rows.items() if starts[k][-1][1] == 2)
        sample = rows[0,"S",1][1]
        check(starts[0,"S",1][-1][1] == 2, "grant")
        commands.extend(rows[n,"C",1][1]-MINUTE-offset for n in (1,2))
        waits.append((success-fault,sample-fault,
                      max(rows[n,"C",1][1] for n in (1,2))-MINUTE-offset))
    peaks = tuple(map(max,zip(*waits)))
    print("collision",mode,offset,peaks,"p95/p99",rank(commands,95),rank(commands,99))
    check((rank(commands,95),rank(commands,99)) ==
          ((200,356) if mode == 23 else (202,356) if mode == 21 and not offset else (156,356)), "control tail")
    return peaks


def boundaries():
    check(collision(0,15)[:2] == (2431,2553), "baseline")
    check(collision(0) == (2399,2399,356), "tie")
    check(collision(-1)[0] == 2430, "no preemption")
    check(collision(0,23)[:2] == (2399,2399), "UART sensitivity")
    # One service only. No second priority when a fresh pair arrives.
    events = [physical(0,2),route(1,2),route(2,2)]
    for i,t in enumerate((10,2410),1):
        events += [job(t,"S",i,1800),job(t,"C",i,400)]
    _, starts, _ = run("once",events,2800,timed=21)
    check(starts[0,"S",1][0] == (12,2) and starts[0,"C",2][0] == (2410,2),
          "priority reused", starts)
    rows, starts, _ = run("urgent",events[:3]+[job(10,"S",1,1800),job(10,"C",1,100)],
                          200,timed=21)
    check(starts[0,"C",1][0] == (10,2) and rows[0,"C",1][0] == "delivered",
          "protect deadline")


def cost(size, factor):
    # UART at 38400 8N1, 2400 bit/s over air. Round each stage up.
    uart = ((size+3)*10*SECOND + 38399)//38400
    air = (size*8*SECOND + 2399)//2400
    return 2*(uart+air)*factor + 4  # node awake, reserve 100 ms even on timeout


def paid(start, release, *, precheck, both, control, size=84, mode=21):
    """One node per replay. [0,start) belongs to preceding nodes."""
    slot = cost(size,1+mode%2)
    sample = 20*(1+mode%2)+4
    events = [physical(0,2),job(release,"S",1,30*MINUTE)]
    if start:
        events.append(busy(0,start))
    begin = max(release,start)
    if not precheck:
        begin = max(release+2,start)+sample
    mid = begin + (2 if both else 1)*slot
    end = mid + 2*slot
    # Full paired rounds vs A only, then B and A. Results are committed
    # together at the end of each round. A-only cannot refresh B.
    events += [busy(begin,end),route(mid,2) if both else (mid,"A",0,0,0,0),route(end,2)]
    if control is not None:
        events.append(job(control,"C",1,10*SECOND))
    rows, starts, _ = run("paid",events,end+500,timed=mode)
    path = starts[0,"S",1]
    check([g for _,g in path] == ([2] if precheck else [1,2]), "attempts", path)
    if not precheck:
        check(path[0][0]+sample == begin, "probe overlaps sample")
    check(all(t >= end or t < begin for attempts in starts.values() for t,_ in attempts),
          "probe overlap", starts)
    check(all(row[0] == "delivered" for row in rows.values()), "handover failed", rows)
    if control is not None:
        check(rows[0,"C",1][3] == 1 and starts[0,"C",1][0][1] == 2, "control")
    return end, min(r[1] for r in rows.values()), max(r[1] for r in rows.values())


def costs():
    check((cost(84,1),cost(84,2),cost(128,2)) == (30,56,84), "wire budget")
    for precheck,both,size in [(False,True,84),(False,False,84),
                               (True,False,84),(True,False,128)]:
        free = 0
        successes = []
        for n in range(10):
            release = n*5*SECOND
            grant, first, free = paid(free,release,precheck=precheck,both=both,
                                      control={0:2*SECOND,1:10*SECOND}.get(n),size=size)
            check(grant < first <= free, "probe counted as delivery")
            successes.append(first)
        print("ten",precheck,both,size,successes,free)
        expected = {(False,True,84):3278,(False,False,84):2718,
                    (True,False,84):2276,(True,False,128):3116}
        check(max(successes) == expected[precheck,both,size], "ten-node bound")
    for gap in (0,58*SECOND):
        grant, first, _ = paid(0,gap,precheck=False,both=False,control=None)
        check((grant-gap,first-gap) == (214,258), "first use", grant, first)
    # Simultaneous requests at the end of charged, isolated detection.
    slot = cost(84,2)
    for mode, expected in [(15,(122,78)),(21,(46,124))]:
        # Both modes see the same two complete rounds, including both B checks.
        at = 4*slot
        events = [physical(0,2),busy(0,at),route(2*slot,2),route(at,2),
                  job(at,"S",1,1800),job(at,"C",1,400)]
        rows, starts, _ = run("paid tie",events,at+300,timed=mode)
        pair = tuple(rows[0,k,1][1]-at for k in "SC")
        check(pair == expected, "paid tie", pair)
    # Two misses at both gateways: after the charged windows neither can serve.
    window = 2*cost(84,2)
    events = [physical(0,0),busy(0,2*window),route(window,0),route(2*window,0),
              job(1,"C",1,400),job(1,"S",1,600)]
    rows, starts, _ = run("both down",events,500,timed=21)
    check(not any(starts.values()) and rows[0,"C",1][:2] == ("expired",401)
          and rows[0,"S",1][0] == "pending", "unqualified route")
    # Missing B observation must not refresh or prematurely revoke B.
    for t,expected in [(4994,2),(4995,None)]:
        events = [(4900,"A",0,0,0,0),(t,"A",0,0,0,0),job(t-2,"S",1,600)]
        rows, starts, _ = run("B ttl",events,5100,timed=21)
        check((starts[0,"S",1][0][1] if any(starts.values()) else None) == expected, "B expiry")


def energy():
    # Increment over sleep for a node-originated round trip, including timeout RX.
    for factor in (1,2):
        ticks = dict(tx=12*factor,rx=12*factor+4,uart=2*factor)
        check(sum(ticks.values()) == cost(84,factor), "energy occupancy")
        joules = sum((WATTS[k]-WATTS["sleep"])*v for k,v in ticks.items())/SECOND
        for period in (60,120):
            extra = joules*24/period
            print("incremental Wh/day",factor,period,extra)
            if factor == 2:
                check(0.885+extra > 1 and (0.741+extra > 1) == (period == 60),
                      "Q4 sensitivity")


if __name__ == "__main__":
    from exit_budget import review
    boundaries()
    costs()
    energy()
    for mode in (20,21,23):
        review(mode)
