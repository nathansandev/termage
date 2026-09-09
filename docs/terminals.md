# Terminal matrix

Per-terminal support for termage backends. “Tested” means conformance
scripts or manual checks against the listed version band. Empty cells mean
not applicable.

Protocol rank (auto-detect): **Kitty graphics protocol > iTerm2 > SIXEL > halfblock**.

Override with `TERMAGE_PROTOCOL=kitty|iterm2|sixel|halfblock|auto|none` or
`termage_config.protocol_override`.

`kitty` is the short selector for the Kitty graphics protocol.

## Feature matrix

| Terminal | Version band | Kitty graphics | iTerm2 (OSC 1337) | SIXEL | halfblock | animation notes |
| --- | --- | --- | --- | --- | --- | --- |
| kitty | 0.28+ | yes | — | — | yes (fallback) | Native Kitty graphics protocol animation (`a=f` / `a=a`) |
| ghostty | 1.0+ | yes | — | — | yes | Kitty graphics protocol compatible |
| alacritty | any | — | — | — | yes | Env match (`ALACRITTY_WINDOW_ID` / `TERM=alacritty*`) short-circuits to halfblock; no probes |
| wezTerm | 202402+ | yes | yes | yes | yes | Prefers Kitty graphics protocol when advertised |
| foot | 1.14+ | — | — | yes | yes | Sixel primary |
| xterm | 369+ | — | — | yes* | yes | `*vt340` / sixel enabled in termcap; verify `DECSDM` |
| iTerm2 | 3.5+ | — | yes | — | yes | GIF passthrough for animation |
| mintty | 3.6+ | — | yes | yes | yes | Windows terminal under POSIX builds is out of scope; mintty on Cygwin/MSYS is best-effort |
| Konsole | 22.12+ | yes | yes | yes | yes | Detected as supporting the Kitty graphics protocol (env: `TERM_PROGRAM=konsole` / `KONSOLE_VERSION`); SIXEL support varies by build flags |
| tmux (outer) | 3.2+ | passthrough | passthrough | passthrough | yes | Requires `allow-passthrough on` (or equivalent) for graphics APCs/OSC |
| VS Code integrated terminal | stable | — | yes | — | yes | iTerm2 (OSC 1337) via `TERM_PROGRAM=vscode`; requires `terminal.integrated.enableImages: true` |
| Linux console (tty1) | — | — | — | — | yes | Half-block / braille only |

`—` = not offered by the terminal. “partial” = sequences may be stripped
or ignored depending on settings.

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
| foot | Cell metrics via the CSI 16 t probe (all tiers); probe timeout if no DA response |
| iTerm2 | Width/height cell vs pixel interpretation differs from the Kitty graphics protocol; placement uses cells by default |
| Konsole | Sixel palette depth and private-mode handling differ; dither off by default (`sixel_dither=0`) |
| mintty | OSC 1337 path preferred when detected; sixel also present on many builds |

## Detection notes

- Env scan reads `TERM`, `TERM_PROGRAM`, `KITTY_WINDOW_ID`, `WEZTERM_*`,
  `TMUX`, etc.
- Active probes issue primary DA / XTVERSION-style queries and Kitty graphics
  protocol / SIXEL feature queries within `probe_timeout_ms`.
- Cached per `termage_context`; call `termage_detect` again after
  `SIGWINCH` if cell metrics matter.
- Env fast path: a single conclusive env signal (iTerm2, foot → sixel,
  alacritty → halfblock) skips probes entirely; Kitty graphics-only envs run one
  short verification query (env can lie through SSH `SendEnv`);
  `TERMAGE_PROTOCOL` skips probing altogether.
- Detected-as mapping: xterm → SIXEL (probe-verified; env alone is
  inconclusive), Konsole → Kitty graphics protocol, VS Code
  (`TERM_PROGRAM=vscode`) → iTerm2,
  alacritty → halfblock.

## Conformance

Live scripts live under `tests/conformance/` (when present) and exercise
the fixture set from `tests/golden/`. Halfblock is the universal baseline
and is always available without probes succeeding.
