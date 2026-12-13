"""Offline consistency checks. No product thresholds or release authority."""
import csv
from pathlib import Path
import unittest

TABLE = Path(__file__).resolve().parents[2] / "docs/DESIGN_05_results.csv"
CASES = ("base10", "base6", "burst1", "burst2", "burst4", "slot0", "slot10", "slot11", "slot12")


def audit(rows):
    index = {(r["case"], r["kind"]): r for r in rows}
    if len(index) != len(rows) or set(index) != {(c, k) for c in CASES for k in "SC"}:
        raise ValueError("missing or duplicate scenario")
    for case in CASES:
        sample, control = (index[case, k] for k in "SC")
        for field in ("total_peak", "active_steps", "horizon"):
            if sample[field] != control[field]:
                raise ValueError((case, field))
        long_run = case.startswith("slot")
        for r in (sample, control):
            counts = {k: int(v) for k, v in r.items() if k not in ("case", "kind") and v != "-"}
            outcomes = "local delivered full replaced expired failed unknown pending".split()
            if min(counts.values()) < 0 or sum(counts[k] for k in outcomes) != counts["generated"]:
                raise ValueError((case, r["kind"], "conservation"))
            if not (counts["saved_ok"] <= counts["saved"] and
                    counts["saved_ok"] + counts["live_ok"] == counts["delivered"] and
                    counts["p95"] <= counts["p99"] <= counts["worst"] and
                    counts["active_steps"] <= counts["horizon"]):
                raise ValueError((case, r["kind"], "metrics"))
            if r is control:
                if counts["delivered"] > counts["effects"] or counts["peak"] > 2:
                    raise ValueError((case, "control"))
            elif counts["unknown"] or counts["effects"] or counts["peak"] > (16 if long_run else 4):
                raise ValueError((case, "sample"))
        if long_run:
            # Count forced double ACK losses independently, excluding commands
            # whose entire lifetime fell inside the midnight outage.
            losses = sum((i+n) % 199 == 0 for i in range(576) if i not in (287, 288)
                         for n in range(19))
            if (int(control["unknown"]) < losses or int(control["generated"]) != 576*19
                    or int(sample["generated"]) != 2880*19):
                raise ValueError((case, "denominator or unknown"))


class ExitAudit(unittest.TestCase):
    def setUp(self):
        with TABLE.open() as stream:
            self.rows = list(csv.DictReader(stream))

    def test_archive(self):
        audit(self.rows)

    def test_damage(self):
        for bad in (self.rows[:-1], self.rows+[self.rows[0]]):
            with self.assertRaises(ValueError):
                audit(bad)
        self.rows[-1]["active_steps"] = "0"
        with self.assertRaises(ValueError):
            audit(self.rows)

    def test_unknown_is_not_confirmation(self):
        row = self.rows[-1]
        for name in ("delivered", "live_ok"):
            row[name] = str(int(row[name])+int(row["unknown"]))
        row["unknown"] = "0"
        with self.assertRaises(ValueError):
            audit(self.rows)

    def test_slot_guard(self):
        # Service estimates from D05. Sweep the complete D01 integer error box.
        for service, lower_bound in ((6,11), (8,13), (10,15)):
            for slot in range(10, 16):
                overlaps = [max(0, left + service + busy - (slot + right))
                            for left in range(-2,3) for right in range(-2,3)
                            for busy in (0,1)]
                self.assertEqual(max(overlaps), max(0, lower_bound-slot))
                self.assertEqual(not any(overlaps), slot >= lower_bound)


if __name__ == "__main__":
    unittest.main()
