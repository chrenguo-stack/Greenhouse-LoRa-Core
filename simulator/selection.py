"""Deterministic selection over an already qualified snapshot."""

from hashlib import sha256
from typing import Mapping, Optional


def select_gateway(
    node: str,
    candidates: Mapping[str, int],
    active: Optional[str] = None,
    tolerance_db: int = 3,
) -> Optional[str]:
    """Keep a healthy path, or select from the strongest signal band."""
    if not isinstance(node, str) or not node:
        raise ValueError("missing node name")
    if type(tolerance_db) is not int or tolerance_db < 0:
        raise ValueError("invalid tolerance")
    for name, signal in candidates.items():
        if not isinstance(name, str) or not name or type(signal) is not int:
            raise ValueError("invalid candidate")
    if not candidates:
        return None
    if active in candidates:
        return active

    cutoff = max(candidates.values()) - tolerance_db
    group = (name for name, signal in candidates.items() if signal >= cutoff)
    seed = node.encode("utf-8")
    prefix = len(seed).to_bytes(4, "big") + seed

    def rank(name: str):
        return sha256(prefix + name.encode("utf-8")).digest(), name

    return min(group, key=rank)
