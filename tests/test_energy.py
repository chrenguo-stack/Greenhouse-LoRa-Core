import unittest
from dataclasses import replace

from simulator.channel import Report, Retry, simulate
from simulator.energy import gateway, integrate, project, senders, uart_seconds
from simulator.listening import Listener


WATTS = dict(tx=1, uart=0.1, idle=0.06, rx=0.2, wake=0.4, sleep=0.01)


class IntegrationTests(unittest.TestCase):
    def test_uart_time(self):
        self.assertEqual(uart_seconds(24, 9600, 10), 0.025)
        self.assertEqual(uart_seconds(0, 9600, 10), 0)
        self.assertAlmostEqual(uart_seconds(3, 115200, 11), 33 / 115200)
        for args in [(24, 0, 10), (-1, 100, 10), (1, 20, True), (3.5, 9600, 10)]:
            with self.assertRaises(ValueError):
                uart_seconds(*args)

    def test_one_watt_hour(self):
        reading = integrate(3600, 1, WATTS, tx=3600)
        self.assertEqual(reading.joules, 3600)
        self.assertEqual(reading.wh, 1)
        self.assertEqual(reading.mean_w, 1)

    def test_mixed_states_and_sleep_residual(self):
        r = integrate(10, 0.5, WATTS, tx=3, idle=2, uart=1)
        self.assertEqual(r.seconds["sleep"], 2)
        self.assertAlmostEqual(r.joules, 1.5 + 0.06 + 0.05 + 0.02)
        self.assertEqual(sum(r.seconds.values()), 5)

    def test_gateway_listening_is_not_per_frame(self):
        radio = Listener(25, period=10, width=6, offsets=(2,), wake=2)
        r = gateway(radio, 1, WATTS)
        self.assertEqual((r.seconds["rx"], r.seconds["wake"], r.seconds["sleep"]), (9, 6, 10))
        self.assertAlmostEqual(r.joules, 9 * 0.2 + 6 * 0.4 + 10 * 0.01)

    def test_invalid_inputs(self):
        for ticks in [dict(tx=9, idle=2), dict(tx=-1), dict(idle=True),
                      dict(rx=1.5), dict(queue=1), dict(sleep=3)]:
            with self.assertRaises(ValueError):
                integrate(10, 1, WATTS, **ticks)
        for bad in (0, -1, float("nan"), float("inf"), True):
            with self.assertRaises(ValueError):
                integrate(10, bad, WATTS)
        for bad in (-1, float("nan"), float("inf"), True):
            with self.assertRaises(ValueError):
                integrate(10, 1, dict(WATTS, tx=bad))

    def test_collisions_retries_and_queue(self):
        batch = [Report(n, 1, 0, 4, uart=2) for n in "AB"] + [Report("A", 2, 1, 1)]
        rows = simulate(batch, Retry(max_retries=1, delay=3))
        costs = senders(reversed(rows), 20, 1, WATTS)
        self.assertEqual(costs["A"].queue_s, 14)
        self.assertEqual(costs["B"].queue_s, 0)
        self.assertEqual(costs["A"].seconds, dict(tx=9, uart=4, idle=3, rx=0, wake=0, sleep=4))
        self.assertEqual(costs["B"].seconds["sleep"], 5)
        self.assertAlmostEqual(costs["A"].joules, 9 + 0.4 + 0.18 + 0.04)

    def test_truncated_or_overlapping_sender(self):
        row, = simulate([Report("A", 1, 0, 3)])
        malformed = replace(row, attempts=(replace(row.attempts[0], start=1),))
        for batch, horizon in [([row], 2), ([row, row], 6), ([malformed], 6)]:
            with self.assertRaises(ValueError):
                senders(batch, horizon, 1, WATTS)


class SupplyTests(unittest.TestCase):
    def test_budget_at_one_watt(self):
        budget = project(1, usable_wh=48, sun_h=4, efficiency=0.75)
        self.assertEqual(budget.daily_wh, 24)
        self.assertEqual(budget.dark_h, 48)
        self.assertEqual(budget.panel_w, 8)

    def test_darkness_and_zero_load(self):
        self.assertIsNone(project(1, 10, 0, 0.75).panel_w)
        self.assertEqual(project(0, 10, 0, 0.75).panel_w, 0)
        self.assertIsNone(project(0, 10, 3, 0.75).dark_h)

    def test_invalid_supply(self):
        for args in [(-1, 10, 3, 0.75), (1, -1, 3, 1), (1, 10, 25, 1),
                     (1, 10, 3, 0), (1, 10, 3, 1.1), (1, 10, float("nan"), 0.8)]:
            with self.assertRaises(ValueError):
                project(*args)


class ReplayTests(unittest.TestCase):
    @staticmethod
    def csv_rows(replay, **options):
        from csv import DictReader
        from io import StringIO

        stream = StringIO()
        replay(stream, **options)
        stream.seek(0)
        return list(DictReader(stream))

    def test_compare_every_sim04_result(self):
        from simulator import energy_demo, listening_demo
        rows = self.csv_rows(energy_demo.replay)
        previous = self.csv_rows(listening_demo.replay)
        self.assertEqual(len(rows), 24)
        for row, original in zip(rows, previous, strict=True):
            for field in ("case", "mode", "delivered", "reached"):
                self.assertEqual(row[field], original[field])
            raw = original["recovery"]
            if raw.isdigit():
                self.assertAlmostEqual(float(row["recovery_s"]), int(raw) * 0.025)
            else:
                self.assertEqual(row["recovery_s"], raw)
            n = int(row["delivered"])
            self.assertEqual(float(row["delivery_pct"]), round(100 * n / int(row["messages"]), 2))
            if n:
                self.assertAlmostEqual(float(row["j_per_delivery"]), float(row["total_j"]) / n)
            else:
                self.assertEqual(row["j_per_delivery"], "")

    def test_every_device_conserves_time_and_energy(self):
        from collections import Counter
        from simulator import energy_demo
        from simulator.energy import STATES
        totals = Counter()
        devices = self.csv_rows(energy_demo.replay, view="devices")
        self.assertEqual(len(devices), 20 * 7 + 4 * 3)
        for row in devices:
            duration = 0.75 if row["case"] == "handoff" else 10
            seconds = [float(row[s + "_s"]) for s in STATES]
            self.assertAlmostEqual(sum(seconds), duration)
            self.assertGreaterEqual(min(seconds), 0)
            expected = sum(float(row[s + "_s"]) * WATTS[s] for s in STATES)
            self.assertAlmostEqual(sum(float(row[s + "_j"]) for s in STATES), expected)
            self.assertAlmostEqual(float(row["total_j"]), expected)
            self.assertAlmostEqual(float(row["total_wh"]) * 3600, expected)
            self.assertAlmostEqual(float(row["mean_w"]) * duration, expected)
            totals[row["case"], row["mode"], row["role"]] += expected
        for row in self.csv_rows(energy_demo.replay):
            for role in ("sender", "gateway"):
                self.assertAlmostEqual(float(row[role + "_j"]), totals[row["case"], row["mode"], role])
            self.assertAlmostEqual(float(row["total_j"]), float(row["sender_j"]) + float(row["gateway_j"]))

    def test_replay_matches_published_results(self):
        from io import StringIO
        from pathlib import Path
        from simulator.energy_demo import replay
        stream = StringIO()
        replay(stream)
        path = Path(__file__).resolve().parents[1] / "docs/SIM_05_results.csv"
        self.assertEqual(stream.getvalue(), path.read_text(encoding="utf-8"))

    def test_supply_and_power_sensitivity(self):
        from simulator.energy_demo import replay
        base = self.csv_rows(replay, view="supply")
        doubled = self.csv_rows(replay, view="supply", sun_h=0,
                                watts={state: 2 * w for state, w in WATTS.items()})
        self.assertEqual(len(base), 5 * 7)
        for a, b in zip(base, doubled, strict=True):
            self.assertAlmostEqual(float(a["daily_wh"]) * 2, float(b["daily_wh"]))
            self.assertAlmostEqual(float(a["dark_h"]) / 2, float(b["dark_h"]), delta=0.001)
            self.assertEqual(b["panel_w"], "no_sun")
        self.assertEqual(base[0]["wh_72h"], "14.4")
