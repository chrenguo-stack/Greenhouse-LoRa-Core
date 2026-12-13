"""Offline accounting only. No mutation of Router or the business trace."""
from bisect import bisect_right
from heapq import heappop, heappush
from typing import NamedTuple
from handover import cost
from mixed import DAY, MINUTE, SECOND, WATTS, check

TTL = 125*SECOND


class Path(NamedTuple):
    node: int
    gateway: int
    boot: int
    version: int
    generation: int


class Observation(NamedTuple):
    path: Path
    at: int
    kind: str
    strict: bool


def usable(event, path, now, last, observer):
    # Consumed synchronously from a trusted dispatcher, never from packet fields.
    return (observer == "controller" and event.strict and event.kind == "confirmed"
            and event.path == path and event.at == now and last < now < last+TTL)


def reserve(spans, start, deadline, width):
    """Earliest complete gap in sorted disjoint business intervals [a,b)."""
    i = bisect_right(spans,(start,float("inf")))
    if i:
        start = max(start,spans[i-1][1])
    while i < len(spans) and spans[i][0] < start+width:
        start = spans[i][1]
        i += 1
    return start if start+width <= deadline else None


def segments():
    # Exclude physical failure through qualification, including complete outages.
    start = 0
    for day in range(3):
        switch = day*DAY + 360*MINUTE
        lost = day*DAY + 900*MINUTE
        yield start,switch,1
        yield switch+120,lost,2
        start = lost+10*MINUTE+60
    yield start,3*DAY,1


def scope(node,gateway,segment):
    # Versions advance on A->B, B->none and none->A. Boot and D2 generation
    # are the fixed fixture values from mixed.cpp.
    return Path(node,gateway,1,segment+(segment-1)//2,5)


def plan(spans, evidence, width, lead):
    paid = [0]*8
    expired = credits = 0
    for version,(begin,end,gateway) in enumerate(segments(),1):
        # First discovery was five ticks before the workload origin.
        initial = begin if begin else -5
        queue = [(initial,n) for n in range(8)]
        free = begin
        while queue:
            last,n = heappop(queue)
            if last+lead >= end:
                continue
            deadline = min(last+TTL,end)
            slot = reserve(spans,max(free,last+lead),min(deadline,end-1),width)
            path = scope(n,gateway,version)
            times = evidence.get(path,())
            i = bisect_right(times,last)
            if i < len(times) and times[i] < deadline and (slot is None or times[i] <= slot):
                # Only an already completed exchange can cancel a queued check.
                credits += 1
                heappush(queue,(times[i],n))
            elif slot is not None:
                free = slot+width
                paid[n] += 1
                heappush(queue,(free,n))
            elif last+TTL < end:
                # No valid renewal. Stop this node for this segment, not a saving.
                expired += 1
    return paid,credits,expired


def analyze(mode, rows, starts, spans, power, recovery_gap):
    check(mode in (14,15) and len(rows) == 34560+8640, "Q-V1.1")
    periods = list(segments())
    visible = {"node":{}, "controller":{}}
    for key,(status,t,_,effects) in rows.items():
        n,kind,minute = key
        if kind != "C" or status != "delivered":
            continue
        sent,gateway = starts[key][-1]
        check(effects == 1 and sent < t < minute*MINUTE+13*SECOND, "ACK scope")
        version = next(v for v,(a,b,g) in enumerate(periods,1)
                       if a <= sent < t < b and g == gateway)
        path = scope(n,gateway,version)
        # The mixed replay does not run strict authentication. Calculate only
        # the hypothetical ceiling if every delivery passed strict validation.
        event = Observation(path,t,"confirmed",True)
        for actor,book in visible.items():
            if usable(event,path,t,sent,actor):
                book.setdefault(path,[]).append(t)
    for book in visible.values():
        for times in book.values():
            times.sort()
    check(not visible["node"] and sum(map(len,visible["controller"].values())) == 8538,
          "evidence visibility")
    factor = 1+mode%2
    width = cost(84,factor)
    joules = sum((WATTS[k]-WATTS["sleep"])*v for k,v in
                 dict(tx=12*factor,rx=12*factor+4,uart=2*factor).items())/SECOND
    if recovery_gap:
        check(recovery_gap == 8*width, "reservation length")
        for begin,_,_ in periods[2::2]:
            due = begin+100*SECOND
            check(reserve(spans,due,due+8*width,8*width) == due, "recovery conflict")
    for seconds in (60,100,120):
        lead = seconds*SECOND
        base = plan(spans,{},width,lead)
        check(plan(spans,visible["node"],width,lead) == base, "phantom node renewal")
        for actor,result in (("node",base),("conditional",plan(spans,visible["controller"],width,lead))):
            paid,credits,expired = result
            extra = max(paid)*joules/(3*3600)
            print("renewal",mode,recovery_gap,seconds,actor,"expired",expired,flush=True)
            if seconds == 120:
                check(expired > 0, "tight deadline unexpectedly feasible")
            if seconds == 100:
                if recovery_gap:
                    expected = (20344 if mode == 14 else 19971) if actor == "node" else 17132
                    check(not expired and sum(paid) == expected, "refresh count")
                    check(credits == (0 if actor == "node" else 8525), "credits")
                    low = power["all"][0]+min(paid)*joules/(3*3600)
                    check(low > 1 if mode == 15 else power["all"][0]+extra < 1, "Q4 range")
                elif actor == "node":
                    check(expired == (14 if mode == 14 else 24), "idle-only failure")
            if not expired:
                print("complete",sum(paid),credits,min(paid),max(paid),"extra",extra,
                      "target upper",power["target"][0]+extra,"all upper",power["all"][0]+extra)
