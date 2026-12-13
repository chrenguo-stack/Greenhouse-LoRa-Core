"""Single-writer host model for a bounded per-node execution journal."""

import sqlite3
from pathlib import Path

from .transactions import Command, Receipt


CUTS = ("before_prepare_commit", "before_effect", "after_effect",
        "before_result_commit", "after_result_commit")


class PowerLoss(Exception):
    """Stop this simulated boot. Uncommitted SQLite changes roll back."""


class Journal:
    @staticmethod
    def create(path: Path, node: str, capacity: int):
        if not isinstance(node, str) or not node or type(capacity) is not int or capacity < 1:
            raise ValueError("expected node and positive capacity")
        path.touch(exist_ok=False)
        db = sqlite3.connect(path)
        try:
            with db:
                db.execute("CREATE TABLE state(node TEXT PRIMARY KEY, capacity INTEGER, "
                           "clock INTEGER, highest INTEGER)")
                db.execute("CREATE TABLE commands(number INTEGER PRIMARY KEY, payload TEXT, "
                           "issued INTEGER, expires INTEGER, executed INTEGER)")
                db.execute("INSERT INTO state VALUES (?, ?, -1, -1)", (node, capacity))
        finally:
            db.close()

    def __init__(self, path: Path, node: str, effect, *, cut=None):
        if cut is not None and cut not in CUTS:
            raise ValueError("unknown interruption")
        self.node, self.effect, self.cut = node, effect, cut
        self.db = sqlite3.connect(path.resolve().as_uri() + "?mode=rw", uri=True,
                                  isolation_level="IMMEDIATE")
        try:
            self.db.execute("PRAGMA synchronous=FULL")
            if self.db.execute("PRAGMA integrity_check").fetchall() != [("ok",)]:
                raise sqlite3.DatabaseError("journal integrity check failed")
            if self.db.execute("SELECT node FROM state").fetchall() != [(node,)]:
                raise ValueError("wrong journal")
        except Exception:
            self.db.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.db.close()

    def _interrupt(self, point):
        if self.cut == point:
            raise PowerLoss(point)

    def query(self, cmd: Command, now: int):
        return self._check(cmd, now, prepare=False)

    def _check(self, cmd, now, *, prepare):
        if cmd.node != self.node or type(now) is not int or now < 0:
            raise ValueError("invalid node or time")
        with self.db as db:
            changed = db.execute("UPDATE state SET clock=? WHERE clock<=?", (now, now))
            if changed.rowcount != 1:
                raise ValueError("clock moved backwards")
            db.execute("DELETE FROM commands WHERE expires<=?", (now,))
            if not cmd.issued <= now < cmd.expires:
                return "expired_request", None
            row = db.execute("SELECT payload, issued, expires, executed FROM commands "
                             "WHERE number=?", (cmd.number,)).fetchone()
            if row:
                if row[:3] != (cmd.payload, cmd.issued, cmd.expires):
                    return "conflict", None
                if row[3] is None:
                    return "unknown", None
                return "cached", Receipt(cmd, row[3])
            capacity, highest = db.execute("SELECT capacity, highest FROM state").fetchone()
            if cmd.number <= highest:
                return "stale", None
            if not prepare:
                return "absent", None
            if db.execute("SELECT count(*) FROM commands").fetchone()[0] >= capacity:
                return "full", None
            db.execute("INSERT INTO commands VALUES (?, ?, ?, ?, NULL)",
                       (cmd.number, cmd.payload, cmd.issued, cmd.expires))
            db.execute("UPDATE state SET highest=?", (cmd.number,))
            self._interrupt("before_prepare_commit")
        return "prepared", None

    def accept(self, cmd: Command, now: int) -> tuple[str, Receipt | None]:
        result = self._check(cmd, now, prepare=True)
        if result[0] != "prepared":
            return result
        self._interrupt("before_effect")
        self.effect(cmd)
        self._interrupt("after_effect")
        with self.db as db:
            changed = db.execute("UPDATE commands SET executed=? WHERE number=? AND executed IS NULL",
                                 (now, cmd.number))
            if changed.rowcount != 1:
                raise sqlite3.DatabaseError("missing preparation")
            self._interrupt("before_result_commit")
        self._interrupt("after_result_commit")
        return "execute", Receipt(cmd, now)
