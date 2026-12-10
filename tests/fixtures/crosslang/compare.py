#!/usr/bin/env python3
"""Compare language-program stdout against the checked-in FNV-1a contract."""

from __future__ import annotations

import argparse
from pathlib import Path


FNV_OFFSET_BASIS = 0xCBF29CE484222325
FNV_PRIME = 0x100000001B3
MASK64 = (1 << 64) - 1


def fnv1a64(data: bytes) -> int:
    value = FNV_OFFSET_BASIS
    for byte in data:
        value ^= byte
        value = (value * FNV_PRIME) & MASK64
    return value


def read_golden(path: Path) -> dict[str, int]:
    values: dict[str, int] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        language, digest = line.split()
        values[language] = int(digest, 16)
    return values


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--golden", type=Path, required=True)
    parser.add_argument("outputs", nargs="+", metavar="LANG=PATH")
    args = parser.parse_args()

    expected = read_golden(args.golden)
    seen: set[str] = set()
    for item in args.outputs:
        if "=" not in item:
            raise SystemExit(f"invalid output specification: {item!r}")
        language, path_text = item.split("=", 1)
        if language not in expected:
            raise SystemExit(f"missing golden hash for {language}")
        if language in seen:
            raise SystemExit(f"duplicate output for {language}")
        data = Path(path_text).read_bytes()
        actual = fnv1a64(data)
        if actual != expected[language]:
            raise SystemExit(
                f"{language}: FNV-1a mismatch: "
                f"got {actual:016x}, want {expected[language]:016x}"
            )
        seen.add(language)
        print(f"ok: {language} fnv1a64={actual:016x} bytes={len(data)}")

    missing = set(expected) - seen
    if missing:
        raise SystemExit(f"missing language output(s): {', '.join(sorted(missing))}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
