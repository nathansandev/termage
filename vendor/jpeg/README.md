# stb_image JPEG vendoring

This directory vendors `stb_image.h` from the `nothings/stb` repository at
commit `2c980bb59875b0d32144a71867fbdebb2f77cd20` (the repository's current
`master` commit fetched on 2026-09-07).

Source URL:

<https://raw.githubusercontent.com/nothings/stb/2c980bb59875b0d32144a71867fbdebb2f77cd20/stb_image.h>

The pinned header reports version 2.30. `src/codec/jpeg_decode.c` enables only
the JPEG decoder and uses `stbi_load_from_memory` to produce RGBA8 pixels.
The header is third-party code; see `LICENSE` for its license text and
`SELECTION.md` for the decoder-selection checklist, exact file inventory, and
update procedure.
