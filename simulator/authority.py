"""Node-owned path revisions with independently delayed gateway views."""

from dataclasses import dataclass

from .frames import REQUEST, RECEIPT, Frame, Receiver, decode
from .health import Monitor, Probe
from .recovery import Journal
from .transactions import Command, Receipt


@dataclass(frozen=True)
class Notice:
    node: str
    boot: int
    version: int
    gateway: str | None

    def __post_init__(self):
        if (type(self.boot) is not int or self.boot < 1
                or type(self.version) is not int or self.version < 0):
            raise ValueError("invalid path revision")

    @property
    def order(self):
        return self.boot, self.version


class View:
    """A gateway's last known state for one node."""

    def __init__(self, node: str):
        self.node = node
        self.state = None

    def update(self, notice: Notice) -> bool:
        if notice.node != self.node:
            raise ValueError("wrong node")
        if self.state and notice.order <= self.state.order:
            if notice.order == self.state.order and notice != self.state:
                raise ValueError("conflicting path notice")
            return False
        self.state = notice
        return True


class Authority:
    """One serialized event loop per node. Reboot invalidates every prior path."""

    @staticmethod
    def provision(journal: Journal):
        # Initialization is explicit. Never recreate a missing counter at boot.
        with journal.db as db:
            db.execute("CREATE TABLE authority(boot INTEGER NOT NULL)")
            db.execute("INSERT INTO authority VALUES (0)")

    def __init__(self, journal: Journal, started: int, **options):
        self.journal = journal
        self.monitor = Monitor(journal.node, **options)
        self.started = started
        self.now = None
        with journal.db as db:
            self._clock(started)
            if db.execute("UPDATE authority SET boot=boot+1").rowcount != 1:
                raise ValueError("invalid boot counter")
            self.boot = self._boot()
        self.state = Notice(journal.node, self.boot, 0, None)

    def _boot(self):
        rows = self.journal.db.execute("SELECT boot FROM authority").fetchall()
        if len(rows) != 1 or type(rows[0][0]) is not int or rows[0][0] < 1:
            raise ValueError("invalid boot counter")
        return rows[0][0]

    def _clock(self, now):
        if type(now) is not int or now < 0:
            raise ValueError("invalid time")
        changed = self.journal.db.execute("UPDATE state SET clock=? WHERE clock<=?", (now, now))
        if changed.rowcount != 1:
            raise ValueError("clock moved backwards")

    def advance(self, now: int, boot: int, *probes: Probe) -> Notice:
        if type(boot) is not int or boot != self.boot:
            raise ValueError("wrong probe session")
        with self.journal.db:
            self._clock(now)
            if self.boot != self._boot():
                raise ValueError("obsolete controller")
            snapshots = self.monitor.step(now - self.started, *probes)
        # Even a missed gap followed by selection of the same name revokes
        # the old grant. Publish only the last decision for this tick.
        for snapshot in snapshots:
            if snapshot.active != self.state.gateway:
                self.state = Notice(self.journal.node, self.boot, self.state.version + 1,
                                    snapshot.active)
        self.now = now
        return self.state

    def _reject(self, source, notice, cmd):
        if self.boot != self._boot() or self.now is None:
            raise ValueError("inactive controller")
        if self.state.gateway is None:
            return "no_path"
        if notice != self.state or source != self.state.gateway or cmd.node != self.state.node:
            return "stale_path"
        return None

    def receive(self, source: str, notice: Notice, cmd: Command):
        rejection = self._reject(source, notice, cmd)
        if rejection:
            return rejection, None
        return self.journal.accept(cmd, self.now)

    def valid_reply(self, source: str, notice: Notice, expected: Command, reply: Receipt) -> bool:
        if self._reject(source, notice, expected) or not isinstance(reply, Receipt):
            return False
        return self.journal.query(expected, self.now) == ("cached", reply)

    def receive_frame(self, receiver: Receiver, source: str, notice: Notice, data: bytes):
        """Check trusted path metadata before mutating the shared sequence window."""
        frame = decode(data)
        if frame.kind != REQUEST:
            return "wrong_kind", None
        rejection = self._reject(source, notice, frame.command)
        if rejection:
            return rejection, None
        # Keep Receiver's normal validation and session rules intact.
        if receiver.receive(source, data) is None:
            return "duplicate", None
        return self.journal.accept(frame.command, self.now)

    def matches_ack(self, source: str, notice: Notice, expected: Command,
                    waiting_attempt: int, frame: Frame) -> bool:
        """Additional check for an already decoded and session-checked receipt."""
        return (frame.kind == RECEIPT and frame.attempt == waiting_attempt
                and self.valid_reply(source, notice, expected, frame.message))
