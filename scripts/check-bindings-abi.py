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
SURFACE_EXCEPTIONS = {
    "go": {"termage_animation_set_source"},
}


def symbols(path: Path, pattern: re.Pattern[str]) -> set[str]:
    return set(pattern.findall(path.read_text(encoding="utf-8")))


def public_symbols(path: Path) -> set[str]:
    return symbols(path, PUBLIC_FUNCTION_RE)


def binding_symbols(path: Path) -> set[str]:
    return symbols(path, BINDING_SYMBOL_RE)


def binding_symbols_glob(
    root: Path, pattern: str, *, exclude_name_suffix: str | None = None
) -> set[str]:
    found: set[str] = set()
    for path in sorted(root.glob(pattern)):
        if not path.is_file():
            continue
        if exclude_name_suffix is not None and path.name.endswith(
            exclude_name_suffix
        ):
            continue
        found |= binding_symbols(path)
    return found


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    public = public_symbols(root / "include/termage.h")
    surfaces = {
        "cpp": binding_symbols_glob(root, "bindings/cpp/include/termage/*.hpp"),
        "rust-raw": binding_symbols(root / "bindings/rust/termage-sys/src/lib.rs"),
        "rust-safe": binding_symbols_glob(root, "bindings/rust/termage/src/*.rs"),
        "go": binding_symbols_glob(
            root,
            "bindings/go/*.go",
            exclude_name_suffix="_test.go",
        )
        | binding_symbols(root / "bindings/go/termage_cgo.h"),
    }

    failed = False
    for name, surface in surfaces.items():
        missing = sorted(public - SURFACE_EXCEPTIONS.get(name, set()) - surface)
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
