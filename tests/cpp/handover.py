"""DESIGN-05: handover contention and serialized, paid probe windows."""
from mixed import MINUTE, SECOND, busy, check, job, route, run
from wake import physical


def collision(offset, mode=21):
    waits = []
    for second in range(60):
        fault = 47 + SECOND*second
        events = [job(0,"S",0,1800),job(MINUTE,"S",1,1800),physical(fault,2),
                  route(fault+60,2),route(fault+120,2)]
        events.extend(job(MINUTE+offset,"C",1,400,0,n) for n in (1,2))
        rows, starts, _ = run("tie",events,3100,nodes=3,timed=mode)
        check(all(r[0] == "delivered" for r in rows.values()), "lost job", rows)
        check(all(rows[n,"C",1][3] == 1 for n in (1,2)), "control effect")
        success = min(t for k,(_,t,_,_) in rows.items() if starts[k][-1][1] == 2)
        sample = rows[0,"S",1][1]
        check(starts[0,"S",1][-1][1] == 2, "grant")
        waits.append((success-fault,sample-fault,
                      max(rows[n,"C",1][1] for n in (1,2))-MINUTE-offset))
    peaks = tuple(map(max,zip(*waits)))
    print("collision",mode,offset,peaks)
    return peaks


def boundaries():
    check(collision(0,15)[:2] == (2431,2553), "baseline")
    check(collision(0)[:2] == (2399,2399), "tie")
    check(collision(-1)[0] > MINUTE, "no preemption")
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


if __name__ == "__main__":
    boundaries()
