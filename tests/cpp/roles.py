"""Mixed node roles, fixed site-wide control pressure. Synthetic only."""
from exit_budget import review
from handover import cost
from evidence import plan
from mixed import SECOND, check


def profile(controllers, items):
    layout = (5,)*(8-controllers)+(items,)*controllers
    first = 8-controllers
    def audit(mode, rows, starts, spans, power, gap):
        for n in range(8):
            commands = sum(1 for node,k,i in rows if node == n and k == "C")
            check(commands == (8640//controllers if n >= first else 0), "control distribution")
            check(sum(1 for node,k,i in rows if node == n and k == "S") ==
                  (4320 if layout[n] else 0), "unexpected sample")
        paid,credits,expired = plan(spans,{},cost(84,2),100*SECOND)
        check(not credits and not expired, "probe coverage", expired)
        check(len(paid) == 8 and min(paid) > 0, "silent node omitted")
        for policy in ("target","all"):
            daily = [v+p*0.736/10800 for v,p in zip(power[policy+"_nodes"],paid)]
            # Keep expected energy overruns visible. A green regression is
            # not a device pass, even with a shorter telemetry payload.
            over = items > 0 and (policy == "all" or controllers == 2 or items >= 5)
            check((max(daily[first:]) > 1) == over, "Q4 control", controllers,items,policy,daily)
            print("daily",controllers,items,policy,max(daily[:first]),max(daily[first:]),
                  sum(daily),sum(paid),flush=True)
    s,c,drain,power = review(15,nodes=8,observer=audit,recovery_gap=8*cost(84,2),
                             layout=layout,controllers=controllers)
    batches = 4320*sum(bool(k) for k in layout)
    check(s["delivered"] == batches and s["saved_ok"] == batches//144, "sample accounting")
    check(c["generated"] == 8640 and c["expired"] == 60, "control accounting")
    print("load",controllers,items,batches,s["active_steps"]/s["horizon"],drain/SECOND,
          c["delivered"],c["unknown"],c["p95"]/SECOND,c["p99"]/SECOND,flush=True)
    return s["active_steps"],max(power["target_nodes"][first:])


if __name__ == "__main__":
    results = [profile(4,k) for k in (0,1,2,5)]
    check(all(a[0] < b[0] and a[1] < b[1] for a,b in zip(results,results[1:])),
          "sample length sensitivity")
    for k in (0,1,2):
        profile(2,k)
