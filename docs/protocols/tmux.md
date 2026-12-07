# Render images through tmux

Graphics escape sequences reach the outer terminal when tmux allows passthrough.
Enable it in [tmux settings](#required-tmux-settings) before using a graphics
protocol. Termage can select graphics after a successful probe and uses Kitty
Unicode placeholders to keep images aligned with the tmux grid.

Text-cell renderers work through tmux using ordinary terminal colors and
Unicode. If detection finds no usable graphics or environment candidate, Termage
uses BlockFit. A GNU Screen session identified by `STY` uses Halfblock. See
[text-cell commands](../renderers.md#display-images-without-a-graphics-protocol).

## Required tmux settings

```tmux
set -g allow-passthrough on
```

tmux 3.3+ preferred. Without passthrough, Kitty/iTerm2/SIXEL draws are
swallowed; BlockFit, Dot-cell, and halfblock still work as plain text, subject
to the outer terminal font's glyph coverage.
