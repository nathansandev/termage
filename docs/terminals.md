# Terminal matrix

Per-terminal support for termage backends. “Tested” means conformance
scripts or manual checks against the listed version band. Empty cells mean
not applicable.

Detection prefers confirmed Kitty graphics or SIXEL probes, followed by
conclusive environment candidates. GNU Screen sessions identified by `STY`
select halfblock. When no candidate resolves, the fallback is BlockFit. Dot-cell is opt-in and is
not an automatic fallback. See [Cell renderers](renderers.md).

Override with `TERMAGE_PROTOCOL=kitty|iterm2|sixel|halfblock|blockfit|dot-cell|auto`
or `termage_config.protocol_override`. `auto` is the only value that delegates
to detection; `none` is not a documented environment value.

`kitty` is the short selector for the Kitty graphics protocol.

## Feature matrix

| Terminal | Version band | Kitty graphics | iTerm2 (OSC 1337) | SIXEL | BlockFit | Dot-cell | halfblock | animation notes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| kitty | 0.28+ | yes | — | — | yes | yes | yes | Native Kitty graphics protocol animation (`a=f` / `a=a`) |
| ghostty | 1.0+ | yes | — | — | yes | yes | yes | Kitty graphics protocol compatible |
| alacritty | any | — | — | — | yes | yes | yes | Env match (`ALACRITTY_WINDOW_ID` / `TERM=alacritty*`) selects halfblock; only a cell-metrics query is sent on a tty |
| wezTerm | 202402+ | yes | yes | yes | yes | yes | yes | Prefers Kitty graphics protocol when advertised |
| foot | 1.14+ | — | — | yes | yes | yes | yes | Sixel primary |
| xterm | 369+ | — | — | yes* | yes | yes | yes | `*vt340` / sixel enabled in termcap; verify `DECSDM` |
| iTerm2 | 3.5+ | — | yes | — | yes | yes | yes | Original PNG/JPEG bytes; GIF and WebP inputs use generated PNG fallback |
| mintty | 3.6+ | — | yes | yes | yes | yes | yes | Windows terminal under POSIX builds is out of scope; mintty on Cygwin/MSYS is best-effort |
| Konsole | 22.12+ | yes | yes | yes | yes | yes | yes | Detected as supporting the Kitty graphics protocol (env: `TERM_PROGRAM=konsole` / `KONSOLE_VERSION`); SIXEL support varies by build flags |
| tmux (outer) | 3.2+ | passthrough | passthrough | passthrough | yes | yes | yes | Requires `allow-passthrough on` (or equivalent) for graphics APCs/OSC |
| VS Code integrated terminal | stable | — | yes | — | yes | yes | yes | Falls back to BlockFit if no candidate resolves. For OSC 1337, select iTerm2 and enable `terminal.integrated.enableImages`. |
| Linux console (tty1) | — | — | — | — | yes | yes | yes | Unicode glyph rendering depends on the console font |

`—` = not offered by the terminal. “partial” = sequences may be stripped
or ignored depending on settings.

### Kitty graphics feature bits (per host)

| Host | `t=d` | `f=100` | `t=f` | `t=s` | `z` | `U=1` | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| kitty 0.28+ | yes | yes | yes (local) | off in termage | yes | yes | Reference implementation |
| ghostty 1.0+ | yes | yes | varies | — | yes | yes | Treat as Kitty-compatible |
| wezTerm 202402+ | yes | yes | varies | — | yes | partial | Rank prefers Kitty when advertised |
| Konsole 22.12+ | yes | yes | no (termage) | — | partial | partial | Env-detected; termage forces `t=d` |

`t=s` shared memory is intentionally **not implemented** (stretch). termage never
emits it. Live sign-off: follow the Live verification section in
[protocols/kitty-graphics.md](protocols/kitty-graphics.md) and record the
terminal version band here when a human verifies placement/z/U.

### Feature verification log

| Date | Terminal / version | Script / method | Result |
| --- | --- | --- | --- |
| 2026-09-11 | fake PTY `non-scroller` / `scroller` / `kitty-error` | `termage_fake_terminal` + ctest labels `conformance` | Deterministic PASS (E reply surfaces `kitty_graphics_error`) |
| 2026-09-11 | unit | `test_kitty_graphics` (per-id `d=i`, two-context isolation, U=1) | PASS in unit suite |
| (live) | iTerm2 / wezTerm / mintty | `scripts/iterm-conformance.sh` | Record version + sizing notes when run |
| (live) | kitty / ghostty / wezTerm | Live verification in [protocols/kitty-graphics.md](protocols/kitty-graphics.md) | Record version + leak check after teardown |
| (live) | tmux 3.3+ + outer kitty/ghostty | `scripts/tmux-conformance.sh` | Record `allow-passthrough` + U=1 alignment |

## Required settings

| Terminal | Setting |
| --- | --- |
| tmux | `set -g allow-passthrough on` (tmux 3.3+) or `terminal-features` / `terminal-overrides` for sixel; nest detection is automatic in termage |
| xterm | Configure with sixel support; `XTerm*decTerminalID: vt340` (or similar) |
| kitty | Kitty graphics protocol enabled by default; no extra config for stills |
| iTerm2 | Images enabled (default) |
| VS Code | Set `terminal.integrated.enableImages: true` (workbench setting) for OSC 1337 inline images |

## Known quirks

| Terminal | Quirk |
| --- | --- |
| tmux | Without passthrough, Kitty graphics protocol, iTerm2, and SIXEL draws are swallowed; halfblock still works as text |
| wezTerm | May advertise multiple protocols; termage rank picks Kitty graphics protocol first |
| foot | Cell metrics via the CSI 16 t probe (all tiers); probe timeout if no cell-size response |
| iTerm2 | Exact stretched boxes use width and height in cell units; placements without a target size use auto sizing |
| Konsole | Sixel palette depth and private-mode handling differ; dither off by default (`sixel_dither=0`) |
| mintty | OSC 1337 is available on many builds; sixel also present on many builds |

## Transport selection

- iTerm2 receives original encoded PNG and JPEG bytes when the image came from
  an encoded loader. GIF, WebP, pixel-created images, QOI, and other unsupported
  source forms are scaled/composited and encoded as PNG.
- Kitty uses `t=f,f=100` only on Kitty or Ghostty hosts, for a retained PNG
  path that is revalidated as a readable regular local file at draw time. The
  path is never used on Konsole, unknown terminals, or when `SSH_TTY`,
  `SSH_CONNECTION`, or `SSH_CLIENT` is non-empty. Konsole markers
  (`KONSOLE_VERSION` / `TERM_PROGRAM=konsole`) take precedence over Kitty or
  Ghostty markers. SSH, missing or changed files, unsafe paths, and file
  validation failures use direct `t=d,f=100` with the retained PNG bytes.
- Kitty image IDs belong to the creating termage context. Context teardown
  emits one `d=i,i=<id>` command per ID it registered; it does not use the
  protocol-wide `d=a` delete-all command. Images remain caller-owned and may
  be destroyed independently of the context.

## Detection notes

- Env scan reads `TERM`, `TERM_PROGRAM`, `KITTY_WINDOW_ID`, `WEZTERM_*`,
  `TMUX`, etc.
- Active capability probes issue primary DA / XTVERSION-style queries and Kitty
  graphics protocol / SIXEL feature queries within `probe_timeout_ms`. Tier A
  environment matches request cell metrics, grid dimensions, and window
  dimensions (CSI 16 t, CSI 18 t, and CSI 14 t).
- Cached per `termage_context`; call `termage_detect` again after
  `SIGWINCH` if cell metrics matter.
- Env fast path: a single conclusive env signal (iTerm2, foot → sixel,
  alacritty → halfblock) skips protocol capability probes but still requests
  cell, grid, and window geometry; Kitty graphics-only envs run a short
  verification probe that also requests grid and window geometry (env can lie
  through SSH `SendEnv`);
  `TERMAGE_PROTOCOL` keeps the selected renderer but still queries cell size;
  `TERMAGE_CELL` supplies an explicit size and skips that query. If the query
  is unanswered, pixel dimensions from `TIOCGWINSZ` are used when available,
  followed by the 8×16 fallback.
- Detected-as mapping: xterm → SIXEL (probe-verified; env alone is
  inconclusive), Konsole → Kitty graphics protocol, Alacritty → halfblock. Set
  `TERMAGE_PROTOCOL=iterm2` or `protocol_override` to select iTerm2 explicitly
  in VS Code.

For a live probe, build the `probecap` utility and use
`./build/tools/probecap --probe --json` (add `--dither` to report the opt-in
SIXEL setting; add `--kitty-verbose` to set `TERMAGE_KITTY_GRAPHICS_VERBOSE=1`
and report `kitty_verbose`). Its JSON preserves the historical fields and adds
`window_ok`, `xtgettcap_ok`, `cursor_ok`,
`kitty_graphics_error`, `kitty_verbose`, `jpeg_backend`, and `webp_backend`;
without `--probe` it reports environment/default resolution only. The codec
fields are the actual linked implementations (`vendor` or `system`), not an
environment guess.

The C viewer accepts the same rendering switch:
`showpng --dither image.png`. It only affects SIXEL palette remapping; the
default is off and other protocols ignore it. See
[protocols/sixel.md](protocols/sixel.md) for the direct-tty scroll query
fallback and optional live check.

## Conformance

The deterministic pseudo-terminal matrix is optional because it requires a
Unix PTY:

```sh
cmake -B build -DTERMAGE_BUILD_CONFORMANCE=ON
cmake --build build --target termage_fake_terminal
ctest --test-dir build -R conformance_fake_terminal --output-on-failure
```

The reusable profiles are:

| Profile | Environment | Assertions |
| --- | --- | --- |
| `non-scroller` | `TERM=xterm-256color` | Full query set, required cell/grid replies, optional XTGETTCAP may be silent, BlockFit fallback, mixed input and final partial `ESC` preservation; SIXEL draw has no cursor query |
| `scroller` | `TERM=screen`, `STY=screen-session` | Cell-only probe and halfblock resolution; direct SIXEL draw gets a cursor reply and alignment prefix |
| `kitty-error` | `TERM=xterm-kitty` | Kitty `E…` reply sets `kitty_graphics_error` and selects the BlockFit fallback. Mixed input survives and output surfaces the error flag for probecap parity. |

Optional protocol scripts (fake harness first, live smoke when tools/tty allow;
exit 77 + `SKIP:` otherwise):

| Script | Doc |
| --- | --- |
| `scripts/iterm-conformance.sh` | [protocols/iterm2.md](protocols/iterm2.md) |
| `scripts/tmux-conformance.sh` | [protocols/tmux.md](protocols/tmux.md) |
| `scripts/sixel-conformance.sh` | [protocols/sixel.md](protocols/sixel.md) |

Kitty id lifecycle (per-id `d=i` cleanup, never `d=a`; two-context isolation)
is enforced in `tests/unit/test_kitty_graphics.c` and re-run by the tmux
conformance script when that binary is present.

Live terminal checks, when available, should be recorded in the verification
log above. Halfblock is the universal baseline and is always available without
probes succeeding.
