"""Reopen the journal twice after interrupting one command."""

import csv
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

from .recovery import CUTS, Journal, PowerLoss
from .transactions import Command


def replay(stream):
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow("case before_retry retry second_retry effects executed_at".split())
    cmd = Command("n", 7, "sample", 6, 30)
    for cut in (*CUTS, None):
        with TemporaryDirectory() as directory:
            path = Path(directory) / "node.db"
            Journal.create(path, cmd.node, 2)
            effects = []
            try:
                with Journal(path, cmd.node, effects.append, cut=cut) as db:
                    db.accept(cmd, 7)  # Discard the first ACK if it exists.
            except PowerLoss:
                pass
            with Journal(path, cmd.node, effects.append) as db:
                before, _ = db.query(cmd, 13)
                retry, receipt = db.accept(cmd, 14)
            with Journal(path, cmd.node, effects.append) as db:
                again, repeated = db.accept(cmd, 16)
            if len(effects) > 1 or repeated != receipt:
                raise ValueError("inconsistent replay", cut)
            writer.writerow([cut or "ack_lost", before, retry, again, len(effects),
                             receipt.executed_at if receipt else None])


if __name__ == "__main__":
    replay(sys.stdout)
