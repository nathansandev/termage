# Interactive gallery example

The C gallery displays six bundled images in a 4+2 layout and supports all
six renderers.

## Run it

From the repository root, run the gallery in an interactive terminal:

```sh
./scripts/gallery.sh
```

The script builds the C example and uses the bundled images. To select a
renderer explicitly, set `TERMAGE_PROTOCOL`:

```sh
TERMAGE_PROTOCOL=kitty ./scripts/gallery.sh
TERMAGE_PROTOCOL=iterm2 ./scripts/gallery.sh
TERMAGE_PROTOCOL=sixel ./scripts/gallery.sh
TERMAGE_PROTOCOL=halfblock ./scripts/gallery.sh
TERMAGE_PROTOCOL=blockfit ./scripts/gallery.sh
TERMAGE_PROTOCOL=dot-cell ./scripts/gallery.sh
```

The terminal must support the selected protocol. Omit `TERMAGE_PROTOCOL` to
let termage detect the available renderer. Use `./scripts/gallery.sh --help`
for layout and SIXEL dithering options. To set each of the four top-row image
canvases to 18 by 10 cells, run:

```sh
./scripts/gallery.sh 18 10
```

The two feature images remain larger.

## Rendering differences

Kitty, iTerm2, and SIXEL draw bitmap graphics. Halfblock, BlockFit, and
Dot-cell draw colored text cells. See [Cell renderers](renderers.md) for
glyph and color settings.

SIXEL uses raster bands that may extend up to five pixels below the requested
image height. The gallery repaints each caption strip after drawing so the
label background remains consistent. See the [SIXEL protocol notes](protocols/sixel.md)
for details.
