# SIXEL graphics support

SIXEL is an escape-stream protocol, not a portable terminal drawing API. The
repository therefore has two deliberately different checks:

* `test_sixel` is deterministic. Its test-only decoder parses the emitted DCS,
  raster attributes, palette, repeat runs, and bands. It compares decoded
  palette indices with the internal quantizer for 1xN, Nx1, 1x1, partial-band
  (heights 1/5/6/7/319/320), near-limit height, 256-color, 257-color, and
  dithered images. Raster height is always a multiple of 6: Place height is
  rounded down into real scaled content (tiny 1..5 → one band of scaled
  pixels). No synthetic background pad rows and no trailing band `-` before ST.
* `termage_fake_terminal` uses a Unix PTY. The `non-scroller` and `scroller`
  profiles render an image after detection. The first asserts that no cursor
  query is added; the second answers `CSI 6 n` and asserts the alignment prefix
  before the SIXEL DCS.

The optional live check is intentionally outside the normal test suite:

```sh
sh scripts/sixel-conformance.sh
```

It exits with code 77, and says `SKIP:` loudly, when stdin/stdout are not a
TTY, the built sample or `probecap` is absent, `img2sixel` is unavailable, the
image is missing, or the terminal does not report SIXEL. Set
`TERMAGE_SHOWPNG`, `TERMAGE_PROBECAP`, `TERMAGE_SIXEL_IMAGE`, or
`TERMAGE_SIXEL_TOOL` to use non-default paths/tools.

## Scroll-alignment contract

When the resolved environment looks like a scrolling multiplexer (`TMUX`,
`STY`, `TERM=screen*`, or `TERM=tmux*`), SIXEL drawing may make the terminal
scroll before it places a graphic. The backend attempts compensation only when
all of the following are true:

1. output uses a direct, readable/writable tty file descriptor (a write-only
   stdout may use `/dev/tty` only when it names the same tty);
2. the tty answers a bounded `CSI 6 n` query with a valid cursor report; and
3. the grid height is known and the graphic fits within that viewport.

For a graphic that would cross the bottom, termage emits a bounded CNL/CUU/CHA
prefix before the already-complete SIXEL payload. This moves the cursor through
the scroll region, then returns it to the first row that can contain the
graphic. No absolute CUP is used, so the caller's column and surrounding text
remain owned by the caller.

The fallback is intentionally conservative: callback sinks, pipes, files,
silent contexts, unreadable ttys, query failures/timeouts, unknown grids, and
graphics taller than the viewport receive the historical SIXEL bytes unchanged
(apart from a query on a real tty that was explicitly eligible for the attempt).
The compensation is best effort and never turns an otherwise valid draw into a
failure.

## Known divergence

The fake PTY checks byte-level sequencing and parser behavior; it is not a
terminal renderer. Real terminals differ in cell metrics, scroll-region modes,
SIXEL aspect defaults, palette interpretation, and multiplexer passthrough.
In particular, a successful fake scroller profile does not claim that every
terminal scrolls SIXEL in the same way. Record live results by terminal and
version rather than promoting them to universal support claims.

`--dither` enables Floyd–Steinberg palette remapping for SIXEL only. It has no
effect on halfblock, iTerm2, or Kitty graphics output. The default remains off
for stable, low-bandwidth output and terminal compatibility.
