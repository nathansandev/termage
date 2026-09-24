#!/usr/bin/env python3
"""Deterministic single-file amalgamation for termage.

Produces dist/termage.c + dist/termage.h as a complete standalone link unit:
public ABI header, internal headers, vendored codecs (miniz, stb_image JPEG,
libwebp decode/demux subset), and all src/*.c translation units.

Handles:
  - ColorSpec / Color_ToSpec* redeclarations duplicated across TUs
  - libwebp file-local static symbol collisions (renamed per-TU)
  - Vendor code under diagnostic push/pop so -Werror consumers stay clean
  - TERMAGE_AMALGAMATION self-test main
  - Byte-stable output (sorted paths, stable include order)
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

# Trailing // or /* */ comments are common in vendor code (libwebp).
INCLUDE_LOCAL_RE = re.compile(
    r'^\s*#\s*include\s+"([^"]+)"\s*(?:/\*.*?\*/\s*|//.*)?$'
)
INCLUDE_SYSTEM_RE = re.compile(
    r'^\s*#\s*include\s+<([^>]+)>\s*(?:/\*.*?\*/\s*|//.*)?$'
)
PRAGMA_ONCE_RE = re.compile(r"^\s*#\s*pragma\s+once\b")

# System headers that must NOT be hoisted to the top of the amalgamation.
# They appear behind architecture / OS ifdefs in vendor code; hoisting them
# breaks soft-float Linux builds (arm_neon.h) and non-Windows hosts (intrin.h).
# Leave these #include lines in the body so the original guards still apply.
NON_PORTABLE_SYSTEM_HEADERS = frozenset(
    {
        # SIMD / CPU intrinsics
        "arm_neon.h",
        "arm64_neon.h",
        "emmintrin.h",
        "tmmintrin.h",
        "smmintrin.h",
        "pmmintrin.h",
        "xmmintrin.h",
        "immintrin.h",
        "nmmintrin.h",
        "wmmintrin.h",
        "avxintrin.h",
        "avx2intrin.h",
        "intrin.h",
        "x86intrin.h",
        "wasm_simd128.h",
        "msa.h",
        # Android / NDK
        "cpu-features.h",
        # Windows-only
        "windows.h",
        "Windows.h",
        "process.h",
        "io.h",
        "direct.h",
        "sys/utime.h",
        "utime.h",
        # Rare / optional
        "android/log.h",
        # Optional system-codec backends. These includes must remain behind
        # their TERMAGE_CODEC_*_SYSTEM guards; the amalgamation is always
        # self-contained and must not require system codec headers.
        "jpeglib.h",
        "webp/decode.h",
        "webp/demux.h",
        # Optional SVG runtime. Keep the loader header behind its
        # TERMAGE_CODEC_SVG guard so the default amalgamation has no dynamic
        # loader surface or platform-specific requirement.
        "dlfcn.h",
    }
)


def is_portable_system_header(name: str) -> bool:
    lower = name.lower()
    if lower.startswith("windows") or lower.startswith("win"):
        return False
    if name in NON_PORTABLE_SYSTEM_HEADERS:
        return False
    # Catch *intrin* / *mmintrin* variants without listing every one.
    base = name.rsplit("/", 1)[-1].lower()
    if "intrin" in base or base.endswith("mmintrin.h") or base == "arm_neon.h":
        return False
    return True

# Identical to CMakeLists.txt TERMAGE_WEBP_SOURCES and
# vendor/webp/SOURCELIST.md (order matters for humans; we still sort for
# determinism when emitting).
WEBP_REL_SOURCES = [
    "src/dec/alpha_dec.c",
    "src/dec/buffer_dec.c",
    "src/dec/frame_dec.c",
    "src/dec/idec_dec.c",
    "src/dec/io_dec.c",
    "src/dec/quant_dec.c",
    "src/dec/tree_dec.c",
    "src/dec/vp8_dec.c",
    "src/dec/vp8l_dec.c",
    "src/dec/webp_dec.c",
    "src/dsp/alpha_processing.c",
    "src/dsp/cpu.c",
    "src/dsp/dec.c",
    "src/dsp/dec_clip_tables.c",
    "src/dsp/filters.c",
    "src/dsp/lossless.c",
    "src/dsp/rescaler.c",
    "src/dsp/upsampling.c",
    "src/dsp/yuv.c",
    "src/utils/bit_reader_utils.c",
    "src/utils/color_cache_utils.c",
    "src/utils/filters_utils.c",
    "src/utils/huffman_utils.c",
    "src/utils/palette.c",
    "src/utils/quant_levels_dec_utils.c",
    "src/utils/random_utils.c",
    "src/utils/rescaler_utils.c",
    "src/utils/thread_utils.c",
    "src/utils/utils.c",
    "src/demux/anim_decode.c",
    "src/demux/demux.c",
]

# Seed set of known static collisions; discover_webp_collisions() extends this
# at runtime so newly introduced libwebp statics are caught automatically.
WEBP_STATIC_COLLISION_SEEDS = frozenset(
    {
        "MemDataSize",
        "InitMemBuffer",
        "ChangeState",
        "ParseVP8X",
        "clip_8b",
        "RemapMemBuffer",
        "FUNC_NAME",
    }
)

# Typedef tag/name collisions across webp TUs (different layouts, same name).
WEBP_TYPEDEF_COLLISION_SEEDS = frozenset(
    {
        "MemBuffer",
    }
)

# Internal TU collisions: identical typedef / forward decls repeated in .c files.
TYPEDEF_STRUCT_RE = re.compile(
    r"^typedef\s+struct\s+(\w+)\s*\{", re.MULTILINE
)
# Forward decls like: void Color_ToSpec24(...);
FORWARD_DECL_RE = re.compile(
    r"^(void|termage_status|int|bool|uint\d+_t|size_t|const char \*)\s+"
    r"(\w+)\s*\([^;]*\)\s*;\s*$",
    re.MULTILINE,
)

STATIC_DEF_RE = re.compile(
    r"^\s*(?:WEBP_NODISCARD\s+)?static\s+(?:WEBP_INLINE\s+)?"
    r"(?:const\s+)?[\w\s\*]+?\b(\w+)\s*\(",
    re.MULTILINE,
)

TYPEDEF_CLOSE_RE = re.compile(r"^\s*\}\s*(\w+)\s*;\s*$")


def sorted_c_sources(source_dir: Path) -> list[Path]:
    files = [p for p in source_dir.rglob("*.c") if p.is_file()]
    return sorted(files, key=lambda p: p.as_posix())


def read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def split_lines(text: str) -> list[str]:
    if text == "":
        return []
    return text.splitlines(keepends=True)


def ensure_nl(text: str) -> str:
    if text == "" or text.endswith("\n"):
        return text
    return text + "\n"


def resolve_include(
    include_name: str,
    from_file: Path,
    source_dir: Path,
    include_dir: Path,
    extra_roots: list[Path] | None = None,
) -> Path | None:
    candidates = [
        from_file.parent / include_name,
        source_dir / include_name,
        source_dir / "core" / include_name,
        source_dir / "backends" / include_name,
        source_dir / "codec" / include_name,
        source_dir / "detect" / include_name,
        source_dir / "passthrough" / include_name,
        include_dir / include_name,
    ]
    if extra_roots:
        for root in extra_roots:
            candidates.append(root / include_name)
            candidates.append(root / "src" / include_name)
    for candidate in candidates:
        if candidate.is_file():
            return candidate.resolve()
    return None


def collect_header_closure(
    seeds: list[Path],
    source_dir: Path,
    public_header: Path,
    extra_roots: list[Path] | None = None,
    allow_outside_source: bool = False,
) -> list[Path]:
    ordered: list[Path] = []
    seen: set[Path] = set()
    source_root = source_dir.resolve()
    public_resolved = public_header.resolve()
    allowed_roots = [source_root]
    if extra_roots:
        allowed_roots.extend(r.resolve() for r in extra_roots)

    def in_allowed(path: Path) -> bool:
        if allow_outside_source:
            for root in allowed_roots:
                try:
                    path.relative_to(root)
                    return True
                except ValueError:
                    continue
            return False
        try:
            path.relative_to(source_root)
            return True
        except ValueError:
            return False

    def walk(path: Path) -> None:
        path = path.resolve()
        if path == public_resolved or path in seen:
            return
        if not in_allowed(path):
            return

        seen.add(path)
        text = read_text(path)
        for raw in split_lines(text):
            line = raw.rstrip("\n")
            m_loc = INCLUDE_LOCAL_RE.match(line)
            if not m_loc:
                continue
            name = m_loc.group(1)
            if name == "termage.h":
                continue
            resolved = resolve_include(
                name, path, source_dir, public_header.parent, extra_roots
            )
            if resolved is not None:
                walk(resolved)
        ordered.append(path)

    for seed in seeds:
        walk(seed)
    return ordered


def strip_includes(text: str) -> list[str]:
    """Drop local includes, portable system includes, and #pragma once.

    Non-portable system includes stay in the body so surrounding #if guards
    still control whether they are visible to the compiler. #pragma once is
    meaningless (and -Werror-fatal) inside a single amalgamation TU.
    """
    out: list[str] = []
    for raw in split_lines(text):
        line = raw.rstrip("\n")
        if PRAGMA_ONCE_RE.match(line):
            continue
        m_sys = INCLUDE_SYSTEM_RE.match(line)
        if m_sys:
            name = m_sys.group(1)
            if is_portable_system_header(name):
                continue  # hoisted once at the top
            # Keep guarded / non-portable include in place.
            out.append(raw if raw.endswith("\n") else raw + "\n")
            continue
        if INCLUDE_LOCAL_RE.match(line):
            continue
        out.append(raw if raw.endswith("\n") else raw + "\n")
    return out


def collect_system_includes(paths: list[Path]) -> list[str]:
    ordered: list[str] = []
    seen: set[str] = set()
    for path in paths:
        for raw in split_lines(read_text(path)):
            m_sys = INCLUDE_SYSTEM_RE.match(raw.rstrip("\n"))
            if not m_sys:
                continue
            name = m_sys.group(1)
            if not is_portable_system_header(name):
                continue
            if name not in seen:
                seen.add(name)
                ordered.append(name)
    return ordered


def file_prefix(rel_posix: str) -> str:
    """Stable C identifier prefix from a relative path."""
    stem = re.sub(r"[^0-9A-Za-z]+", "_", rel_posix)
    stem = re.sub(r"_+", "_", stem).strip("_")
    if stem and stem[0].isdigit():
        stem = "f_" + stem
    return stem


def discover_webp_collisions(webp_sources: list[Path]) -> tuple[set[str], set[str]]:
    """Find static function names and typedef names defined in >1 webp TU."""
    from collections import defaultdict

    static_files: dict[str, set[str]] = defaultdict(set)
    typedef_files: dict[str, set[str]] = defaultdict(set)

    for path in webp_sources:
        text = read_text(path)
        key = path.as_posix()
        for name in STATIC_DEF_RE.findall(text):
            static_files[name].add(key)
        # typedef struct [Tag] { ... } Name;
        lines = split_lines(text)
        i = 0
        while i < len(lines):
            stripped = lines[i].strip()
            if stripped.startswith("typedef struct"):
                j = i
                while j < len(lines) and not TYPEDEF_CLOSE_RE.match(lines[j]):
                    j += 1
                if j < len(lines):
                    m = TYPEDEF_CLOSE_RE.match(lines[j])
                    if m:
                        typedef_files[m.group(1)].add(key)
                    i = j + 1
                    continue
            i += 1

    statics = {n for n, fs in static_files.items() if len(fs) > 1}
    typedefs = {n for n, fs in typedef_files.items() if len(fs) > 1}
    statics |= set(WEBP_STATIC_COLLISION_SEEDS)
    typedefs |= set(WEBP_TYPEDEF_COLLISION_SEEDS)
    return statics, typedefs


def uniquify_webp_file(
    text: str,
    rel_posix: str,
    static_collisions: set[str],
    typedef_collisions: set[str],
) -> str:
    """Rename file-local statics and colliding typedefs for one webp TU."""
    defined_statics = set(STATIC_DEF_RE.findall(text))
    static_hits = defined_statics & static_collisions

    # Typedefs defined in this file that are known to collide.
    typedef_hits: set[str] = set()
    lines = split_lines(text)
    i = 0
    while i < len(lines):
        stripped = lines[i].strip()
        if stripped.startswith("typedef struct"):
            j = i
            while j < len(lines) and not TYPEDEF_CLOSE_RE.match(lines[j]):
                j += 1
            if j < len(lines):
                m = TYPEDEF_CLOSE_RE.match(lines[j])
                if m and m.group(1) in typedef_collisions:
                    typedef_hits.add(m.group(1))
                i = j + 1
                continue
        i += 1

    if not static_hits and not typedef_hits:
        return text

    prefix = file_prefix(rel_posix)
    out = text
    # Rename longer names first to avoid partial overlaps (none expected, but safe).
    for name in sorted(static_hits | typedef_hits, key=len, reverse=True):
        repl = f"{prefix}_{name}"
        out = re.sub(rf"\b{re.escape(name)}\b", repl, out)
    return out


def strip_vendor_noise(text: str) -> str:
    """Drop #pragma message / warning noise that fights -Werror consumers."""
    out: list[str] = []
    for raw in split_lines(text):
        stripped = raw.strip()
        if stripped.startswith("#pragma message") or stripped.startswith(
            "#pragma warning"
        ):
            continue
        out.append(raw if raw.endswith("\n") else raw + "\n")
    return "".join(out)


def dedupe_internal_c_text(
    text: str,
    seen_typedefs: set[str],
    seen_forwards: set[str],
) -> str:
    """Drop duplicate ColorSpec-style typedefs and bare forward decls."""
    lines = split_lines(text)
    out: list[str] = []
    i = 0
    while i < len(lines):
        raw = lines[i]
        line = raw.rstrip("\n")
        stripped = line.strip()

        # typedef struct Name { ... } Name;
        m_td = re.match(r"^typedef\s+struct\s+(\w+)\s*$", stripped)
        m_td_brace = re.match(r"^typedef\s+struct\s+(\w+)\s*\{\s*$", stripped)
        if m_td or m_td_brace:
            name = (m_td or m_td_brace).group(1)  # type: ignore[union-attr]
            # Capture through closing `} Name;`
            block = [raw]
            j = i + 1
            closed = bool(m_td_brace and "}" in stripped)
            while j < len(lines) and not closed:
                block.append(lines[j])
                if re.search(r"\}\s*\w*\s*;", lines[j]):
                    closed = True
                j += 1
            if name in seen_typedefs:
                i = j
                continue
            seen_typedefs.add(name)
            out.extend(block)
            i = j
            continue

        # Forward declaration of a non-static function (single line).
        m_fwd = re.match(
            r"^(void|termage_status|int|bool|uint\d+_t|size_t|const char \*)\s+"
            r"(\w+)\s*\((.*)\)\s*;\s*$",
            stripped,
        )
        if m_fwd and not stripped.startswith("static"):
            key = m_fwd.group(2)
            # Only dedupe the known internal cross-TU forward set, or any
            # exact duplicate forward we have already emitted.
            if key in seen_forwards:
                i += 1
                continue
            # Record all forwards so a later identical redecl is dropped.
            seen_forwards.add(key)
            out.append(raw if raw.endswith("\n") else raw + "\n")
            i += 1
            continue

        out.append(raw if raw.endswith("\n") else raw + "\n")
        i += 1
    return "".join(out)


def diagnostic_push() -> list[str]:
    # Ignore unknown warning groups so the same block works on clang and gcc.
    return [
        "#if defined(__clang__) || defined(__GNUC__)\n",
        "#pragma GCC diagnostic push\n",
        '#pragma GCC diagnostic ignored "-Wunknown-pragmas"\n',
        '#pragma GCC diagnostic ignored "-Wunknown-warning-option"\n',
        '#pragma GCC diagnostic ignored "-Wall"\n',
        '#pragma GCC diagnostic ignored "-Wextra"\n',
        '#pragma GCC diagnostic ignored "-Wpedantic"\n',
        '#pragma GCC diagnostic ignored "-Wconversion"\n',
        '#pragma GCC diagnostic ignored "-Wsign-conversion"\n',
        '#pragma GCC diagnostic ignored "-Wunused-parameter"\n',
        '#pragma GCC diagnostic ignored "-Wunused-function"\n',
        '#pragma GCC diagnostic ignored "-Wunused-variable"\n',
        '#pragma GCC diagnostic ignored "-Wunused-but-set-variable"\n',
        '#pragma GCC diagnostic ignored "-Wshadow"\n',
        '#pragma GCC diagnostic ignored "-Wcast-align"\n',
        '#pragma GCC diagnostic ignored "-Wcast-qual"\n',
        '#pragma GCC diagnostic ignored "-Wpragma-messages"\n',
        '#pragma GCC diagnostic ignored "-Wnewline-eof"\n',
        '#pragma GCC diagnostic ignored "-Wpragma-once-outside-header"\n',
        "#endif\n",
        "\n",
    ]


def diagnostic_pop() -> list[str]:
    return [
        "\n",
        "#if defined(__clang__) || defined(__GNUC__)\n",
        "#pragma GCC diagnostic pop\n",
        "#endif\n",
        "\n",
    ]


def emit_section(parts: list[str], rel: str, body_lines: list[str]) -> None:
    parts.append(f"/* ---- {rel} ---- */\n")
    parts.extend(body_lines)
    if body_lines and not body_lines[-1].endswith("\n"):
        parts.append("\n")
    if not parts[-1].endswith("\n"):
        parts.append("\n")
    if parts[-1] != "\n" and not (body_lines and body_lines[-1] == "\n"):
        # ensure blank line between sections
        if not parts[-1].endswith("\n\n"):
            parts.append("\n")


def build_amalgamation(
    repo_root: Path,
    source_dir: Path,
    include_dir: Path,
    vendor_dir: Path,
    version: str,
    version_header_fallback: bool = False,
) -> tuple[str, str]:
    public_header = (include_dir / "termage.h").resolve()
    if not public_header.is_file():
        raise FileNotFoundError(f"missing public header: {public_header}")

    sources = sorted_c_sources(source_dir)
    if not sources:
        raise FileNotFoundError(f"no .c sources under {source_dir}")

    miniz_h = (vendor_dir / "miniz" / "miniz.h").resolve()
    miniz_c = (vendor_dir / "miniz" / "miniz.c").resolve()
    stb_h = (vendor_dir / "jpeg" / "stb_image.h").resolve()
    stb_impl = (vendor_dir / "jpeg" / "stb_image_impl.c").resolve()
    webp_root = (vendor_dir / "webp").resolve()

    for required in (miniz_h, miniz_c, stb_h, stb_impl, webp_root):
        if not required.exists():
            raise FileNotFoundError(f"missing vendor path: {required}")

    webp_sources = sorted(
        [(webp_root / rel).resolve() for rel in WEBP_REL_SOURCES],
        key=lambda p: p.as_posix(),
    )
    for ws in webp_sources:
        if not ws.is_file():
            raise FileNotFoundError(f"missing webp source: {ws}")

    # --- internal header closure from src ---
    seeds: list[Path] = []
    for src in sources:
        for raw in split_lines(read_text(src)):
            m_loc = INCLUDE_LOCAL_RE.match(raw.rstrip("\n"))
            if not m_loc:
                continue
            name = m_loc.group(1)
            if name == "termage.h":
                continue
            resolved = resolve_include(name, src, source_dir, include_dir)
            if resolved is not None:
                seeds.append(resolved)

    ordered_headers = collect_header_closure(seeds, source_dir, public_header)

    # --- webp header closure ---
    webp_header_seeds: list[Path] = []
    for ws in webp_sources:
        for raw in split_lines(read_text(ws)):
            m_loc = INCLUDE_LOCAL_RE.match(raw.rstrip("\n"))
            if not m_loc:
                continue
            name = m_loc.group(1)
            resolved = resolve_include(
                name, ws, source_dir, include_dir, extra_roots=[webp_root]
            )
            if resolved is not None:
                webp_header_seeds.append(resolved)

    ordered_webp_headers = collect_header_closure(
        webp_header_seeds,
        source_dir,
        public_header,
        extra_roots=[webp_root],
        allow_outside_source=True,
    )
    # Keep only headers under vendor/webp
    ordered_webp_headers = [
        h
        for h in ordered_webp_headers
        if str(h).startswith(str(webp_root))
    ]

    # System includes from everything we will emit (except giant stb body
    # still contributes its system includes via the header file).
    scan_paths = (
        [public_header]
        + ordered_headers
        + sources
        + [miniz_h, miniz_c, stb_h, stb_impl]
        + ordered_webp_headers
        + webp_sources
    )
    system_includes = collect_system_includes(scan_paths)
    system_includes = [name for name in system_includes if name != "termage_version.h"]

    public_text = ensure_nl(read_text(public_header))
    if version_header_fallback:
        version_defines = ensure_nl(read_text(include_dir / "termage_version.h"))
        version_defines = version_defines.replace(
            "#ifndef TERMAGE_VERSION_H\n#define TERMAGE_VERSION_H\n", "", 1
        )
        version_defines = version_defines.rsplit("#endif", 1)[0]
        version_defines = version_defines.replace(
            "#if defined(__has_include)",
            "#if defined(TERMAGE_VERSION_FROM_GENERATED) && defined(__has_include)",
            1,
        )
    else:
        resolver = repo_root.resolve() / "scripts/version.sh"
        with tempfile.TemporaryDirectory(prefix="termage-version-") as temp_dir:
            version_header = Path(temp_dir) / "termage_version_generated.h"
            subprocess.run(
                ["sh", str(resolver), "generate", "c-header", str(version_header), version],
                cwd=repo_root.resolve(),
                check=True,
                capture_output=True,
                text=True,
            )
            version_defines = read_text(version_header)
    public_text = public_text.replace(
        '#include <termage_version.h>\n', version_defines
    )
    root = repo_root.resolve()

    parts: list[str] = []
    parts.append("// Termage amalgamation\n")
    parts.append("// Auto-generated by tools/amalgamate.py; do not edit.\n")
    parts.append("// Complete link unit: src/ + vendor/{miniz,jpeg,webp}.\n")
    parts.append("\n")
    # Feature-test macros before any libc headers so POSIX APIs
    # (clock_gettime, strdup, …) are visible under -std=c17.
    parts.append("#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE) \\\n")
    parts.append("    && !defined(_DEFAULT_SOURCE)\n")
    parts.append("#define _DEFAULT_SOURCE 1\n")
    parts.append("#endif\n")
    parts.append("\n")
    parts.append("/* Amalgamation is always the self-contained vendor build. */\n")
    parts.append("#ifdef TERMAGE_CODEC_JPEG_SYSTEM\n")
    parts.append("#undef TERMAGE_CODEC_JPEG_SYSTEM\n")
    parts.append("#endif\n")
    parts.append("#ifdef TERMAGE_CODEC_WEBP_SYSTEM\n")
    parts.append("#undef TERMAGE_CODEC_WEBP_SYSTEM\n")
    parts.append("#endif\n")
    parts.append("#ifdef TERMAGE_CODEC_SVG\n")
    parts.append("#undef TERMAGE_CODEC_SVG\n")
    parts.append("#endif\n")
    parts.append("\n")
    parts.append(public_text)
    parts.append("\n")

    jpeg_system_includes = {"jpeglib.h"}
    webp_system_includes = {"webp/decode.h", "webp/demux.h", "webp/types.h"}
    for name in system_includes:
        if name in jpeg_system_includes:
            parts.append("#if defined(TERMAGE_CODEC_JPEG_SYSTEM)\n")
            parts.append(f"#include <{name}>\n")
            parts.append("#endif\n")
        elif name in webp_system_includes:
            parts.append("#if defined(TERMAGE_CODEC_WEBP_SYSTEM)\n")
            parts.append(f"#include <{name}>\n")
            parts.append("#endif\n")
        else:
            parts.append(f"#include <{name}>\n")
    if system_includes:
        parts.append("\n")

    # Internal headers (termage)
    for header in ordered_headers:
        rel = header.relative_to(root).as_posix()
        emit_section(parts, rel, strip_includes(read_text(header)))

    # ------------------------------------------------------------------
    # Vendored codecs (warnings suppressed; mirrors CMake vendor policy)
    # ------------------------------------------------------------------
    parts.append("/* ==== vendored codecs (miniz, stb_image, libwebp) ==== */\n")
    parts.extend(diagnostic_push())

    # miniz: header then implementation (miniz.c includes miniz.h — stripped)
    parts.append("/* miniz — define feature knobs before the header. */\n")
    parts.append("#ifndef MINIZ_NO_STDIO\n")
    parts.append("/* Keep stdio; amalgamation hosts may use archive helpers. */\n")
    parts.append("#endif\n")
    miniz_h_body = strip_includes(strip_vendor_noise(read_text(miniz_h)))
    miniz_c_body = strip_includes(strip_vendor_noise(read_text(miniz_c)))
    emit_section(parts, "vendor/miniz/miniz.h", miniz_h_body)
    emit_section(parts, "vendor/miniz/miniz.c", miniz_c_body)

    # stb_image JPEG-only implementation (mirrors stb_image_impl.c knobs).
    # STBI_NO_SIMD keeps the amalgamation free of x86/ARM intrinsic headers
    # on hosts where those paths would otherwise auto-enable.
    parts.append("/* stb_image — JPEG-only, no stdio, no SIMD, dim cap = TERMAGE max. */\n")
    parts.append("#ifndef STB_IMAGE_IMPLEMENTATION\n")
    parts.append("#define STB_IMAGE_IMPLEMENTATION\n")
    parts.append("#endif\n")
    parts.append("#ifndef STBI_ONLY_JPEG\n")
    parts.append("#define STBI_ONLY_JPEG\n")
    parts.append("#endif\n")
    parts.append("#ifndef STBI_NO_STDIO\n")
    parts.append("#define STBI_NO_STDIO\n")
    parts.append("#endif\n")
    parts.append("#ifndef STBI_NO_SIMD\n")
    parts.append("#define STBI_NO_SIMD\n")
    parts.append("#endif\n")
    parts.append("#ifndef STBI_MAX_DIMENSIONS\n")
    parts.append("#define STBI_MAX_DIMENSIONS 16384\n")
    parts.append("#endif\n")
    stb_body = strip_includes(read_text(stb_h))
    # Ensure trailing newline (stb_image_impl.c warned about EOF newline).
    if stb_body and not stb_body[-1].endswith("\n"):
        stb_body.append("\n")
    emit_section(parts, "vendor/jpeg/stb_image.h", stb_body)

    # libwebp decode/demux subset
    parts.append("/* libwebp decode+demux subset (HAVE_CONFIG_H → no SIMD). */\n")
    parts.append("#ifndef HAVE_CONFIG_H\n")
    parts.append("#define HAVE_CONFIG_H 1\n")
    parts.append("#endif\n")
    parts.append("\n")

    for header in ordered_webp_headers:
        rel = header.relative_to(root).as_posix()
        emit_section(parts, rel, strip_includes(read_text(header)))

    static_collisions, typedef_collisions = discover_webp_collisions(webp_sources)
    for ws in webp_sources:
        rel = ws.relative_to(root).as_posix()
        body = "".join(strip_includes(read_text(ws)))
        body = uniquify_webp_file(
            body, rel, static_collisions, typedef_collisions
        )
        lines = split_lines(ensure_nl(body))
        emit_section(parts, rel, lines)

    parts.extend(diagnostic_pop())
    parts.append("/* ==== end vendored codecs ==== */\n")
    parts.append("\n")

    # ------------------------------------------------------------------
    # Library sources
    # ------------------------------------------------------------------
    seen_typedefs: set[str] = set()
    seen_forwards: set[str] = set()
    for src in sources:
        rel = src.relative_to(root).as_posix()
        raw_text = "".join(strip_includes(read_text(src)))
        deduped = dedupe_internal_c_text(raw_text, seen_typedefs, seen_forwards)
        emit_section(parts, rel, split_lines(ensure_nl(deduped)))

    # Self-test main (opt-in)
    parts.append("#ifdef TERMAGE_AMALGAMATION\n")
    parts.append("#include <stdio.h>\n")
    parts.append("\n")
    parts.append("int main(void)\n")
    parts.append("{\n")
    parts.append("    const char *version = termage_version();\n")
    parts.append("    if (version == NULL || version[0] == '\\0')\n")
    parts.append("    {\n")
    parts.append("        return 1;\n")
    parts.append("    }\n")
    parts.append("    puts(version);\n")
    parts.append("    return 0;\n")
    parts.append("}\n")
    parts.append("#endif /* TERMAGE_AMALGAMATION */\n")

    return "".join(parts), public_text


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Amalgamate termage sources")
    parser.add_argument("--source-dir", default="src", help="Source directory")
    parser.add_argument("--out-dir", default="dist", help="Output directory")
    parser.add_argument("--version", default=None, help="Version stamp")
    parser.add_argument(
        "--version-header-fallback",
        action="store_true",
        help="Keep the committed fallback header for generated native bindings",
    )
    parser.add_argument(
        "--include-dir", default="include", help="Public include directory"
    )
    parser.add_argument(
        "--vendor-dir", default="vendor", help="Vendored codec directory"
    )
    args = parser.parse_args(argv)

    repo_root = Path.cwd()
    if args.version is None:
        resolver = repo_root / "scripts/version.sh"
        if resolver.is_file():
            result = subprocess.run(
                ["sh", str(resolver), "full"],
                cwd=repo_root,
                check=True,
                capture_output=True,
                text=True,
            )
            args.version = result.stdout.strip()
        else:
            print(f"error: version resolver not found: {resolver}", file=sys.stderr)
            return 1
    source_dir = (repo_root / args.source_dir).resolve()
    include_dir = (repo_root / args.include_dir).resolve()
    vendor_dir = (repo_root / args.vendor_dir).resolve()
    out_dir = (repo_root / args.out_dir).resolve()

    if not source_dir.is_dir():
        print(f"error: source dir not found: {source_dir}", file=sys.stderr)
        return 1
    if not include_dir.is_dir():
        print(f"error: include dir not found: {include_dir}", file=sys.stderr)
        return 1
    if not vendor_dir.is_dir():
        print(f"error: vendor dir not found: {vendor_dir}", file=sys.stderr)
        return 1

    amalgam_c, amalgam_h = build_amalgamation(
        repo_root,
        source_dir,
        include_dir,
        vendor_dir,
        args.version,
        args.version_header_fallback,
    )

    out_dir.mkdir(parents=True, exist_ok=True)
    c_path = out_dir / "termage.c"
    h_path = out_dir / "termage.h"
    c_path.write_text(amalgam_c, encoding="utf-8", newline="\n")
    h_path.write_text(amalgam_h, encoding="utf-8", newline="\n")

    print(f"wrote {c_path} ({c_path.stat().st_size} bytes)")
    print(f"wrote {h_path} ({h_path.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
