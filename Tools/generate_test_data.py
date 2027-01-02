#!/usr/bin/env python3
"""Regenerates the generated files in Tests/Data/ (Docs/design/13-Testing.md section 13.3.1)."""

import struct
import sys
import zlib
from pathlib import Path

DATA_DIRECTORY = Path(__file__).resolve().parent.parent / "Tests" / "Data"


def encode_png(width: int, height: int, rgba: bytes) -> bytes:
    """Encodes 8-bit RGBA pixels as an sRGB PNG."""

    def chunk(kind: bytes, payload: bytes) -> bytes:
        checksum = zlib.crc32(kind + payload)
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", checksum)

    stride = width * 4
    # Every row starts with filter type 0 (none).
    rows = b"".join(b"\0" + rgba[y * stride:(y + 1) * stride] for y in range(height))
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"sRGB", b"\0")
            + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def make_checker(size: int, squares: int) -> bytes:
    """Alternating #202020 (alpha 0) and #E0E0E0 (alpha 255) squares, dark in the top-left corner."""
    cell = size // squares
    dark, light = bytes((0x20, 0x20, 0x20, 0x00)), bytes((0xE0, 0xE0, 0xE0, 0xFF))
    return b"".join(light if (x // cell + y // cell) % 2 else dark for y in range(size) for x in range(size))


def main() -> int:
    textures = DATA_DIRECTORY / "Textures"
    textures.mkdir(parents=True, exist_ok=True)
    (textures / "Checker_256.png").write_bytes(encode_png(256, 256, make_checker(256, 8)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
