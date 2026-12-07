# SIXEL raster output, placement, and scrolling

Termage sends SIXEL images as six-pixel raster bands.

## Placement and palette

An exact stretched SIXEL placement may draw up to five pixels below its
requested height. A cell gutter is advisable when placing other graphics
immediately underneath it. SIXEL raster attributes specify nominal dimensions
but do not clip encoded pixels. The gallery reserves a gutter and restores its
separators after each graphic because SIXEL band completion can overdraw them.

SIXEL graphics are raster data and do not preserve the terminal's text-cell
background styling. Raster bands can extend below the requested image height, so
cells in the caption line may be affected even when the image itself looks
correct. Applications that place text or colored cells directly below a SIXEL
image should repaint that area after drawing the image. The gallery example
repaints each full caption strip with its card background before writing the
label; this keeps label backgrounds consistent with Kitty, iTerm2, and
half-block output.

## Keep text aligned after scrolling

When the resolved environment looks like a scrolling multiplexer (`TMUX`, `STY`,
`TERM=screen*`, or `TERM=tmux*`), SIXEL drawing may make the terminal scroll
before it places a graphic. The backend attempts compensation only when all of
the following are true:

1. output uses a direct, readable/writable tty file descriptor (a write-only
   stdout may use `/dev/tty` only when it names the same tty);
1. the tty answers a bounded `CSI 6 n` query with a valid cursor report; and
1. the grid height is known and the graphic fits within that viewport.

For a graphic that would cross the bottom, termage emits a bounded CNL/CUU/CHA
prefix before the already-complete SIXEL payload. This moves the cursor through
the scroll region, then returns it to the first row that can contain the
graphic. No absolute CUP is used, so the caller's column and surrounding text
remain owned by the caller.

The fallback is intentionally conservative: callback sinks, pipes, files, silent
contexts, unreadable ttys, query failures/timeouts, unknown grids, and graphics
taller than the viewport receive the historical SIXEL bytes unchanged (apart
from a query on a real tty that was explicitly eligible for the attempt). The
compensation is best effort and never turns an otherwise valid draw into a
failure.

## Known terminal differences

Terminal handling can vary with cell metrics, scroll-region modes, SIXEL aspect
defaults, palette interpretation, and multiplexer passthrough.

`--dither` enables Floyd–Steinberg palette remapping for SIXEL only. It has no
effect on halfblock, iTerm2, or Kitty graphics output. The default remains off
for stable, low-bandwidth output and terminal compatibility.
