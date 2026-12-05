# Kitty graphics protocol support

Kitty graphics is the most capable backend and the easiest to leak resources
in. Verified support evidence therefore treats **id lifecycle**, **error
replies**, and **validated animation capability** as first-class contracts,
not afterthoughts.
Animation is gated by its own probe step (`a=T` create → `a=f` frame → reply →
quiet cleanup), independent of the still-image `a=q` probe.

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
| Fake PTY `kitty-animation` | `--profile kitty-animation` | Still-image OK + animation `Gi=31;OK` → animation validated; `a=T`/`a=f`/cleanup sequence fully consumed |
| Fake PTY `kitty-basic-only` | `--profile kitty-basic-only` | Still-image OK + animation `E…` → animation cleared, basic graphics kept, no animation control ops |
| Fake PTY `kitty-forced` | `--profile kitty-forced` | `protocol_override` skips probing; vtable default record kept (basic + animation on) |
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

## Fake PTY profiles

The `termage_fake_terminal` profiles and their capability contract:

| Profile | Probe outcome | Capability result |
| --- | --- | --- |
| `kitty-animation` | still-image OK, animation `Gi=31;OK` | basic **and** animation validated; terminal-paced preload allowed |
| `kitty-basic-only` | still-image OK, animation `E…` | basic only; animation cleared; host-paced / double-buffer fallback |
| `kitty-error` | still-image `E…` | no Kitty selection; error surfaced for probecap parity |
| `kitty-forced` | no probe (`protocol_override`) | vtable default record kept (basic + animation on) |
| `non-scroller` / `scroller` | shared probe hygiene | halfblock; no Kitty animation |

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
| `t=f` local file | yes | varies | varies | local regular PNG path only; never over SSH; **not used for animation** |
| `t=s` shared memory | off | n/a | n/a | capability flag kept off; never emitted |
| `z` z-index | yes | yes | yes | placement passthrough |
| `U=1` placeholders | yes | yes | partial | default under tmux wrap |
| `q=2` quiet / `q=0` verbose | yes | yes | yes | verbose via env / probecap |
| animation `a=f` / `a=a` | yes | yes | varies | gated by the independent animation probe, not the still-image probe |
| `o=z` zlib | yes | yes | varies | only when compressed + `,o=z` overhead is strictly smaller |
| `p=` placement ids | yes | yes | varies | stable per-slot ids for the double-buffer fallback |
| `a=c` composition | yes | yes | varies | capability declared; partial frames use `X=1` overwrite instead |

## Text overlays

Kitty's `z` placement index controls image stacking relative to terminal text.
Use a negative `z_index` to place the image behind text. Termage draws the
image only; after `termage_draw` and `termage_flush`, write text through the
application's normal terminal output at the desired cursor position. In the Go
binding, set `Placement.ZIndex` to a negative value.

TUI frameworks such as Bubble Tea manage their own screen updates. Coordinate
image output with that render cycle instead of writing to the terminal
independently, or a redraw may cover the image. This layering behavior is
Kitty-specific; other protocols do not provide the same z-index guarantee.

## Capability matrix (Plan 130)

What the fake parser and unit suite validate, and what stays conservative:

| Capability | Validated behavior | Fallback when absent |
| --- | --- | --- |
| Basic still-image (`a=q`) | `Gi=31;OK` selects Kitty graphics | `E…` → error bit, no Kitty selection |
| Validated animation (`a=T`/`a=f` + reply) | `Gi=31;OK` on the frame enables terminal-paced preload | `E…`/timeout → animation cleared, basic graphics kept |
| Finite terminal-paced preload | One aggregate packet: root `a=T`, all `a=f` frames, `a=a` gap/start controls; `next_due=0`; ticks emit nothing | Host-paced submit; double-buffer fallback for basic-only |
| Live root-frame editing | One root `a=T` with placement; per-frame `a=f,i=<id>,r=1` edits; host PTS via `next_due`; no `a=a` | Basic-only live falls back to host-paced complete-root submits |
| RGB24/RGBA32 selection | Opaque scan → `f=24`; alpha → `f=32` | n/a |
| Optional zlib (`o=z`) | Only when `kittyZlib` and compressed + overhead is strictly smaller | Raw payload |
| Partial rectangles / composition | `a=f,f=…,s=…,v=…,t=d,i=…,c=N,x=…,y=…,X=1` when `kittyGraphicsPartialFrames` and the cost heuristic prefers | Full-frame `a=f` sequence |
| Placement ids / synchronized double-buffer | Strategy D: two session image ids, stable `p=` ids when `kittyPlacementIds`, `?2026` atomic swap when `synchronizedOutput` | Place-then-delete (brief flicker possible, conservative) |
| Shared memory / file transport | `t=s` capability kept off; animation is `t=d` only | n/a |
| Direct TTY / mux / forced profiles | Direct TTY probes; GNU Screen resolves halfblock (`scroller`); `protocol_override` keeps the vtable default record (`kitty-forced`) | n/a |

Cleanup/stop semantics are bounded: `stop` emits `a=a,i=<id>,s=1`; destroy
emits one `a=d,d=i,i=<id>` per registered id (never `d=a`); the double-buffer
stop deletes both session-owned ids; the probe itself deletes its validation
image (`a=d,d=i,i=31,q=2`) after the animation reply. State is bounded to one
root image id for finite/live sessions and two for the double-buffer fallback.

The fake terminal consumes the animation validation sequence in order (quiet
`a=T` create, `a=f` frame, reply, quiet cleanup), leaving no bytes unread in
the pty. This is parser evidence only; universal live-terminal support is not
claimed beyond the fake parser and unit coverage.

## Live verification

Two live checks verify Kitty graphics support on a real terminal:

### Probe check

```sh
./build/tools/probecap --probe --kitty-verbose --json
```

Must report `"kitty_verbose":true`. On a Kitty graphics terminal,
`./build/tools/probecap --probe --json` must report
`"protocol":"kitty-graphics"`.

### Visual smoke

Build the sample, then:

```sh
TERMAGE_PROTOCOL=kitty ./build/showpng_c samples/data/chicky_512.png 40 12
```

Verify placement and z-index, and that after exit all terminal-side images
are gone (per-id `d=i` teardown).

Update [terminals.md](../terminals.md) when a live version band is signed off.
