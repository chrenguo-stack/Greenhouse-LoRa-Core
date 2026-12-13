"""DESIGN-01 sizing and synthetic shared-service experiments, not a device driver."""
from collections import Counter
from dataclasses import dataclass
import unittest


def time_safe(issued, expires, estimate, error):
    """The entire uncertainty interval must fit inside [issued, expires)."""
    return 0 <= error <= estimate and issued <= estimate - error and estimate + error < expires


@dataclass(frozen=True)
class Job:
    kind: str
    ready: int
    duration: int
    lifetime: int


def replay(priority, sample_interval):
    # Non-preemptive service. Both limits include the active job.
    capacity = {"sample": 4, "control": 2}
    jobs = ([Job("sample", t, 6, 40) for t in range(0, 600, sample_interval)] +
            [Job("control", t, 4, 16) for t in range(3, 600, 20)])
    jobs.sort(key=lambda j: (j.ready, j.kind))
    waiting, finished = [], {}
    peak = Counter()
    active = None
    due = 0
    cursor = 0

    def settle(job, status, t):
        if job in finished:
            raise AssertionError(("double disposition", job))
        finished[job] = status, t - job.ready

    for now in range(650):
        if active and now == due:
            settle(active, "delivered", now)
            active = None
        for job in waiting.copy():
            if now >= job.ready + job.lifetime:
                waiting.remove(job)
                settle(job, "expired", now)
        while cursor < len(jobs) and jobs[cursor].ready == now:
            job = jobs[cursor]
            cursor += 1
            occupied = sum(w.kind == job.kind for w in waiting) + int(
                active is not None and active.kind == job.kind)
            if occupied >= capacity[job.kind]:
                settle(job, "full", now)
            else:
                waiting.append(job)
                peak[job.kind] = max(peak[job.kind], occupied + 1)
        if active or not waiting or 30 <= now % 100 < 40:
            continue
        index = next((i for i, job in enumerate(waiting)
                      if priority and job.kind == "control"), 0)
        active = waiting.pop(index)
        due = now + active.duration

    if set(jobs) != finished.keys() or active or waiting:
        raise AssertionError("unaccounted jobs")
    result = {}
    for kind in capacity:
        outcomes = [v for j, v in finished.items() if j.kind == kind]
        counts = Counter(status for status, _ in outcomes)
        latency = max((dt for status, dt in outcomes if status == "delivered"), default=0)
        late = sum(status == "delivered" and dt >= job.lifetime
                   for job, (status, dt) in finished.items() if job.kind == kind)
        result[kind] = (counts["delivered"], counts["full"], counts["expired"],
                        peak[kind], latency, late)
    return result


class DesignBudgets(unittest.TestCase):
    def test_limits(self):
        # Hypothetical common envelope, no wire version assigned.
        prefix = sum((2, 1, 1, 2))  # marker, version, kind, length
        identifiers = 3 * 4 + 5 * 8  # domain/key/gateway, node/boot/path/session/sequence
        common = prefix + identifiers + 16  # authentication tag
        self.assertEqual(common, 74)
        self.assertEqual(128 - common - (8 + 2 + 3 * 8), 20)
        self.assertEqual((128 - common - (8 + 8 + 1)) // 9, 4)
        self.assertEqual((2**32 - 1) // 40, 107374182)
        self.assertEqual(128 * 64 * 2 * 19, 311296)

    def test_time(self):
        self.assertTrue(time_safe(10, 20, 12, 2))
        self.assertFalse(time_safe(10, 20, 11, 2))
        self.assertTrue(time_safe(10, 20, 17, 2))
        self.assertFalse(time_safe(10, 20, 18, 2))
        self.assertFalse(time_safe(10, 20, 15, -1))
        # Slot >= service + two endpoint errors + busy jitter.
        self.assertEqual(6 + 2 * 2 + 1, 11)

    def test_mixed(self):
        for interval in (10, 6):
            for priority in (False, True):
                rows = replay(priority, interval)
                if priority:
                    self.assertEqual(rows["control"], (30, 0, 0, 1, 9, 0))
                if interval == 6:
                    self.assertEqual(rows["sample"][1], 25 if priority else 8)
                    self.assertEqual(rows["control"][2], 0 if priority else 26)
                print(interval, "priority" if priority else "fifo", rows)
                for kind, count, capacity in (("sample", 600 // interval, 4), ("control", 30, 2)):
                    self.assertEqual(sum(rows[kind][:3]), count)
                    self.assertLessEqual(rows[kind][3], capacity)


if __name__ == "__main__":
    unittest.main()
