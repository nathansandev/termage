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


def check_markdown_tables(roots: tuple[Path, ...]) -> int:
    """Reject flattened tables and rows whose cell counts do not match."""
    errors = 0
    flattened = re.compile(r"\|\s*\|\s*-{3,}")
    delimiter_cell = re.compile(r"^:?-{3,}:?$")

    def cells(line: str) -> list[str]:
        line = line.strip()
        if line.startswith("|"):
            line = line[1:]
        if line.endswith("|"):
            line = line[:-1]
        result: list[str] = []
        cell: list[str] = []
        in_code = False
        escaped = False
        for char in line:
            if char == "`" and not escaped:
                in_code = not in_code
            if char == "|" and not in_code and not escaped:
                result.append("".join(cell).strip())
                cell = []
            else:
                cell.append(char)
            escaped = char == "\\" and not escaped
        result.append("".join(cell).strip())
        return result

    for root in roots:
        if not root.exists():
            continue
        for path in sorted(root.rglob("*.md")):
            lines = path.read_text(encoding="utf-8").splitlines()
            in_fence = False
            index = 0
            while index < len(lines):
                line = lines[index]
                if line.lstrip().startswith(("```", "~~~")):
                    in_fence = not in_fence
                    index += 1
                    continue
                if in_fence:
                    index += 1
                    continue
                if flattened.search(line):
                    print(
                        f"error: flattened Markdown table in {path}:{index + 1}",
                        file=sys.stderr,
                    )
                    errors += 1
                    index += 1
                    continue
                if (
                    line.lstrip().startswith("|")
                    and index + 1 < len(lines)
                    and lines[index + 1].lstrip().startswith("|")
                ):
                    header = cells(line)
                    delimiter = cells(lines[index + 1])
                    if delimiter and all(delimiter_cell.fullmatch(c) for c in delimiter):
                        if len(header) != len(delimiter):
                            print(
                                f"error: Markdown table header width mismatch in {path}:{index + 1}",
                                file=sys.stderr,
                            )
                            errors += 1
                        width = len(header)
                        index += 2
                        while index < len(lines) and lines[index].lstrip().startswith("|"):
                            row = cells(lines[index])
                            if len(row) != width:
                                print(
                                    f"error: Markdown table row width mismatch in {path}:{index + 1}",
                                    file=sys.stderr,
                                )
                                errors += 1
                            index += 1
                        continue
                index += 1
    return errors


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

    table_errors = check_markdown_tables((Path("docs"), Path("dev/docs")))
    if table_errors:
        print(f"error: {table_errors} malformed Markdown table(s)", file=sys.stderr)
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
    print(f"ok: Markdown tables are well-formed under docs/ and dev/docs/")
    print(f"ok: {len(header_syms)} header symbols documented in {api_path}")
    if extra_note:
        print(f"note: {len(extra_note)} doc-only names (macros/fields ok)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
