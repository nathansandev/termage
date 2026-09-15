# ABI soft-freeze review (Plans 040 / 050 checkpoint)

**Date:** 2026-09-11  
**Version:** 0.1.0 (`TERMAGE_VERSION_*`)  
**Scope:** Public C ABI after iTerm2 + Kitty graphics transport completion.

This note freezes expectations for the remainder of the `0.1.x` series.
Animation symbols (Plan 070) remain **additive** and are already present in
the header; they do not reopen non-additive changes to the still-image surface.

## Verdict

**Soft-freeze: accepted.** Within `0.1.x`:

- Additive only: new functions, trailing struct fields with zero-init defaults,
  new enum values at the end.
- Forbidden without version/SOVERSION bump: removals, signature changes,
  field reorder/removal, enum renumber, ownership contract changes.

Enforcement: `scripts/abi-check.sh` + `scripts/abi-baseline.txt` (CI on every
push). Shared library export check on Linux.

## Surface reviewed

| Area | Symbols / types | Notes |
| --- | --- | --- |
| Version / status | `termage_version`, `termage_status_string`, `termage_status` | Stable discriminants |
| Context | create/destroy/get_protocol/get_cell_metrics | Caller-owned; no image ownership |
| Detect / probe | detect, probe_begin/feed/end, probe_read_passthrough | Host event-loop path included |
| Image stills | load*, load_file, load_png*, jpeg, webp, gif, create_rgba, get_size, destroy | Sniffing + explicit loaders |
| Draw | draw, clear_screen, clear_region, flush | Backend-dispatched |
| Placement | `termage_placement` (z_index, offsets) | Kitty-specific fields documented |
| Config | `termage_config` incl. `sixel_dither` | Zero-init safe |
| Animation (additive) | animation_* including frame getters | Must not outlive context |
| Constants | max dims/pixels/PNG uncompressed, Kitty chunk raw | Public macros |

Baseline file lists every exported `termage_*` function as of this review.
Informational “additive drift” from `abi-check.sh` must stay empty after a
baseline refresh; new symbols require an intentional baseline edit.

## Ownership contracts locked

1. **Images are caller-owned**, not context-owned. Destroy order is free
   relative to the context; a live context is required only while drawing.
2. **Kitty graphics IDs are context-owned.** Teardown emits **per-id**
   `d=i` deletes only — never global `d=a` — so two contexts on one sink stay
   isolated (see `TestTwoContextTeardownIsolation`).
3. **Animations are caller-owned** but bound to a context for playback and
   must be destroyed first.
4. **Byte/path inputs are borrowed**; loaders copy what they need. File
   loaders may retain path + encoded bytes for transport optimizations
   without changing the public ownership story.

## Backend experience → API honesty

| Backend | API implication retained |
| --- | --- |
| iTerm2 | No image-management API; clear_* are text-oriented; passthrough of original encoded bytes when available |
| Kitty | Placement z/offsets; chunk constant public; quiet/verbose via env not a config field (deliberate — debug tooling) |
| SIXEL | Optional dither via config; scroll compensation best-effort on direct tty |
| Halfblock | Universal fallback; color_depth_hint |

## Follow-ups that stay additive

- Plan 070 animation polish must not rename existing still-image symbols.
- Optional `t=s` shm remains off and must not appear as a required API.
- Chunk-size changes need goldens + this review note + constant bump
  documentation together.

## Related docs

- [api.md](api.md) — normative stability section  
- [packaging.md](packaging.md) — SOVERSION policy  
- [kitty-conformance.md](kitty-conformance.md) — id cleanup / isolation tests  
- `scripts/abi-baseline.txt` — frozen symbol list  
