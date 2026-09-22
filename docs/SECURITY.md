# Security

termage decodes untrusted image bytes and parses untrusted terminal
responses. This document is the threat model, the hard limits that bound
resource use, the fuzz/triage process, and how to report issues.

## Threat model

| Asset / boundary | Trust | Risk if compromised |
| --- | --- | --- |
| Image file / byte buffer passed to `termage_image_load*` / animation loaders | **Untrusted** | CPU DoS, memory exhaustion, decoder memory-safety bugs |
| Static SVG passed to the optional runtime front end | **Untrusted** | librsvg parser/rasterizer exposure, CPU DoS, external-resource policy surprises |
| Retained file path used by Kitty `t=f` | **Untrusted** | Terminal-side file read; path injection or remote-path misuse |
| Terminal responses fed to `termage_probe_feed` / collected by `termage_detect` | **Untrusted** | Parser confusion, unbounded buffering, protocol downgrade |
| `termage_write_fn` / `write_fd` sink | Trusted (caller-owned) | N/A — library only writes what the caller asked to emit |
| Environment (`TERM`, `TERMAGE_PROTOCOL`, tmux vars) | Caller environment | Wrong backend selection; never code execution |
| Host allocator (`malloc`/`free`) | System | OOM → `TERMAGE_STATUS_OUT_OF_MEMORY`; no custom heaps |

**Non-goals.** termage does not sandbox decoders, does not drop privileges,
and does not validate that a terminal is “real.” Callers that render
hostile content in multi-tenant settings should apply their own
process-level isolation.

### No-exec guarantee

The library never invokes a subprocess. There is no `system`, `popen`,
`exec*`, or shell interpolation anywhere in `src/` or the amalgamation.
The optional SVG front end uses `dlopen`/`dlsym` of system librsvg, cairo, and
gobject only — still no command execution and no link-time dependency on those
libraries. It is disabled by default. CI keeps explicit `TERMAGE_SVG=OFF` and
runtime-enabled legs; a missing runtime is reported as a loud skip rather than
silently treated as coverage.

## Decode limits

Every loader enforces the same ceilings. Exceeding a limit returns
`TERMAGE_STATUS_DECODE` or `TERMAGE_STATUS_INVALID_ARGUMENT` without
allocating the oversized buffer.

For SVG, intrinsic or `viewBox` dimensions are converted to bounded integer
pixels before any cairo image surface is created. Cairo's native-endian
premultiplied ARGB32 buffer is copied into an owned straight-RGBA image only
after successful rendering. A malformed document returns `DECODE`; a disabled
build or absent runtime returns `UNSUPPORTED`, and the output handle is never
partially assigned.

| Limit | Constant | Value | Where enforced |
| --- | --- | --- | --- |
| Max width or height (px) | `TERMAGE_MAX_IMAGE_DIMENSION` | 16384 | `include/termage.h`; PNG/JPEG/WebP/GIF/QOI/SVG/scale/place/image |
| Max pixel count (w×h) | `TERMAGE_MAX_IMAGE_PIXELS` | 67108864 (64 MP) | same, checked before SVG cairo surface creation |
| Max PNG inflate + RGBA working set | `TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES` | 256 MiB (`MAX_IMAGE_PIXELS * 4`) | `Png_CheckLimits` before IDAT copy / inflate / RGBA alloc (Plan 020) |
| Max input file / buffer | `TERMAGE_MAX_FILE_BYTES` | 512 MiB | `src/codec/codec.h`; file loader, GIF/WebP size checks |
| Max GIF frames | `GIF_MAX_FRAMES` | 4096 | `src/codec/gif_decode.c` |
| stb_image dim cap | `STBI_MAX_DIMENSIONS` | 16384 | matches `TERMAGE_MAX_IMAGE_DIMENSION` |
| Default probe timeout | `TERMAGE_DEFAULT_PROBE_TIMEOUT_MS` | 200 ms | detect / probe |

The sniffing loader maps an empty, unknown, or impossible RIFF/WebP frame to
`TERMAGE_STATUS_DECODE`. `TERMAGE_STATUS_UNSUPPORTED` is not used as an
unknown-input result. WebP sniffing validates the little-endian RIFF size
before dispatch; explicit WebP decoding applies the backend's full container
validation as well.

JPEG EXIF parsing is bounded to APP1/TIFF metadata inside the supplied JPEG.
Only a valid orientation value 1–8 is acted on; malformed metadata is ignored,
and the optional orientation copy is subject to the same image limits.

Uncompressed RGBA working set is bounded by
`TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES` / `TERMAGE_MAX_IMAGE_PIXELS * 4`
(~256 MiB) per frame plus encoder scratch. PNG bombs that would inflate
past that ceiling are rejected with `TERMAGE_STATUS_DECODE` before the
large buffers are allocated (see `tests/unit/test_png_limits.c`).
Animation loaders multiply by frame count but refuse past
`GIF_MAX_FRAMES` / WebP demux limits and the pixel budget per frame.

## Terminal response parsing

- The response parser is a bounded state machine (`src/detect/resp_parser.c`).
- Sequence buffers are fixed-cap; overflow discards the sequence rather
  than reallocating without bound.
- `termage_detect` saves/restores termios and applies
  `probe_timeout_ms` (default 200 ms) so a silent tty cannot hang the
  caller forever; a deadline abandons the wait and detection falls back.
- `termage_probe_feed` only consumes bytes the host supplies; it never
  reads a fd itself in the feed path.

Kitty file transport is deliberately narrow: only a retained PNG path is
considered, it must still open as a readable regular file with a PNG signature,
the path is base64 encoded (never shell-interpolated), and SSH environment
markers disable the optimization. Any failed check sends the retained bytes
directly instead. This validation is best-effort against filesystem races; the
terminal remains responsible for its own sensitive-path policy.

## Memory ceilings (per context)

| Scope | Policy |
| --- | --- |
| Per image | RGBA8 buffer ≤ 64 MP plus an owned encoded-source copy up to `TERMAGE_MAX_FILE_BYTES`; destroyed only with `termage_image_destroy` |
| Per animation | Frame list capped by codec limits; each frame same pixel budget |
| Per context | Context-owned Kitty ID and optional SVG runtime cleanup only; contexts do not share heaps or caches across threads |
| Emit buffer | Grows with output; callers should `termage_flush` regularly on long streams |

## Vendored codec risk

| Codec | Source | Responsibility |
| --- | --- | --- |
| PNG inflate | in-tree + miniz (MIT) | Full fuzz ownership (`fuzz_png` + soak) |
| JPEG | stb_image JPEG-only (MIT) or selected system libjpeg | Full fuzz ownership of the glue (`fuzz_jpeg`); system users inherit their package's fixes |
| WebP | vendored libwebp decode/demux (BSD-3) or selected system libwebp + demux | Fuzz ownership of our glue + demux path; upstream inherits [OSS-Fuzz](https://github.com/google/oss-fuzz) coverage |
| GIF | in-tree decoder | Full fuzz ownership (`fuzz_gif`) |
| QOI | in-tree | Test vehicle; fuzzed with image corpus |
| SVG | System librsvg/cairo/gobject, optional and runtime-loaded | No vendored rasterizer; static-only decode tests cover conversion and failure mapping |

### libwebp CVE tracking + bump policy

- The vendored tree is pinned to specific upstream revisions. Security bumps are **patch
  releases** of termage: drop in the upstream patch or newer release tag,
  keep the decode/demux file list identical unless upstream renames,
  re-run decode-parity + fuzz smoke.
- Track upstream advisories (e.g. CVE-2023-4863 class heap issues) via the
  libwebp release notes. Bump promptly; do not wait for a minor termage
  release.
- Distros using `TERMAGE_WEBP=system` inherit their libwebp security
  updates directly.

## Fuzz regime and triage

**Targets** (under `tests/fuzz/`): response parser, PNG, JPEG, WebP, GIF,
safety.

**CI**

- PR `fuzz` job (`.github/workflows/ci.yml`): build all harnesses with
  `TERMAGE_FUZZING=ON` and run each target for **60 s** on its seed corpus
  (`-max_total_time=60`). **GitHub Actions `ubuntu-latest` requires a
  runnable libFuzzer runtime** — the job fails if no fuzzer executables are
  produced (Plan 000 gate).
- Scheduled soak (`.github/workflows/fuzz.yml`): weekly ~1 hour per
  target when libFuzzer is present; corpus sizes logged.
- **Local / non-Actions de-scope:** CMake still falls back to compile-only
  static archives when `clang -fsanitize=fuzzer` cannot link (missing
  `libclang_rt.fuzzer`). That path is for developer machines and exotic
  toolchains only; it does **not** satisfy the PR CI gate.

**Triage process**

1. **Repro** — minimize the input under the same harness; record flags and
   commit SHA.
2. **Minimize** — `llvm-reduce` / `-minimize_crash=1` until stable.
3. **Fix** — patch the decoder/parser; prefer rejecting the input with a
   status code over crashing.
4. **Regression fixture** — drop the minimized case into
   `tests/fuzz/corpora/<target>/` or a unit golden; never discard a crash
   seed.
5. **Close** — link the fixture in the issue; soak must stay green.

Findings dashboard: open fuzz crashes are release blockers for an ABI
freeze. Lower-severity timeouts/OOMs that already return a status code are
tracked but do not block if limits behave as documented.

## Reporting

- Prefer private disclosure for memory-safety issues in decoders or the
  response parser before a public issue.
- Include: termage version (`termage_version()`), harness name, minimized
  input (or hash + attachment), OS/arch, compiler, and ASan/UBSan logs.
- Safe issues (docs, limits mismatches, build) may be filed publicly.

## Allocator discipline

- All library allocations go through the libc allocator.
- `Destroy` / `*_destroy` are safe on `NULL` and after failed create.
- On failure, out-parameters are left unchanged unless a function’s docs
  say otherwise (`docs/api.md`).
