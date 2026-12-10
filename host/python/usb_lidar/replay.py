"""Reads recordings made with the web app (session-*.bin = the raw packet stream)."""
from __future__ import annotations

from collections.abc import Iterator
from pathlib import Path

from .protocol import Packet, Parser


def read_session(path: str | Path, parser: Parser | None = None) -> Iterator[Packet]:
    """Packets of a session-*.bin recording, in order. The recording starts with the
    device info and the LiDAR calibration, so it can be processed on its own."""
    parser = parser or Parser()
    with open(path, 'rb') as f:
        while chunk := f.read(1 << 16):
            yield from parser.push(chunk)
