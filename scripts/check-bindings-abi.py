#!/usr/bin/env python3
"""Check that every public C ABI function is represented by every binding."""

from __future__ import annotations

import re
import sys
from pathlib import Path


PUBLIC_FUNCTION_RE = re.compile(
    r"(?m)^[ \t]*(?!\*)"
    r"(?:[A-Za-z_]\w*[ \t]*\*?[ \t]+|\*[ \t]*)+"
    r"(termage_[a-z0-9_]+)[ \t]*\("
)
BINDING_SYMBOL_RE = re.compile(r"\b(termage_[a-z0-9_]+)\b")


def symbols(path: Path, pattern: re.Pattern[str]) -> set[str]:
    return set(pattern.findall(path.read_text(encoding="utf-8")))


def public_symbols(path: Path) -> set[str]:
    return symbols(path, PUBLIC_FUNCTION_RE)


def binding_symbols(path: Path) -> set[str]:
    return symbols(path, BINDING_SYMBOL_RE)


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    public = public_symbols(root / "include/termage.h")
    surfaces = {
        "cpp": binding_symbols(root / "bindings/cpp/include/termage/termage.hpp"),
        "rust-raw": binding_symbols(root / "bindings/rust/termage-sys/src/lib.rs"),
        "rust-safe": binding_symbols(root / "bindings/rust/termage/src/context.rs")
        | binding_symbols(root / "bindings/rust/termage/src/animation.rs")
        | binding_symbols(root / "bindings/rust/termage/src/image.rs")
        | binding_symbols(root / "bindings/rust/termage/src/error.rs")
        | binding_symbols(root / "bindings/rust/termage/src/lib.rs"),
        "go": binding_symbols(root / "bindings/go/termage/termage.go"),
    }

    failed = False
    for name, surface in surfaces.items():
        missing = sorted(public - surface)
        if missing:
            failed = True
            print(f"{name}: missing {', '.join(missing)}", file=sys.stderr)
        else:
            print(f"ok: {name} covers {len(public)} public termage_* functions")

    if failed:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
