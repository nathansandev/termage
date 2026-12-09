# Kitty graphics detection, placement, and animation

Termage probes still-image support with `a=q`. It validates terminal-paced
animation separately by creating an image with `a=T`, submitting a frame with
`a=f`, checking the reply, and deleting the probe image. The results determine
which transport and animation features Termage enables.

## Image lifetime

- Image ids are allocated from the **creating context** only.
- Context teardown walks its live-id registry and emits one
  `ESC _ G a=d,d=i,i=<id>… ESC \` per id (quiet mode `q=2` by default).
- The library **does not** emit `d=a` (delete all) so a second concurrent
  context's images stay intact.
- Destroying an image handle detaches registry back-links but leaves the
  terminal id live until the owning context cleans up (caller-owned images).

## Inspect terminal replies with probecap

```sh
./build/tools/probecap --probe --kitty-verbose --json
```

Sets `TERMAGE_KITTY_GRAPHICS_VERBOSE=1` for the process (backend `q=0`) and adds
`kitty_verbose` to the JSON/human report.

## Feature flags and supported hosts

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
Use a negative `z_index` to place the image behind text. Termage draws the image
only; after `termage_draw` and `termage_flush`, write text through the
application's normal terminal output at the desired cursor position. In the Go
binding, set `Placement.ZIndex` to a negative value.

TUI frameworks such as Bubble Tea manage their own screen updates. Coordinate
image output with that render cycle instead of writing to the terminal
independently, or a redraw may cover the image. This layering behavior is
Kitty-specific; other protocols do not provide the same z-index guarantee.

## Animation capabilities and fallbacks

When the separate animation probe succeeds, Termage can preload finite
animations for terminal-paced playback and edit the root frame for live
playback. With basic graphics support, Termage keeps playback host-paced. Finite
sessions can use double buffering with two image IDs. Live sessions can replace
the complete root image.

See [animation in the C API reference](../api.md#animation) for playback and
cleanup requirements.
