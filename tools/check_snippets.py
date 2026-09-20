#!/usr/bin/env python3
"""Compile documentation code snippets marked with ``snippet: <name>``.

Scans ``docs/*.md`` for fenced blocks that contain a machine-readable
``snippet: <name>`` marker. Each snippet is written to a temp file and
compile-checked:

* C (`` ```c ``): ``clang -std=c17 -Wall -Wextra -Wpedantic -Werror -c``
* Rust (`` ```rust ``): temp cargo lib depending on ``bindings/rust/termage``

Exit 0 when every snippet compiles; non-zero on extract or compile failure.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

# Marker inside a fenced block: `snippet: name` (comment or prose).
SNIPPET_MARKER_RE = re.compile(r"snippet:\s*([A-Za-z0-9_-]+)")
# Opening fence with a language tag (c, rust, …).
FENCE_OPEN_RE = re.compile(r"^```([A-Za-z0-9_+-]+)\s*$")
FENCE_CLOSE_RE = re.compile(r"^```\s*$")

SUPPORTED_LANGS = {"c": ".c", "rust": ".rs"}


def repo_root() -> Path:
    return Path(__file__).resolve().parent.parent


def extract_snippets(md_path: Path) -> list[tuple[str, str, str]]:
    """Return ``(name, lang, code)`` for every marked fence in *md_path*."""
    text = md_path.read_text(encoding="utf-8")
    lines = text.splitlines(keepends=True)
    found: list[tuple[str, str, str]] = []
    i = 0
    while i < len(lines):
        open_m = FENCE_OPEN_RE.match(lines[i].rstrip("\n"))
        if not open_m:
            i += 1
            continue
        lang = open_m.group(1).lower()
        body_start = i + 1
        j = body_start
        while j < len(lines) and not FENCE_CLOSE_RE.match(lines[j].rstrip("\n")):
            j += 1
        if j >= len(lines):
            print(
                f"error: {md_path}: unclosed fence opened at line {i + 1}",
                file=sys.stderr,
            )
            raise SystemExit(1)
        body = lines[body_start:j]
        # Marker may appear on any line of the fence body (usually first).
        name: str | None = None
        marker_idx: int | None = None
        for k, line in enumerate(body):
            m = SNIPPET_MARKER_RE.search(line)
            if m:
                name = m.group(1)
                marker_idx = k
                break
        if name is not None and marker_idx is not None:
            if lang not in SUPPORTED_LANGS:
                print(
                    f"error: {md_path}: snippet {name!r} has unsupported "
                    f"fence language {lang!r} (need c or rust)",
                    file=sys.stderr,
                )
                raise SystemExit(1)
            # From the marker line through the line before the closing fence.
            code = "".join(body[marker_idx:])
            found.append((name, lang, code))
        i = j + 1
    return found


def compile_c(name: str, code: str, tmp: Path, root: Path) -> None:
    src = tmp / f"{name}.c"
    src.write_text(code, encoding="utf-8")
    cmd = [
        "clang",
        "-std=c17",
        "-Wall",
        "-Wextra",
        "-Wpedantic",
        "-Werror",
        "-c",
        f"-I{root / 'include'}",
        "-o",
        "/dev/null",
        str(src),
    ]
    print(f"compile C snippet {name!r}: {' '.join(cmd)}")
    proc = subprocess.run(cmd, cwd=root, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout or "")
        sys.stderr.write(proc.stderr or "")
        print(f"error: C snippet {name!r} failed to compile", file=sys.stderr)
        raise SystemExit(proc.returncode or 1)
    print(f"ok: C snippet {name!r}")


def compile_rust(name: str, code: str, tmp: Path, root: Path) -> None:
    crate_dir = tmp / f"snippet_{name}"
    src_dir = crate_dir / "src"
    src_dir.mkdir(parents=True)
    termage_path = (root / "bindings" / "rust" / "termage").resolve()
    if not termage_path.is_dir():
        print(f"error: missing termage crate at {termage_path}", file=sys.stderr)
        raise SystemExit(1)
    # Path dep must be absolute so cargo works from the temp project dir.
    cargo_toml = f"""[package]
name = "termage_doc_snippet_{name.replace('-', '_')}"
version = "0.0.0"
edition = "2021"
publish = false

[dependencies]
termage = {{ path = "{termage_path.as_posix()}" }}
"""
    (crate_dir / "Cargo.toml").write_text(cargo_toml, encoding="utf-8")
    (src_dir / "lib.rs").write_text(code, encoding="utf-8")
    cmd = ["cargo", "check", "--manifest-path", str(crate_dir / "Cargo.toml")]
    print(f"compile Rust snippet {name!r}: {' '.join(cmd)}")
    proc = subprocess.run(cmd, cwd=root, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout or "")
        sys.stderr.write(proc.stderr or "")
        print(f"error: Rust snippet {name!r} failed cargo check", file=sys.stderr)
        raise SystemExit(proc.returncode or 1)
    print(f"ok: Rust snippet {name!r}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--docs",
        default="docs",
        help="Directory of markdown files to scan (default: docs)",
    )
    args = parser.parse_args(argv)

    root = repo_root()
    docs_dir = (root / args.docs).resolve() if not Path(args.docs).is_absolute() else Path(args.docs)
    # Allow relative --docs from CWD when invoked as `python3 tools/check_snippets.py`
    if not docs_dir.is_dir():
        docs_dir = Path(args.docs).resolve()
    if not docs_dir.is_dir():
        print(f"error: docs directory not found: {args.docs}", file=sys.stderr)
        return 1

    md_files = sorted(docs_dir.glob("*.md"))
    if not md_files:
        print(f"error: no markdown files under {docs_dir}", file=sys.stderr)
        return 1

    snippets: list[tuple[str, str, str, Path]] = []
    for md in md_files:
        for name, lang, code in extract_snippets(md):
            snippets.append((name, lang, code, md))

    if not snippets:
        print("error: no snippet: markers found under docs/*.md", file=sys.stderr)
        return 1

    # Detect duplicate names across files.
    seen: dict[str, Path] = {}
    for name, lang, code, md in snippets:
        if name in seen:
            print(
                f"error: duplicate snippet name {name!r} in {md} and {seen[name]}",
                file=sys.stderr,
            )
            return 1
        seen[name] = md

    print(f"found {len(snippets)} snippet(s) under {docs_dir}")
    with tempfile.TemporaryDirectory(prefix="termage-snippets-") as tmp_name:
        tmp = Path(tmp_name)
        for name, lang, code, md in snippets:
            print(f"— {md.relative_to(root) if root in md.parents else md}: "
                  f"{name} ({lang})")
            if lang == "c":
                compile_c(name, code, tmp, root)
            elif lang == "rust":
                compile_rust(name, code, tmp, root)
            else:
                print(f"error: unsupported language {lang!r}", file=sys.stderr)
                return 1

    print(f"ok: all {len(snippets)} documentation snippet(s) compiled")
    return 0


if __name__ == "__main__":
    sys.exit(main())
