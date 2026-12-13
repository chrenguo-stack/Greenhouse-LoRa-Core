"""Compare only the archived SIM-11 and SIM-12 cases implemented in CORE-04."""
import csv
from pathlib import Path
import subprocess
import sys

docs = Path(__file__).resolve().parents[2] / "docs"
for mode, filename in (("queue", "SIM_11_trace.csv"), ("recovery", "SIM_12_trace.csv")):
    with (docs / filename).open() as stream:
        expected = list(csv.reader(stream))[1:]
    output = subprocess.check_output([sys.argv[1], mode], text=True)
    actual = list(csv.reader(output.splitlines()))
    if sorted(expected) != sorted(actual):
        raise AssertionError((mode, expected, actual))
    print(mode, len(actual), "matching records")
