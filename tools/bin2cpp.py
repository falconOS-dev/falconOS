"""Embed a binary file as a C++ byte array + size."""

from __future__ import annotations

import sys
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 4:
        print("usage: bin2cpp.py INPUT OUTPUT_CPP SYMBOL", file=sys.stderr)
        return 2
    source = Path(sys.argv[1])
    output = Path(sys.argv[2])
    symbol = sys.argv[3]

    data = source.read_bytes()
    output.parent.mkdir(parents=True, exist_ok=True)

    lines = [
        f"// generated from {source.name}; do not edit",
        f"extern \"C\" const unsigned char {symbol}[] = {{",
    ]
    for offset in range(0, len(data), 16):
        chunk = data[offset : offset + 16]
        lines.append("    " + ", ".join(str(byte) for byte in chunk) + ",")
    lines.append("};")
    lines.append(f"extern \"C\" const unsigned long long {symbol}Size = {len(data)}ULL;")
    output.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
