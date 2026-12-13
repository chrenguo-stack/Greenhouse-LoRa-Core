"""DESIGN-05 evidence visibility and shared-channel budget regression."""
from exit_budget import review
from handover import cost, paid
from mixed import SECOND, busy, check, job, run
from evidence import Path, Observation, usable, reserve, analyze


def boundaries():
    path = Path(0,1,1,1,1)
    ack = Observation(path,100,"confirmed",True)
    check(usable(ack,path,100,0,"controller"), "strict current ACK")
    for actor in ("node","other"):
        check(not usable(ack,path,100,0,actor), "wrong observer")
    for i in range(len(path)):
        changed = list(path)
        changed[i] += 1
        check(not usable(ack,Path(*changed),100,0,"controller"), "wrong scope",i)
    for kind in ("sample","sent","cached","duplicate","unknown","expired","source","auth"):
        check(not usable(ack._replace(kind=kind),path,100,0,"controller"), kind)
    check(not usable(ack._replace(strict=False),path,100,0,"controller"), "trusted fixture")
    check(not usable(ack,path,101,0,"controller") and
          not usable(ack,path,100,100,"controller"), "late or repeated")
    check(not usable(ack._replace(at=125*SECOND),path,125*SECOND,0,"controller"),
          "stale path")
    # A long uninterrupted reservation would block an arbitrary urgent request.
    width = cost(84,2)
    for count,outcome in ((8,"expired"),(1,"delivered")):
        rows,_,_ = run("urgent during probe",[busy(0,count*width),job(1,"C",1,400)],
                       500,timed=15)
        check(rows[0,"C",1][0] == outcome, "uninterruptible batch")
    # Stop after one probe, serve the burst, and reserve the remaining seven.
    # Confirm the sample queued during the burst can start only after all eight.
    for count in (1,2):
        resume = width+count*78
        finish = resume+7*width
        events = [busy(0,width),busy(resume,finish),job(1,"S",1,1800,0,7)]
        events.extend(job(1,"C",1,400,0,n) for n in range(count))
        rows,starts,_ = run("yield between probes",events,finish+100,nodes=8,timed=15)
        check(all(rows[n,"C",1][0] == "delivered" and rows[n,"C",1][3] == 1
                  for n in range(count)), "burst expired")
        check(rows[count-1,"C",1][1] == resume and finish < 25*SECOND and
              starts[7,"S",1] == [(finish,1)], "unpaid or overlapping probe")
    check(reserve([(10,20),(25,35)],0,10,10) == 0, "exact fit")
    check(reserve([(10,20),(25,35)],1,45,10) == 35, "skip short gap")
    check(reserve([(10,20),(25,35)],1,44,10) is None, "expired in queue")
    _,first,_ = paid(0,58*SECOND,precheck=False,both=False,control=None)
    check(first == 2578, "missing late failure")


if __name__ == "__main__":
    boundaries()
    for mode in (14,15):
        review(mode,nodes=8,observer=analyze)
        print("reserved gap", mode, flush=True)
        review(mode,nodes=8,observer=analyze,recovery_gap=8*cost(84,1+mode%2))
