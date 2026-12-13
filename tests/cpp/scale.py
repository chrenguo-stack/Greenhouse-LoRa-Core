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
        check(small[2][policy][0] > large[2][policy][0], "per-node control concentration")
        check(small[2][policy][1] < large[2][policy][1], "fleet energy")


def same_work():
    _,c,_,power = review(15,nodes=8,keep_targets=True)
    check(c["generated"] == 6912 and c["expired"] == 48, "removed nodes only")
    check(round(power["target"][0],4) == 0.7413 and round(power["all"][0],4) == 0.8532,
          "matched workload estimate")
    print("same workload",c["delivered"],c["unknown"],power)


def contention():
    for precheck,both,size in [(False,True,84),(False,False,84),
                               (True,False,84),(True,False,128)]:
        free = 0
        for n in range(10):
            _,first,free = paid(free,n*5*SECOND,precheck=precheck,both=both,
                                control={0:2*SECOND,1:10*SECOND}.get(n),size=size)
            if n in (7,9):
                print("handover",precheck,both,size,n+1,first/SECOND)
                expected = {(False,True,84):(2654,3278), (False,False,84):(2206,2718),
                            (True,False,84):(1852,2276), (True,False,128):(2524,3116)}
                check(first == expected[precheck,both,size][int(n == 9)], "serial handover")
    # Removing peers does not shorten a silent node's wait for its own traffic.
    _,first,_ = paid(0,58*SECOND,precheck=False,both=False,control=None)
    check(first == 2578 and first > 60*SECOND, "late first opportunity")


if __name__ == "__main__":
    contention()
    same_work()
    for mode in (14,15):
        compare(mode)
