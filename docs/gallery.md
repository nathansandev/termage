# Interactive gallery example

The C gallery demonstrates termage's image rendering in a real terminal. It
uses the same six bundled photos in a 4+2 layout and can render them through
Kitty graphics, iTerm2, SIXEL, or half-block characters. These are terminal
captures of the running example.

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
```

The terminal must support the selected protocol. Omit `TERMAGE_PROTOCOL` to
let termage detect the available renderer. Use `./scripts/gallery.sh --help`
for layout and SIXEL dithering options. To set each of the four top-row image
canvases to 18 by 10 cells, run:

```sh
./scripts/gallery.sh 18 10
```

The two feature images remain larger.

## Protocol comparison

All four screenshots use the same gallery layout. Kitty, iTerm2, and SIXEL
draw bitmap graphics. Half-block mode represents each pair of vertical pixels
with terminal text cells, so its fine detail and color reproduction differ.
Terminal implementations can also vary in palette and image placement.

### Kitty graphics

![The gallery rendered with Kitty graphics in Konsole](images/gallery-kitty.png)

### iTerm2

![The gallery rendered with the iTerm2 image protocol in Konsole](images/gallery-iterm2.png)

### SIXEL

![The gallery rendered with SIXEL in Konsole](images/gallery-sixel.png)

SIXEL uses raster bands that may extend up to five pixels below the requested
image height. The gallery repaints each caption strip after drawing so the
label background remains consistent. See the [SIXEL protocol notes](protocols/sixel.md)
for details.

### Half-block

![The gallery rendered with half-block characters in Konsole](images/gallery-halfblock.png)
