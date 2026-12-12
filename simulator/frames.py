"""SIM-07 complete datagrams. CRC detects corruption, not sender identity."""

from binascii import crc32
from dataclasses import dataclass, field
from struct import Struct

from .transactions import Command, Receipt


MAGIC = b"GL"
VERSION = 1
REQUEST, RECEIPT = 1, 2
HEADER = Struct(">2sBBHIIH")
_BODY = Struct(">BIIII")
_CRC = Struct(">I")
_OVERHEAD = HEADER.size + _BODY.size + _CRC.size
MIN_LENGTH = _OVERHEAD + 2
MAX_LENGTH = 128
WINDOW = 64


class FrameError(ValueError):
    """A rejected frame or invalid stream registration."""


@dataclass(frozen=True)
class Frame:
    session: int
    sequence: int
    attempt: int
    message: Command | Receipt

    @property
    def kind(self) -> int:
        return RECEIPT if isinstance(self.message, Receipt) else REQUEST

    @property
    def command(self) -> Command:
        return self.message.command if isinstance(self.message, Receipt) else self.message


def _uint(value: int, name: str, *, bits=32, minimum=0):
    if type(value) is not int or not minimum <= value < (1 << bits):
        raise FrameError(name)


def _text(value: str, limit: int, reason: str) -> bytes:
    if not isinstance(value, str) or not 1 <= len(value) <= limit:
        raise FrameError(reason)
    try:
        data = value.encode("utf-8")
    except UnicodeEncodeError as error:
        raise FrameError("utf8") from error
    if len(data) > limit:
        raise FrameError(reason)
    return data


def _check_fields(kind, session, attempt, issued, expires, executed):
    if type(kind) is not int or kind not in (REQUEST, RECEIPT):
        raise FrameError("kind")
    _uint(session, "session", minimum=1)
    _uint(attempt, "attempt", bits=16, minimum=1)
    _uint(issued, "issued")
    _uint(expires, "expires")
    if issued >= expires:
        raise FrameError("validity")
    if kind == REQUEST and executed != 0:
        raise FrameError("request_time")
    if kind == RECEIPT and (type(executed) is not int or not issued <= executed < expires):
        raise FrameError("receipt_time")


def encode(frame: Frame) -> bytes:
    """Encode a command or its complete receipt, rejecting out-of-range values."""
    cmd = frame.command
    if not isinstance(cmd, Command):
        raise FrameError("message")
    executed = frame.message.executed_at if isinstance(frame.message, Receipt) else 0
    _check_fields(frame.kind, frame.session, frame.attempt, cmd.issued, cmd.expires, executed)
    _uint(frame.sequence, "sequence")
    _uint(cmd.number, "number")
    node = _text(cmd.node, 32, "node_length")
    payload = _text(cmd.payload, MAX_LENGTH - _OVERHEAD - len(node), "payload")
    size = _OVERHEAD + len(node) + len(payload)
    header = HEADER.pack(MAGIC, VERSION, frame.kind, size, frame.session, frame.sequence, frame.attempt)
    body = _BODY.pack(len(node), cmd.number, cmd.issued, cmd.expires, executed)
    data = header + body + node + payload
    return data + _CRC.pack(crc32(data))


def decode(data: bytes) -> Frame:
    """Accept exactly one datagram. No trailing bytes and no partial state."""
    if not isinstance(data, bytes) or not MIN_LENGTH <= len(data) <= MAX_LENGTH:
        raise FrameError("length")
    magic, version, kind, size, session, seq, attempt = HEADER.unpack_from(data)
    if magic != MAGIC:
        raise FrameError("magic")
    if version != VERSION:
        raise FrameError("version")
    if size != len(data):
        raise FrameError("length")
    if crc32(data[:-_CRC.size]) != _CRC.unpack_from(data, -_CRC.size)[0]:
        raise FrameError("crc")

    n, number, issued, expires, executed = _BODY.unpack_from(data, HEADER.size)
    _check_fields(kind, session, attempt, issued, expires, executed)
    if not 1 <= n <= 32:
        raise FrameError("node_length")
    if n >= size - _OVERHEAD:
        raise FrameError("payload")
    start = HEADER.size + _BODY.size
    try:
        node = data[start:start + n].decode("utf-8")
        payload = data[start + n:-_CRC.size].decode("utf-8")
    except UnicodeDecodeError as error:
        raise FrameError("utf8") from error
    cmd = Command(node, number, payload, issued, expires)
    return Frame(session, seq, attempt, cmd if kind == REQUEST else Receipt(cmd, executed))


@dataclass(frozen=True)
class Received:
    gateway: str
    frame: Frame


@dataclass
class _Window:
    session: int
    highest: int = -1
    seen: dict[int, bytes] = field(default_factory=dict)

    def admit(self, seq: int, data: bytes) -> bool:
        if seq <= self.highest - WINDOW:
            raise FrameError("too_old")
        if seq in self.seen:
            if self.seen[seq] != data:
                raise FrameError("conflict")
            return False
        if seq > self.highest:
            self.highest = seq
            self.seen = {k: v for k, v in self.seen.items() if k > seq - WINDOW}
        self.seen[seq] = data
        return True


class Receiver:
    """Single-threaded ingress shared by all gateways for the same streams."""

    def __init__(self):
        self._streams: dict[tuple[str, int], _Window] = {}

    def register(self, node: str, kind: int, session: int) -> None:
        """A trusted simulation input, never inferred from an incoming frame."""
        _text(node, 32, "node_length")
        if type(kind) is not int or kind not in (REQUEST, RECEIPT):
            raise FrameError("kind")
        _uint(session, "session", minimum=1)
        key = node, kind
        current = self._streams.get(key)
        if current is not None:
            if session < current.session:
                raise FrameError("session")
            if session == current.session:
                return
        self._streams[key] = _Window(session)

    def receive(self, gateway: str, data: bytes) -> Received | None:
        """Return None for identical copies, raise FrameError for rejection."""
        if not isinstance(gateway, str) or not gateway:
            raise FrameError("gateway")
        frame = decode(data)
        stream = self._streams.get((frame.command.node, frame.kind))
        if stream is None or stream.session != frame.session:
            raise FrameError("session")
        if not stream.admit(frame.sequence, data):
            return None
        return Received(gateway, frame)
