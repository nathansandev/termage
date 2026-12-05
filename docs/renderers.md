# Cell renderers

termage has three text-cell renderers alongside its image protocols. They use
Unicode glyphs and SGR colors, so they work without a terminal image protocol
or multiplexer passthrough. Select one with `TERMAGE_PROTOCOL` or
`termage_config.protocol_override`.

## Strategies and protocols

| Renderer | Selection | Representation | Notes |
| --- | --- | --- | --- |
| Kitty graphics | `kitty` | Terminal graphics protocol | Uses Kitty graphics sequences when the terminal supports them. |
| iTerm2 | `iterm2` | OSC 1337 image sequences | Terminal support and image settings are required. |
| SIXEL | `sixel` | SIXEL raster graphics | Terminal support is required; palette and placement vary by implementation. |
| BlockFit | `blockfit` | Block and shade glyphs with foreground/background SGR colors | Fits candidate glyph masks and two colors to each cell. |
| Dot-cell | `dot-cell` | Braille-pattern glyphs with foreground/background SGR colors | Encodes eight dot regions per character cell. |
| Halfblock | `halfblock` | Upper-half-block glyphs with foreground/background SGR colors | Represents two vertical pixel areas per character cell. |

Kitty, iTerm2, and SIXEL are image protocols; the three cell strategies emit
text. BlockFit considers a configurable set of block, quadrant, diagonal,
fractional, and shade glyphs. Dot-cell uses the Unicode Braille Patterns block.
Halfblock uses `U+2580` and is the simplest text representation.

## Selection and fallback

`TERMAGE_PROTOCOL=auto` is the only `TERMAGE_PROTOCOL` value that delegates to
detection. A named selector forces that renderer, including `blockfit`,
`dot-cell`, and `halfblock`; it does not check that the terminal can display the
selected glyphs or support the selected image protocol. `none` is not a valid
selector. An invalid value is ignored by the environment scan.

Without an override, the resolver prefers halfblock when `STY` identifies a
GNU Screen session, then a successful Kitty graphics probe, then a successful
SIXEL probe, then conclusive environment candidates for Kitty, iTerm2, SIXEL,
and halfblock. If no candidate resolves, it selects BlockFit. In particular,
automatic detection does not select Dot-cell. In tmux, a suitable TTY enables
graphics probing through passthrough. Environment scanning still runs when
active probing is unavailable.
See [Terminal matrix](terminals.md) for terminal-specific detection behavior.

## Cell-renderer configuration

The following environment values are read during detection. An equivalent
explicit `termage_config` value takes precedence over the corresponding
environment setting. Zero/inherit values leave the setting available to
environment configuration.

| Variable | Accepted values | Effect |
| --- | --- | --- |
| `TERMAGE_PROTOCOL` | `auto`, `kitty`, `iterm2`, `sixel`, `halfblock`, `blockfit`, `dot-cell` | Selects a protocol. Only `auto` delegates to detection. |
| `TERMAGE_RES` | `low`, `medium`, `high`, `extra` | Selects the cell sampling preset. Defaults to `high`. |
| `TERMAGE_DITHER` | `off`, `fs` | Disables or enables Floyd-Steinberg dithering for cell renderers. The default is off except where a preset supplies another default. |
| `TERMAGE_DEPTH` | `16`, `256`, `24` | Selects VGA 16-color, xterm-256, or truecolor output for cell renderers. Defaults to 24. |
| `TERMAGE_BLOCKFIT_GRID` | `2`, `4`, `8` | Sets BlockFit source samples per cell dimension. Defaults to 8. |
| `TERMAGE_BLOCKFIT_GLYPHS` | `minimal`, `standard`, `full` | Selects BlockFit's glyph candidate set. Defaults to `standard`. |
| `TERMAGE_CELL` | `<width>x<height>` | Supplies explicit cell dimensions in pixels and skips the cell-size query. |

The presets set these inherited values:

| Preset | Grid | BlockFit glyphs | Dithering |
| --- | --- | --- | --- |
| `low` | 2×2 | minimal | off |
| `medium` | 4×4 | standard | off |
| `high` | 8×8 | standard | off |
| `extra` | 8×8 | full | Floyd-Steinberg |

Explicit `TERMAGE_BLOCKFIT_GRID`, `TERMAGE_BLOCKFIT_GLYPHS`, and
`TERMAGE_DITHER` values override the corresponding preset defaults. A
`termage_config` value explicitly supplied by the application takes precedence
over environment values. `color_depth_hint` accepts 16, 256, or 24; zero allows
`TERMAGE_DEPTH` to set the depth during detection. `sixel_dither` is a separate
option and applies only to SIXEL.

## Command cookbook

Build the C image sample and gallery from the repository root:

```sh
make lib c-sample-build c-gallery-build
```

Run `showpng` with automatic selection, or force an image protocol or a cell
strategy:

```sh
./build/showpng_c samples/data/chicky_512.png 40 12
TERMAGE_PROTOCOL=kitty ./build/showpng_c samples/data/chicky_512.png 40 12
TERMAGE_PROTOCOL=iterm2 ./build/showpng_c samples/data/chicky_512.png 40 12
TERMAGE_PROTOCOL=sixel ./build/showpng_c samples/data/chicky_512.png 40 12
TERMAGE_PROTOCOL=blockfit ./build/showpng_c samples/data/chicky_512.png 40 12
TERMAGE_PROTOCOL=dot-cell ./build/showpng_c samples/data/chicky_512.png 40 12
TERMAGE_PROTOCOL=halfblock ./build/showpng_c samples/data/chicky_512.png 40 12
```

Run the gallery with each cell strategy, preset, or granular setting:

```sh
TERMAGE_PROTOCOL=blockfit ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=dot-cell ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=halfblock ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=blockfit TERMAGE_RES=low ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=blockfit TERMAGE_RES=medium ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=blockfit TERMAGE_RES=high ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=blockfit TERMAGE_RES=extra ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=blockfit TERMAGE_BLOCKFIT_GRID=2 TERMAGE_BLOCKFIT_GLYPHS=minimal TERMAGE_DITHER=off TERMAGE_DEPTH=16 ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=blockfit TERMAGE_BLOCKFIT_GRID=4 TERMAGE_BLOCKFIT_GLYPHS=standard TERMAGE_DITHER=fs TERMAGE_DEPTH=256 ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=blockfit TERMAGE_BLOCKFIT_GRID=8 TERMAGE_BLOCKFIT_GLYPHS=full TERMAGE_DITHER=fs TERMAGE_DEPTH=24 ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=kitty ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=iterm2 ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
TERMAGE_PROTOCOL=sixel ./build/gallery_c samples/data/building.jpg samples/data/fruits.jpg samples/data/chicky_512.png samples/data/home.jpg samples/data/butterfly.jpg samples/data/gradient.png
```

These commands select renderers, but successful output still depends on the
terminal's support for the chosen protocol and font's coverage of the chosen
Unicode glyphs.

## Font variability checklist

- Check that the terminal font contains the block and Braille characters used
  by the selected strategy. Missing glyphs and font fallback can change widths
  or appearance.
- Compare output at the actual terminal size and font. Cell pixel dimensions
  influence scaling and aspect preservation.
- If a font renders only a limited set of block characters consistently, try
  `TERMAGE_RES=low`. Its BlockFit preset uses the minimal glyph set.
- If BlockFit glyph coverage is still unsuitable, use `TERMAGE_PROTOCOL=halfblock`.
  Halfblock uses a single glyph and is the automatic choice under GNU Screen.
- Set `TERMAGE_CELL=8x16` (or the measured cell dimensions) when the terminal
  does not report accurate cell dimensions.

## Golden fixtures

Golden outputs for the cell strategies are generated from the bundled sample
fixtures. Regenerate them from the repository root with:

```sh
python3 tools/gen_fixtures.py
```
