# Security

termage decodes untrusted image bytes and parses untrusted terminal
responses. This document is the threat model, the hard limits that bound
resource use, the fuzz/triage process, and how to report issues.

## Threat model

| Asset / boundary | Trust | Risk if compromised |
| --- | --- | --- |
| Image file / byte buffer passed to `termage_image_load*` / animation loaders | **Untrusted** | CPU DoS, memory exhaustion, decoder memory-safety bugs |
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
Optional SVG support uses `dlopen` of system librsvg/cairo only
— still no command execution. CI greps for the forbidden calls.

## Decode limits

Every loader enforces the same ceilings. Exceeding a limit returns
`TERMAGE_STATUS_DECODE` or `TERMAGE_STATUS_INVALID_ARGUMENT` without
allocating the oversized buffer.

| Limit | Constant | Value | Where enforced |
| --- | --- | --- | --- |
| Max width or height (px) | `TERMAGE_MAX_IMAGE_DIMENSION` | 16384 | `include/termage.h`; PNG/JPEG/WebP/GIF/QOI/scale/place/image |
| Max pixel count (w×h) | `TERMAGE_MAX_IMAGE_PIXELS` | 67108864 (64 MP) | same |
| Max input file / buffer | `TERMAGE_MAX_FILE_BYTES` | 512 MiB | `src/codec/codec.h`; file loader, GIF/WebP size checks |
| Max GIF frames | `GIF_MAX_FRAMES` | 4096 | `src/codec/gif_decode.c` |
| stb_image dim cap | `STBI_MAX_DIMENSIONS` | 16384 | matches `TERMAGE_MAX_IMAGE_DIMENSION` |
| Default probe timeout | `TERMAGE_DEFAULT_PROBE_TIMEOUT_MS` | 200 ms | detect / probe |

Uncompressed RGBA working set is bounded by
`TERMAGE_MAX_IMAGE_PIXELS * 4` bytes per frame (~256 MiB) plus encoder
scratch. Animation loaders multiply by frame count but refuse past
`GIF_MAX_FRAMES` / WebP demux limits and the pixel budget per frame.

## Terminal response parsing

- The response parser is a bounded state machine (`src/detect/resp_parser.c`).
- Sequence buffers are fixed-cap; overflow discards the sequence rather
  than reallocating without bound.
- `termage_detect` saves/restores termios and applies
  `probe_timeout_ms` (default 200 ms) so a silent tty cannot hang the
  caller forever (`TERMAGE_STATUS_TIMEOUT`).
- `termage_probe_feed` only consumes bytes the host supplies; it never
  reads a fd itself in the feed path.

## Memory ceilings (per context)

| Scope | Policy |
| --- | --- |
| Per image | One RGBA8 buffer ≤ 64 MP; destroyed with `termage_image_destroy` or context destroy |
| Per animation | Frame list capped by codec limits; each frame same pixel budget |
| Per context | No global mutable state; contexts do not share heaps or caches across threads |
| Emit buffer | Grows with output; callers should `termage_flush` regularly on long streams |

## Vendored codec risk

| Codec | Source | Responsibility |
| --- | --- | --- |
| PNG inflate | in-tree + miniz (MIT) | Full fuzz ownership (`fuzz_png` + soak) |
| JPEG | stb_image JPEG-only (MIT) | Full fuzz ownership (`fuzz_jpeg`) |
| WebP | vendored libwebp decode/demux (BSD-3) | Fuzz ownership of our glue + demux path; upstream inherits [OSS-Fuzz](https://github.com/google/oss-fuzz) coverage |
| GIF | in-tree decoder | Full fuzz ownership (`fuzz_gif`) |
| QOI | in-tree | Test vehicle; fuzzed with image corpus |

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

**Targets** (under `tests/fuzz/`): response parser, PNG, JPEG, WebP, GIF.

**CI**

- PR `fuzz` job: compile all harnesses; short smoke run when libFuzzer is
  present.
- Scheduled soak (`.github/workflows/fuzz.yml`): weekly ~1 hour per
  target; corpus sizes logged.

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
