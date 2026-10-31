# iTerm2 inline image support

iTerm2 inline images are an escape-stream protocol. termage therefore splits
checks into deterministic harness work and optional live smoke.

## Deterministic checks

| Check | Where | What it proves |
| --- | --- | --- |
| OSC 1337 arg serializer + terminators | `tests/unit/test_iterm2.c` | Exact stretched boxes emit `width` / `height` in cell units, not pixels; other sizing modes, ST terminator, no `;;` artifacts |
| PNG encode round-trip | `tests/unit/test_png_encode.c`, `test_roundtrip` paths | RGBA → PNG → decode lossless |
| Original-byte passthrough | `tests/unit/test_iterm2.c` | File-loaded PNG/JPEG keep source bytes; GIF/WebP use PNG fallback |
| Fake PTY non-scroller | `termage_fake_terminal --profile non-scroller` | Probe/passthrough hygiene shared by OSC draws |

Build the harness with `-DTERMAGE_BUILD_CONFORMANCE=ON` (see
[terminals.md](../terminals.md)).

## Optional live script

```sh
sh scripts/iterm-conformance.sh
```

Exit code **77** with a loud `SKIP:` line means the environment cannot run the
requested leg (missing binary, non-tty, or terminal did not resolve to
iTerm2). A harness-only run still prints `PASS` when the fake PTY leg works.

Environment overrides:

| Variable | Default |
| --- | --- |
| `TERMAGE_SHOWPNG` | `build/showpng_c` |
| `TERMAGE_PROBECAP` | `build/tools/probecap` |
| `TERMAGE_FAKE_TERMINAL` | `build/tests/termage_fake_terminal` |
| `TERMAGE_ITERM_IMAGE` | `samples/data/gradient.png` |

## Live feature verification

Record results by terminal and version in [terminals.md](../terminals.md). At
minimum verify:

1. Exact stretched boxes use `width=N` / `height=M` cell units at nonzero screen
   origins, not pixel dimensions; other placements retain cell/auto sizing.
2. `preserveAspectRatio` behavior on non-square images.
3. GIF and WebP inputs render through the generated PNG fallback.
4. `clear_screen` / `clear_region` are text-only (protocol has no image delete).

Known hosts: iTerm2 3.5+, wezTerm (OSC 1337), mintty, VS Code with
`terminal.integrated.enableImages` and explicit iTerm2 selection, Konsole
(best-effort).
