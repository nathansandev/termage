# Kitty graphics protocol conformance

Kitty graphics is the most capable backend and the easiest to leak resources
in. Conformance therefore treats **id lifecycle** and **error replies** as
first-class contracts, not afterthoughts.

## Deterministic checks

| Check | Where | What it proves |
| --- | --- | --- |
| APC writer, chunker, `t=d` / `f=100` | `tests/unit/test_kitty_graphics.c` | Golden control keys, ≤4096 b64 chunks |
| Quiet default / verbose `q=0` | same (`TestQuietDefaultAndVerbose`) | `TERMAGE_KITTY_GRAPHICS_VERBOSE=1` → `q=0` |
| **Per-id static cleanup** | same (teardown / `DeleteAll`) | Context emits `a=d,d=i,i=N` per registered id; **never** protocol-wide `d=a` |
| **Two-context isolation** | same (`TestTwoContextTeardownIsolation`) | Destroying context B deletes only B's ids; context A remains live |
| SSH / host / `t=f` fallback | same | Kitty/Ghostty only for `t=f`; Konsole/unknown/SSH/missing path → `t=d,f=100` |
| Unicode placeholders | same (`TestUnicodePlaceholdersUnderTmux`) | `U=1` + `C=1` + U+10EEEE under tmux wrap |
| Fake PTY `kitty-error` | `termage_fake_terminal --profile kitty-error` | `E…` reply sets error bit, does **not** select Kitty, surfaces in output |
| Fake PTY non-scroller | `--profile non-scroller` | Shared probe hygiene |

### Static Kitty ID cleanup (contract)

- Image ids are allocated from the **creating context** only.
- Context teardown walks its live-id registry and emits one
  `ESC _ G a=d,d=i,i=<id>… ESC \` per id (quiet mode `q=2` by default).
- The library **does not** emit `d=a` (delete all) so a second concurrent
  context's images stay intact.
- Destroying an image handle detaches registry back-links but leaves the
  terminal id live until the owning context cleans up (caller-owned images).

### Two-context isolation (contract)

Two contexts sharing one write sink must not delete each other's ids. The unit
test forces distinct id namespaces and asserts destroy(second) emits only
`d=i,i=2` while destroy(first) later emits `d=i,i=1`.

## Optional live / harness script

```sh
sh scripts/kitty-conformance.sh
```

The script:

1. Runs `termage_fake_terminal --profile kitty-error` and requires the surfaced
   `kitty_graphics_error: yes` line (E-reply integration).
2. Runs `test_kitty_graphics` when built (cleanup + isolation).
3. Runs `probecap --kitty-verbose [--probe] --json` and requires
   `"kitty_verbose":true`.
4. Optionally draws via `showpng` when the live terminal reports Kitty.

Exit **77** + `SKIP:` when nothing runnable is available. Offline harness/unit
legs still count as `PASS`.

| Variable | Default |
| --- | --- |
| `TERMAGE_SHOWPNG` | `build/showpng_c` |
| `TERMAGE_PROBECAP` | `build/tools/probecap` |
| `TERMAGE_FAKE_TERMINAL` | `build/tests/termage_fake_terminal` |
| `TERMAGE_KITTY_UNIT` | `build/tests/test_kitty_graphics` |
| `TERMAGE_KITTY_IMAGE` | `samples/data/chicky_512.png` |

## probecap `--kitty-verbose`

```sh
./build/tools/probecap --probe --kitty-verbose --json
```

Sets `TERMAGE_KITTY_GRAPHICS_VERBOSE=1` for the process (backend `q=0`) and
adds `kitty_verbose` to the JSON/human report. Against the fake **kitty-error**
profile the harness prints the same error flag probecap would report after an
`E` reply (`kitty_graphics_error`).

## Feature bits (matrix)

| Feature | kitty | ghostty | wezTerm | notes |
| --- | --- | --- | --- | --- |
| `t=d` RGB/RGBA chunked | yes | yes | yes | default direct path |
| `f=100` PNG-wrapped | yes | yes | yes | when smaller than raw |
| `t=f` local file | yes | varies | varies | local regular PNG path only; never over SSH |
| `t=s` shared memory | off | — | — | stretch; not implemented |
| `z` z-index | yes | yes | yes | placement passthrough |
| `U=1` placeholders | yes | yes | partial | default under tmux wrap |
| `q=2` quiet / `q=0` verbose | yes | yes | yes | verbose via env / probecap |

Update [terminals.md](terminals.md) when a live version band is signed off.
