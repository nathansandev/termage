# termage — Format Support

Status of this file: SVG policy (decision D8) plus the supported codec
set after Plans 045/070. Limits and security notes live in docs/SECURITY.md;
sniffing order is magic-byte based in `termage_image_load`.

## SVG

- **Static SVG is supported when `librsvg` and `cairo` are available at
  runtime.** termage loads them via `dlopen` at first use — there is no
  link-time dependency and nothing vendored. On systems without these
  libraries, loading a `.svg` through `termage_image_load` /
  `termage_image_load_file` returns `TERMAGE_STATUS_UNSUPPORTED` (set
  `TERMAGE_DEBUG=1` for the `dlerror` reason). Minimum librsvg 2.40;
  2.52+ preferred (newer render/size APIs are used when present).
- **What you get is exactly what librsvg renders** — CSS, text with
  system fonts, gradients, filters — rasterized at natural size and then
  scaled/composited by the normal placement pipeline like any decoded
  image. termage adds no SVG features of its own and fixes no librsvg
  bugs; report rendering issues upstream.
- **License note:** LGPL code is only ever dynamically loaded, never
  linked into or vendored with this Apache-2.0 library.
- **Animated SVG is not interpreted — ever.** termage contains no SMIL
  or CSS-animation engine (decision D8). Animated SVG arrives as
  WebP/GIF frames: transcode once at authoring time
  (`animated.svg` → animated WebP or GIF), and the animation
  paths play the result on every protocol (Kitty graphics protocol terminal-driven
  composition, host-driven loops, iTerm2 GIF passthrough).
