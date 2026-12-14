"""Live Python/C++ frame and transaction comparisons; report the first failing input."""
import json
from pathlib import Path
import random
import subprocess
import sys
from zlib import crc32

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root))
from simulator.frames import Frame, FrameError, decode, encode
from simulator.transaction_demo import cases
from simulator.transactions import Command, Receipt


def check(executable, inputs, expected):
    lines = subprocess.check_output(executable, input="\n".join(inputs), text=True).splitlines()
    for case, want, got in zip(inputs, expected, lines, strict=True):
        if want != got:
            raise AssertionError({"input": case, "python": want, "cpp": got})


def frames():
    vectors = json.loads((root / "tests/vectors/sim07.json").read_text())
    inputs, expected = [], []

    def add(raw):
        raw = bytes(raw)
        inputs.append(raw.hex() or "-")
        try:
            expected.append(encode(decode(raw)).hex())
        except FrameError as exc:
            expected.append(str(exc))

    for v in vectors["invalid"]:
        add(bytes.fromhex(v["hex"]))
    for v in vectors["valid"]:
        raw = bytes.fromhex(v["hex"])
        add(raw)
        for pos in range(len(raw)):
            add(raw[:pos])
            for bit in range(8):
                changed = bytearray(raw)
                changed[pos] ^= 1 << bit
                add(changed)
                if pos < len(raw) - 4:
                    changed[-4:] = crc32(changed[:-4]).to_bytes(4, "big")
                    add(changed)
    for seed in (7, 23, 61):
        rng = random.Random(seed)
        for i in range(200):
            payload = "".join(rng.choices("a温🌱\x00GL", k=18))
            c = Command("节点", rng.getrandbits(32), payload, 0, 100)
            message = c if i % 2 else Receipt(c, rng.randrange(100))
            add(encode(Frame(seed, rng.getrandbits(32), i + 1, message)))
    check([sys.argv[1], "compare"], inputs, expected)
    print(len(inputs), "frame results")


def transactions():
    inputs, expected = [], []
    requests = receipts = 0
    for label, number, result in cases():
        down, up = divmod(max(0, number - 1), 10)
        inputs.append(f"{label} {number} {down} {up}")
        c = Command("node", number, "sample", 6, 7 if label == "expired_in_flight" else 60)
        row = [label, str(number)]
        executed = None
        answered = set()
        for step in result.trace:
            if step.action == "send":
                frame = Frame(1, step.attempt, step.attempt, c)
                requests += 1
            elif step.action in ("execute", "cached") and step.attempt not in answered:
                # The C++ window suppresses exact copies within one attempt.
                answered.add(step.attempt)
                if step.action == "execute":
                    executed = step.time
                frame = Frame(2, step.attempt, step.attempt, Receipt(c, executed))
                receipts += 1
            else:
                continue
            row.append(f"{step.time}:{step.gateway}:{encode(frame).hex()}")
        row.extend([result.status, str(result.end), str(result.executions),
                    str(result.receipt.executed_at) if result.receipt else "-"])
        expected.append(" ".join(row))
    if len(inputs) != 605:
        raise AssertionError("SIM-06 case count changed")
    check([sys.argv[2]], inputs, expected)
    print(len(inputs), "transactions", requests, "requests", receipts, "receipts")


frames()
transactions()
