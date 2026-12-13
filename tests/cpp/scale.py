"""Compare two gateway deployments at fixed aggregate control demand."""
from exit_budget import review
from handover import paid
from mixed import SECOND, check


def compare(mode):
    results = {}
    for nodes in (10,8):
        s,c,drain,power = review(mode,nodes=nodes)
        check(s["delivered"] == nodes*4320 and s["saved_ok"] == nodes*30,
              "missing samples",nodes)
        check(c["generated"] == 8640 and c["expired"] == 60, "control load")
        results[nodes] = s["active_steps"],s["total_peak"],power
        print("scale",mode,nodes,s["active_steps"]/s["horizon"],s["total_peak"],
              drain/SECOND,c["delivered"],c["unknown"],c["p95"]/SECOND,
              c["p99"]/SECOND,power)
    large,small = results[10],results[8]
    check(small[0] < large[0] and small[1] < large[1], "channel and queue")
    for policy in ("target","all"):
        check(small[2][policy][1] < large[2][policy][1], "fleet energy")


def contention():
    for precheck,both,size in [(False,True,84),(False,False,84),
                               (True,False,84),(True,False,128)]:
        free = 0
        for n in range(10):
            _,first,free = paid(free,n*5*SECOND,precheck=precheck,both=both,
                                control={0:2*SECOND,1:10*SECOND}.get(n),size=size)
            if n in (7,9):
                print("handover",precheck,both,size,n+1,first/SECOND)
                if not precheck and not both:
                    check((first <= 60*SECOND) == (n == 7), "on-demand handover")


if __name__ == "__main__":
    contention()
    for mode in (14,15):
        compare(mode)
