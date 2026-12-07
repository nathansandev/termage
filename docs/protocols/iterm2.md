# iTerm2 inline images and OSC 1337

Termage draws inline images using OSC 1337. File-loaded PNG and JPEG can reuse
the original bytes. GIF and WebP use a generated PNG. For supported hosts and
required terminal settings, see [Terminal compatibility](../terminals.md).

## Placement and image clearing

Exact stretched placements send width and height in terminal cells. Other
placements can use automatic sizing. Use `TERMAGE_PROTOCOL=iterm2` to force OSC
1337 in a compatible terminal.

`termage_clear_screen` and `termage_clear_region` clear terminal text. OSC 1337
has no image-deletion command that Termage can use to remove an image.
