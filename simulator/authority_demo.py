"""Two gateway views, delayed notifications, failback and restart."""

import csv
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

from .authority import Authority, View
from .health import Probe
from .recovery import Journal
from .transactions import Command


def replay(stream):
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow("tick boot version active source seen_boot seen_version id result effects".split())
    effects = []
    views = {g: View("n") for g in ("A", "B")}

    def send(controller, source, number):
        current = controller.state
        seen = views[source].state
        action, _ = controller.receive(source, seen, Command("n", number, "sample", 5, 50))
        writer.writerow([controller.now, current.boot, current.version, current.gateway,
                         source, seen.boot, seen.version, number, action, len(effects)])

    with TemporaryDirectory() as directory:
        path = Path(directory) / "node.db"
        Journal.create(path, "n", 4)
        with Journal(path, "n", effects.append) as journal:
            Authority.provision(journal)
            a = Authority(journal, 0)
            a.advance(0, a.boot, Probe("A", 1, -50), Probe("B", 1, -70))
            views["A"].update(a.advance(5, a.boot))
            send(a, "A", 1)
            a.advance(6, a.boot, Probe("A", 2))
            views["B"].update(a.advance(7, a.boot, Probe("A", 3)))
            send(a, "A", 2)
            send(a, "B", 1)
            a.advance(8, a.boot, Probe("A", 4, -30))
            send(a, "B", 2)
            a.advance(9, a.boot, Probe("B", 2))
            a.advance(10, a.boot, Probe("B", 3))
            send(a, "A", 3)
            send(a, "B", 3)
            views["A"].update(a.state)
            send(a, "A", 3)
        with Journal(path, "n", effects.append) as journal:
            a = Authority(journal, 10)
            a.advance(10, a.boot, Probe("A", 1, -50))
            send(a, "A", 3)
            a.advance(15, a.boot)
            send(a, "A", 3)
            views["A"].update(a.state)
            send(a, "A", 3)


if __name__ == "__main__":
    replay(sys.stdout)
