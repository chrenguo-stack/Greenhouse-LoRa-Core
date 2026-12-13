"""R06: distinguish actual reachability from qualified routing observations."""
from mixed import SECOND, check, job, route, run


def physical(at, mask):
    return (at, "F", 0, mask, 0, 0)


def edges():
    # A single timeout with a valid standby is not a handover.
    rows, starts, _ = run("one miss", [route(1,2),job(2,"S",1,400),route(60,3)],
                          150,timed=15)
    check(starts[0,"S",1] == [(4,1)], "single miss")
    # A genuine outage is not visible to the router until both misses arrive.
    rows, starts, _ = run("unobserved", [physical(1,2),route(10,2),route(35,2),
                          job(1,"S",1,400),physical(80,3),route(81,3),job(120,"S",2,400)],
                          200,timed=15)
    check([g for _,g in starts[0,"S",1]] == [1,2] and starts[0,"S",2][0][1] == 2,
          "early switch or preemption")
    check(rows[0,"S",1][0] == "delivered", "retry")
    for loss in (10,65):  # before execution vs after execution but before ACK
        rows, starts, _ = run("in flight", [job(0,"C",1,400),physical(loss,2),
                              route(loss+1,2),route(loss+3,2)],250,timed=15)
        check([g for _,g in starts[0,"C",1]] == [1,2] and rows[0,"C",1][3] == 1
              and rows[0,"C",1][0] == "delivered", "exactly one effect", rows)
    rows, starts, _ = run("too late", [physical(0,2),route(80,2),route(160,2),
                          job(0,"S",1,400)],300,timed=15)
    check(rows[0,"S",1][0] == "failed" and len(starts[0,"S",1]) == 3,
          "late discovery must not invent delivery")
    rows, starts, _ = run("no route", [physical(0,0),route(1,0),route(2,0),
                          job(3,"C",1,400),job(4,"S",1,800),physical(410,1),route(450,1)],
                          600,timed=15)
    check(rows[0,"C",1][:2] == ("expired",403) and not starts.get((0,"C",1))
          and starts[0,"S",1] == [(450,1)], "recovery or expiry")


if __name__ == "__main__":
    edges()
