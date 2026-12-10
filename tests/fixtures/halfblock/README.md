# Half-block golden fixtures (Plan 020)

Exact byte streams and the PNG used by `tests/unit/test_halfblock.c`.

| File | Role | | --- | --- | | `halfblock_quad.png` | 2×2 RGBA (red/lime over
blue/white) for PNG→draw e2e | | `truecolor_2x1.bin` | SGR truecolor stream for
2 cols × 1 row, cell 1×2 | | `xterm256_2x1.bin` | Same layout,
`color_depth_hint = 256` | | `xterm16_2x1.bin` | Same layout,
`color_depth_hint = 16` | | `truecolor_collapse_2x1.bin` | Identical adjacent
cells → one SGR (run-length) |

Regenerate (deterministic; no network):

```sh
python3 tools/gen_fixtures.py
```

The generator also writes PNG decoder goldens under `tests/fixtures/png/`. Do not
hand-edit the `.bin` files; change `tools/gen_fixtures.py` and re-run so unit
goldens stay in lockstep with the script.
