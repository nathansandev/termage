# tmux passthrough support

Graphics APCs/OSC bytes only reach the outer terminal when tmux allows
passthrough. termage auto-detects nested multiplexers and enables Kitty
`U=1` placeholders under tmux wrap so the text grid stays aligned. Cell
renderers emit Unicode and SGR text, so they do not require graphics
passthrough. In tmux, automatic detection can select a graphics protocol when
the probe succeeds. BlockFit is the fallback when no candidate resolves.
GNU Screen sessions identified by `STY` select halfblock.

## Deterministic checks

| Check | Where | What it proves |
| --- | --- | --- |
| Fake PTY `scroller` | `termage_fake_terminal --profile scroller` | `TERM=screen` + `STY` → halfblock resolve; SIXEL scroll compensation path |
| tmux wrap unit | `tests/unit/test_tmux.c` | Passthrough wrapper bytes |
| Kitty `U=1` under wrap | `tests/unit/test_kitty_graphics.c` | Placeholder rows + `C=1` when `tmuxWrap` |
| Per-id teardown | same | Exit/destroy still emits `d=i` (no leftover ids from the library side) |

## Optional script

```sh
sh scripts/tmux-conformance.sh
```

1. Runs the **scroller** fake profile when `termage_fake_terminal` is built.
2. Runs `test_kitty_graphics` when present (U=1 + cleanup contracts).
3. If `tmux` exists on a tty: either draws inside the current session or
   starts a detached session with `allow-passthrough on`, runs `showpng`,
   captures the pane, and tears the session down.

Exit **77** + `SKIP:` when neither harness nor tmux/tty is usable.

| Variable | Default |
| --- | --- |
| `TERMAGE_SHOWPNG` | `build/showpng_c` |
| `TERMAGE_PROBECAP` | `build/tools/probecap` |
| `TERMAGE_FAKE_TERMINAL` | `build/tests/termage_fake_terminal` |
| `TERMAGE_KITTY_UNIT` | `build/tests/test_kitty_graphics` |
| `TERMAGE_TMUX_IMAGE` | `samples/data/gradient.png` |
| `TERMAGE_PROTOCOL` | `kitty` for the live draw |

## Required tmux settings

```tmux
set -g allow-passthrough on
```

tmux 3.3+ preferred. Without passthrough, Kitty/iTerm2/SIXEL draws are
swallowed; BlockFit, Dot-cell, and halfblock still work as plain text, subject
to the outer terminal font's glyph coverage.

## Live sign-off checklist

1. Outer terminal: kitty or ghostty (or wezTerm) version recorded.
2. `allow-passthrough on` confirmed (`tmux show -g allow-passthrough`).
3. Fixture grid aligns with `U=1` placeholders (no drift vs bare terminal).
4. After `termage_context_destroy` / sample exit: no leftover APC junk on the
   outer tty; library emitted per-id deletes only.
5. Detach/kill session leaves the outer shell clean.

Record results in [terminals.md](../terminals.md).
