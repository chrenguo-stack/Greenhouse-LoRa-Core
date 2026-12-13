"""Recompute SIM-04 delivery and energy from one replay, with synthetic powers."""

import argparse
import csv
import sys
from math import fsum

from .energy import STATES, gateway, project, senders, uart_seconds
from .listening_demo import comparisons, handoff_networks


TICK_S = uart_seconds(24, 9600, 10)
WATTS = dict(tx=1.0, uart=0.10, idle=0.06, rx=0.20, wake=0.40, sleep=0.01)


def experiments():
    for case, mode, radio, rows in comparisons():
        yield case, mode, {"A": radio}, rows, None
    for mode, radios, rows, (outage,) in handoff_networks():
        yield "handoff", mode, radios, rows, outage


def _device_row(case, mode, role, name, reading):
    return [case, mode, role, name, round(reading.queue_s, 9),
            *(round(reading.seconds[s], 9) for s in STATES),
            *(round(reading.state_j[s], 9) for s in STATES),
            round(reading.joules, 9), round(reading.wh, 12), round(reading.mean_w, 9)]


def _supply_row(mode, role, name, mean_w, usable_wh, sun_h, efficiency):
    p = project(mean_w, usable_wh, sun_h, efficiency)
    return [mode, role, name, round(mean_w, 9), round(p.daily_wh, 9),
            round(p.dark_h, 3) if p.dark_h is not None else "unbounded",
            round(48 * mean_w, 9), round(72 * mean_w, 9),
            round(p.panel_w, 6) if p.panel_w is not None else "no_sun"]


def replay(stream, view="summary", *, usable_wh=10, sun_h=3, efficiency=0.75, watts=WATTS):
    writer = csv.writer(stream, lineterminator="\n")
    if view == "devices":
        writer.writerow(["case", "mode", "role", "device", "queue_s",
                         *(s + "_s" for s in STATES), *(s + "_j" for s in STATES),
                         "total_j", "total_wh", "mean_w"])
    elif view == "supply":
        writer.writerow("mode role device mean_w daily_wh dark_h wh_48h wh_72h panel_w".split())
    elif view == "summary":
        writer.writerow("case mode seconds messages delivered delivery_pct reached recovery_s "
                        "sender_j gateway_j total_j total_wh j_per_delivery".split())
    else:
        raise ValueError("unknown view")

    for case, mode, radios, rows, outage in experiments():
        # Only extrapolate the illustrative staggered cycle, never a single failure.
        if view == "supply" and case != "staggered":
            continue
        until = radios["A"].until
        listeners = {k: gateway(r, TICK_S, watts) for k, r in radios.items()}
        nodes = senders(rows, until, TICK_S, watts)
        if view != "summary":
            devices = ((role, name, r) for role, group in (("gateway", listeners), ("sender", nodes))
                       for name, r in sorted(group.items()))
            for role, name, r in devices:
                if view == "devices":
                    writer.writerow(_device_row(case, mode, role, name, r))
                else:
                    writer.writerow(_supply_row(mode, role, name, r.mean_w,
                                                usable_wh, sun_h, efficiency))
            continue
        recovery = None
        if outage:
            start, end = outage
            recovery = "unrecovered" if end is None else round((end - start) * TICK_S, 9)
        delivered = sum(r.delivered for r in rows)
        reached = len({r.report.node for r in rows if r.delivered})
        sender_j = fsum(r.joules for r in nodes.values())
        gateway_j = fsum(r.joules for r in listeners.values())
        total = sender_j + gateway_j
        writer.writerow([case, mode, until * TICK_S, len(rows), delivered,
                         round(100 * delivered / len(rows), 2), reached, recovery,
                         round(sender_j, 9), round(gateway_j, 9), round(total, 9),
                         round(total / 3600, 12), round(total / delivered, 9) if delivered else None])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--view", choices=("summary", "devices", "supply"), default="summary")
    parser.add_argument("--usable-wh", type=float, default=10, help="usable battery Wh per device")
    parser.add_argument("--sun-h", type=float, default=3, help="peak-sun hours per day")
    parser.add_argument("--efficiency", type=float, default=0.75, help="solar to battery efficiency")
    args = parser.parse_args()
    if args.view == "supply":
        try:
            project(1, args.usable_wh, args.sun_h, args.efficiency)
        except ValueError as exc:
            parser.error(str(exc))
    replay(sys.stdout, **vars(args))
