"""Pass independent SIM-07 fields and frozen wire bytes to the host executable."""
import json
from pathlib import Path
import subprocess
import sys

vectors = json.loads((Path(__file__).parents[1] / "vectors/sim07.json").read_text())
rows = []
for v in vectors["valid"]:
    executed = v["executed_at"]
    rows.append(" ".join(map(str, (
        "ok", v["hex"], v["session"], v["sequence"], v["attempt"],
        v["node"].encode().hex(), v["number"], v["issued"], v["expires"],
        v["payload"].encode().hex(), -1 if executed is None else executed,
    ))))
for v in vectors["invalid"]:
    rows.append(f'{v["reason"]} {v["hex"]}')
subprocess.run([sys.argv[1], "vectors"], input="\n".join(rows), text=True, check=True)
