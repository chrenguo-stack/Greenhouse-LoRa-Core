"""One mixed-role trace. Check the scheduling boundary, not RF performance."""
from exit_budget import review
from handover import cost
from mixed import DAY, MINUTE, SECOND, check


def verify(rows, starts, probes):
    width = cost(84,2)
    check(len(probes) == 24, "incomplete rounds")
    for day in range(3):
        due = day*DAY+910*MINUTE+60+100*SECOND
        burst = probes[8*day:8*day+8]
        check([n for _,n,_ in burst] == list(range(8)), "probe order")
        check(all(w == width for _,_,w in burst), "probe cost")
        check(due <= burst[0][0] and burst[-1][0]+width <= due+25*SECOND, "probe expiry")
        submitted = due+48
        stop = next(t+w for t,_,w in burst if t <= submitted < t+w)
        minute = 911+1440*day
        keys = [(n,"C",minute) for n in (6,7)]
        check(starts[keys[0]][0][0] == stop, "did not yield after a probe")
        for k in keys:
            status,end,_,effects = rows[k]
            check(status == "delivered" and effects == 1 and end < submitted+10*SECOND,
                  "late or repeated command",k)
        check(len(starts[keys[0]]) == (2 if day == 0 else 1), "retry")
        print("recovery round",day+1,(burst[-1][0]+width-due)/SECOND,
              "control seconds",[(rows[k][1]-submitted)/SECOND for k in keys])


if __name__ == "__main__":
    # Four sample-only, two control-only, two mixed. Keep both control targets.
    s,c,drain,_ = review(15,nodes=8,layout=(5,5,5,5,0,0,1,2),controllers=4,
                         probe_audit=verify)
    check(s["delivered"] == 25920 and s["saved_ok"] == 180 and c["generated"] == 8640,
          "role workload")
    print("max drain seconds",drain/SECOND)
