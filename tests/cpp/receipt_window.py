"""R06 fixed host checks. Service reservations are not routing observations."""
from exit_budget import review
from handover import cost
from mixed import DAY, MINUTE, SECOND, busy, check, job, route, run
from wake import physical


def silence():
    # Physical failure at zero, 58 s until first sample, or no business at all.
    width = cost(84, 2)
    release = 58*SECOND
    for proactive in (False, True):
        start = 48*SECOND if proactive else release+2+56
        ready = start+3*width
        events = [physical(0,2),busy(start,ready),(start+width,"A",0,0,0,0),route(ready,2)]
        if proactive:
            empty, _, _ = run("silent",events,MINUTE+1,timed=25)
            check(not empty and ready < MINUTE, "no business success on silence")
        rows, starts, _ = run("late",events+[job(release,"S",1,30*MINUTE)],70*SECOND,timed=25)
        status, end, _, _ = rows[0,"S",1]
        check(status == "delivered" and [g for _,g in starts[0,"S",1]] ==
              ([2] if proactive else [1,2]), "attempts")
        check((end <= MINUTE) == proactive, "late first service", end)
        print("proactive",proactive,"ready",ready/SECOND,"first",end/SECOND)


def workload(mode, concentrated):
    probes = []
    layout = (5,)*6+(1,1) if concentrated else None
    s,c,drain,power = review(mode,nodes=8,slot=61,layout=layout,
                             controllers=2 if concentrated else None, maintenance=probes)
    check(s["generated"] == s["delivered"] == 34560 and s["saved_ok"] == 240, "samples")
    check(c["generated"] == 8640 and c["expired"] == 60, "control")
    width = cost(84,1+mode%2)
    check(len(probes) == 3*DAY//(6*SECOND), "missing reservations")
    lag = []
    for i,(at,n,w) in enumerate(probes):
        check(n == i%8 and w == width, "phase or width")
        lag.append(at-i*6*SECOND)
    check(min(lag) >= 0 and max(lag)+width <= 6*SECOND, "slot spill",max(lag))
    print("case",mode,concentrated,"lag",max(lag)/SECOND,"drain",drain/SECOND,
          "busy",(s["active_steps"]+width*len(probes))/(3*DAY),
          "target/all",power["target"][0],power["all"][0],flush=True)


if __name__ == "__main__":
    silence()
    for m in (24,25):
        workload(m,False)
        workload(m,True)
