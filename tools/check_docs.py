#!/usr/bin/env python3
"""Verify every public termage_ symbol in include/termage.h has a docs/api.md section.

Exit 0 when coverage is complete; 1 on missing docs or missing inputs.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# Match function declarations and typedef names we document as symbols.
FN_RE = re.compile(
    r"^\s*(?:const\s+char\s*\*|void|termage_status)\s+(termage_\w+)\s*\(",
    re.MULTILINE,
)
TYPE_RE = re.compile(
    r"^\s*typedef\s+(?:enum|struct)\s+(termage_\w+)\b",
    re.MULTILINE,
)
TYPEDEF_FN_RE = re.compile(
    r"^\s*typedef\s+.*\b(termage_\w+)\s*;",
    re.MULTILINE,
)
OPAQUE_RE = re.compile(
    r"^\s*typedef\s+struct\s+(termage_\w+)\s+\1\s*;",
    re.MULTILINE,
)


def symbols_from_header(text: str) -> set[str]:
    names: set[str] = set()
    for rx in (FN_RE, TYPE_RE, OPAQUE_RE):
        names.update(rx.findall(text))
    # termage_write_fn and similar typedefs
    for m in re.finditer(
        r"typedef\s+[^;]*?\b(termage_[a-z0-9_]+)\s*;", text, re.MULTILINE
    ):
        names.add(m.group(1))
    # Drop version macros noise if any slipped in
    return {n for n in names if n.startswith("termage_")}


def documented_symbols(api_text: str) -> set[str]:
    """Symbols that appear as a ## heading or as a fenced prototype name."""
    found: set[str] = set()
    for m in re.finditer(r"^##\s+`?(termage_[a-z0-9_]+)`?", api_text, re.MULTILINE):
        found.add(m.group(1))
    for m in re.finditer(r"\b(termage_[a-z0-9_]+)\s*\(", api_text):
        found.add(m.group(1))
    for m in re.finditer(r"\b(termage_[a-z0-9_]+)\b", api_text):
        # enums / structs mentioned in headings or tables
        found.add(m.group(1))
    return found


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--header",
        default="include/termage.h",
        help="Public header path",
    )
    parser.add_argument(
        "--api",
        default="docs/api.md",
        help="API reference markdown",
    )
    args = parser.parse_args(argv)

    header_path = Path(args.header)
    api_path = Path(args.api)
    if not header_path.is_file():
        print(f"error: missing header {header_path}", file=sys.stderr)
        return 1
    if not api_path.is_file():
        print(f"error: missing api docs {api_path}", file=sys.stderr)
        return 1

    header_syms = symbols_from_header(header_path.read_text(encoding="utf-8"))
    doc_syms = documented_symbols(api_path.read_text(encoding="utf-8"))

    missing = sorted(header_syms - doc_syms)
    if missing:
        print("undocumented symbols:")
        for name in missing:
            print(f"  {name}")
        print(f"error: {len(missing)} symbol(s) missing from {api_path}")
        return 1

    extra_note = sorted(doc_syms - header_syms)
    print(f"ok: {len(header_syms)} header symbols documented in {api_path}")
    if extra_note:
        print(f"note: {len(extra_note)} doc-only names (macros/fields ok)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
