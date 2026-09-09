#!/usr/bin/env python3
"""Generate deterministic GIF fixtures used by tests/unit/test_gif.c.

Produces:
  basic.gif       — 8x8 two-color GIF89a (non-interlaced, opaque)
  gif87a.gif      — same pixels as basic, forced GIF87a header
  interlace.gif   — 8x8 interlaced, distinct per-pixel colors
  transparent.gif — 4x4 with a transparent index (checker)
  truncated.gif   — basic.gif cut mid-stream
  corrupt.gif     — valid header + garbage image data
"""

from __future__ import annotations

from pathlib import Path

from PIL import Image


def build_basic() -> Image.Image:
    image = Image.new("P", (8, 8))
    image.putpalette([
        255, 0, 0,    # 0 red
        0, 0, 255,    # 1 blue
    ] + [0, 0, 0] * 254)
    pixels = image.load()
    for y in range(8):
        for x in range(8):
            pixels[x, y] = 0 if (x + y) % 2 == 0 else 1
    return image


def build_interlace() -> Image.Image:
    """8x8 with unique-ish RGB so de-interlace order is observable."""
    image = Image.new("P", (8, 8))
    palette = []
    for i in range(64):
        palette.extend([(i * 3) & 255, (i * 5) & 255, (i * 7) & 255])
    palette.extend([0, 0, 0] * (256 - 64))
    image.putpalette(palette)
    pixels = image.load()
    for y in range(8):
        for x in range(8):
            pixels[x, y] = y * 8 + x
    return image


def build_transparent() -> Image.Image:
    """4x4 checker: index 0 = opaque green, index 1 = transparent."""
    image = Image.new("P", (4, 4))
    image.putpalette([
        0, 200, 0,    # 0 green
        0, 0, 0,      # 1 placeholder (transparent)
    ] + [0, 0, 0] * 254)
    pixels = image.load()
    for y in range(4):
        for x in range(4):
            pixels[x, y] = 1 if (x + y) % 2 == 1 else 0
    # info transparency: palette index 1 is fully transparent
    image.info["transparency"] = 1
    return image


def expected_basic_rgba() -> bytes:
    out = bytearray()
    for y in range(8):
        for x in range(8):
            if (x + y) % 2 == 0:
                out.extend((255, 0, 0, 255))
            else:
                out.extend((0, 0, 255, 255))
    return bytes(out)


def expected_interlace_rgba() -> bytes:
    out = bytearray()
    for y in range(8):
        for x in range(8):
            i = y * 8 + x
            out.extend(((i * 3) & 255, (i * 5) & 255, (i * 7) & 255, 255))
    return bytes(out)


def expected_transparent_rgba() -> bytes:
    out = bytearray()
    for y in range(4):
        for x in range(4):
            if (x + y) % 2 == 1:
                out.extend((0, 0, 0, 0))
            else:
                out.extend((0, 200, 0, 255))
    return bytes(out)


def c_array(name: str, data: bytes) -> str:
    lines = [f"static const uint8_t {name}[] = {{"]
    for i in range(0, len(data), 16):
        chunk = data[i:i + 16]
        lines.append("    " + ", ".join(f"{b}" for b in chunk) + ",")
    lines.append("};")
    return "\n".join(lines)


def main() -> None:
    root = Path(__file__).resolve().parents[1]
    out_dir = root / "tests" / "golden" / "gif"
    out_dir.mkdir(parents=True, exist_ok=True)

    basic = build_basic()
    basic.save(out_dir / "basic.gif", format="GIF", optimize=False)

    # Force GIF87a by rewriting the version bytes on a copy of basic.
    basic_bytes = (out_dir / "basic.gif").read_bytes()
    if basic_bytes[:6] not in (b"GIF89a", b"GIF87a"):
        raise RuntimeError("basic.gif missing GIF signature")
    gif87 = b"GIF87a" + basic_bytes[6:]
    (out_dir / "gif87a.gif").write_bytes(gif87)

    interlace = build_interlace()
    interlace.save(out_dir / "interlace.gif", format="GIF", interlace=True,
                   optimize=False)

    transparent = build_transparent()
    transparent.save(out_dir / "transparent.gif", format="GIF",
                     transparency=1, optimize=False)

    # Truncated mid-LZW: keep header + GCT + image descriptor start, cut deep.
    cut = max(20, len(basic_bytes) // 2)
    (out_dir / "truncated.gif").write_bytes(basic_bytes[:cut])

    # Corrupt: valid signature/LSD/GCT from basic, then garbage image block.
    # Find first image descriptor (0x2C) and replace stream after it.
    idx = basic_bytes.find(b"\x2c")
    if idx < 0:
        raise RuntimeError("basic.gif has no image descriptor")
    header = basic_bytes[: idx + 10]  # through packed field of descriptor
    garbage = bytes((i * 13 + 7) % 256 for i in range(64))
    (out_dir / "corrupt.gif").write_bytes(header + garbage + b"\x3b")

    # animated.gif / animated_disposal3.gif are hand-crafted (dirty-rect
    # frames + explicit disposal) so the compositor unit tests stay
    # deterministic. See tests/unit/test_animation.c. Do not overwrite them
    # from PIL here — PIL expands frames to full-canvas with opaque fill.

    # Print expected RGBA for embedding in the unit test (deterministic).
    print("/* expected pixel dumps — paste into test_gif.c if regenerating */")
    print(c_array("k_basicRgba", expected_basic_rgba()))
    print(c_array("k_interlaceRgba", expected_interlace_rgba()))
    print(c_array("k_transparentRgba", expected_transparent_rgba()))
    print(f"wrote fixtures to {out_dir}")


if __name__ == "__main__":
    main()
