"""DESIGN-05 evidence visibility and shared-channel budget regression."""
from exit_budget import review
from handover import paid
from mixed import SECOND, check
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
    check(reserve([(10,20),(25,35)],0,10,10) == 0, "exact fit")
    check(reserve([(10,20),(25,35)],1,45,10) == 35, "skip short gap")
    check(reserve([(10,20),(25,35)],1,44,10) is None, "expired in queue")
    _,first,_ = paid(0,58*SECOND,precheck=False,both=False,control=None)
    check(first == 2578, "missing late failure")


if __name__ == "__main__":
    boundaries()
    for mode in (14,15):
        review(mode,nodes=8,observer=analyze)
