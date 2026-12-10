#!/usr/bin/env python3
"""Generate deterministic PNG decoder and cell-renderer golden fixtures.

Plan 020 fixture harness (no network, pure stdlib). Re-run after changing
expected SGR layouts or decoder color-type cases:

    python3 tools/gen_fixtures.py

Outputs:
  - tests/fixtures/png/*           decoder color-type / Adam7 goldens
  - tests/fixtures/halfblock/*     exact halfblock SGR streams + quad PNG
  - tests/fixtures/dot_cell/*      exact Dot-cell renderer streams

Half-block streams must stay byte-identical to the string constants in
tests/unit/test_halfblock.c (truecolor / 256 / 16 for the 2x2 quad).
"""

from pathlib import Path
import struct
import zlib


ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "tests" / "golden" / "png"
HALFBLOCK_OUT = ROOT / "tests" / "golden" / "halfblock"
BLOCKFIT_OUT = ROOT / "tests" / "golden" / "blockfit"
DOT_CELL_OUT = ROOT / "tests" / "golden" / "dot_cell"

# U+2580 UPPER HALF BLOCK
HALF = b"\xE2\x96\x80"


def xterm256_palette():
    base = [
        (0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0),
        (0, 0, 128), (128, 0, 128), (0, 128, 128), (192, 192, 192),
        (128, 128, 128), (255, 0, 0), (0, 255, 0), (255, 255, 0),
        (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255),
    ]
    levels = (0, 95, 135, 175, 215, 255)
    cube = [
        (red, green, blue)
        for red in levels
        for green in levels
        for blue in levels
    ]
    gray = [(8 + 10 * index,) * 3 for index in range(24)]
    return base + cube + gray


def weighted_xterm256(rgb):
    palette = xterm256_palette()
    return min(
        range(256),
        key=lambda index: sum(
            weight * (rgb[channel] - palette[index][channel]) ** 2
            for channel, weight in enumerate((299, 587, 114))
        ),
    )


def chunk(chunk_type: bytes, payload: bytes) -> bytes:
    body = chunk_type + payload
    return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def pack_indices(row: list[int], bit_depth: int) -> bytes:
    result = bytearray((len(row) * bit_depth + 7) // 8)
    for index, value in enumerate(row):
        bit_offset = index * bit_depth
        result[bit_offset // 8] |= value << (8 - bit_depth - bit_offset % 8)
    return bytes(result)


def pixel_bytes(row: list[tuple[int, ...]], color_type: int, bit_depth: int) -> bytes:
    if color_type == 3:
        return pack_indices([pixel[0] for pixel in row], bit_depth)
    if color_type == 0 and bit_depth == 16:
        result = bytearray()
        for pixel in row:
            result += struct.pack(">H", pixel[0])
        return bytes(result)
    return bytes(value for pixel in row for value in pixel)


def adam7_rows(pixels: list[list[tuple[int, ...]]]) -> bytes:
    starts = ((0, 0), (4, 0), (0, 4), (2, 0), (0, 2), (1, 0), (0, 1))
    steps = ((8, 8), (8, 8), (4, 8), (4, 4), (2, 4), (2, 2), (1, 2))
    height = len(pixels)
    width = len(pixels[0])
    result = bytearray()

    for (start_x, start_y), (step_x, step_y) in zip(starts, steps):
        if start_x >= width or start_y >= height:
            continue
        pass_width = (width - start_x + step_x - 1) // step_x
        pass_height = (height - start_y + step_y - 1) // step_y
        for pass_y in range(pass_height):
            row = [
                pixels[start_y + pass_y * step_y][start_x + pass_x * step_x]
                for pass_x in range(pass_width)
            ]
            result.append(0)
            result.extend(pixel_bytes(row, 6, 8))

    return bytes(result)


def write_png(
    name: str,
    width: int,
    height: int,
    color_type: int,
    bit_depth: int,
    rows: list[list[tuple[int, ...]]],
    palette: list[tuple[int, int, int]] | None = None,
    transparency: bytes | None = None,
    interlace: bool = False,
    output_dir: Path | None = None,
) -> None:
    if interlace:
        raw = adam7_rows(rows)
    else:
        raw = b"".join(b"\x00" + pixel_bytes(row, color_type, bit_depth) for row in rows)

    ihdr = struct.pack(">IIBBBBB", width, height, bit_depth, color_type, 0, 0, int(interlace))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
    if palette is not None:
        png += chunk(b"PLTE", bytes(value for entry in palette for value in entry))
    if transparency is not None:
        png += chunk(b"tRNS", transparency)
    png += chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    dest = output_dir if output_dir is not None else OUTPUT
    dest.mkdir(parents=True, exist_ok=True)
    (dest / name).write_bytes(png)


def main() -> None:
    OUTPUT.mkdir(parents=True, exist_ok=True)

    rgba_gradient = [
        [(x * 50 + y * 10, y * 50, (x + y) * 32, x * 64 + y * 16) for x in range(4)]
        for y in range(4)
    ]
    write_png("rgba_gradient.png", 4, 4, 6, 8, rgba_gradient)

    rgb_gradient = [
        [(10 + x * 20 + y * 5, 20 + x * 15 + y * 7, 30 + x * 10 + y * 9) for x in range(8)]
        for y in range(6)
    ]
    write_png("rgb_gradient.png", 8, 6, 2, 8, rgb_gradient)

    gray = [[(0,), (127,), (255,)], [(64,), (192,), (32,)]]
    write_png("gray.png", 3, 2, 0, 8, gray)

    palette = [(255, 0, 0), (0, 0, 255)]
    indexed_one = [
        [(0,), (1,), (0,), (1,)],
        [(1,), (0,), (1,), (0,)],
        [(0,), (1,), (0,), (1,)],
        [(1,), (0,), (1,), (0,)],
    ]
    write_png("palette1.png", 4, 4, 3, 1, indexed_one, palette=palette)

    palette_four = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0)]
    indexed_four = [[(0,), (1,), (2,), (3,)], [(3,), (2,), (1,), (0,)]]
    write_png(
        "palette4_trns.png",
        4,
        2,
        3,
        4,
        indexed_four,
        palette=palette_four,
        transparency=bytes((0, 85, 170, 255)),
    )

    gray16 = [[(0x0000,), (0x1234,)], [(0xABCD,), (0xFFFF,)]]
    write_png("gray16.png", 2, 2, 0, 16, gray16)

    adam7_rgba = [
        [(20 * x + 3 * y, 10 * x + 30 * y, 5 * x + 7 * y, 255 - 20 * x - 10 * y)
         for x in range(5)]
        for y in range(5)
    ]
    write_png("adam7_rgba.png", 5, 5, 6, 8, adam7_rgba, interlace=True)

    # Halfblock end-to-end quad: red/lime over blue/white (2x2 RGBA).
    HALFBLOCK_OUT.mkdir(parents=True, exist_ok=True)
    quad = [
        [(255, 0, 0, 255), (0, 255, 0, 255)],
        [(0, 0, 255, 255), (255, 255, 255, 255)],
    ]
    write_png(
        "halfblock_quad.png", 2, 2, 6, 8, quad, output_dir=HALFBLOCK_OUT
    )

    # Exact SGR streams matching tests/unit/test_halfblock.c (cell 1x2, 2x1).
    truecolor = (
        b"\x1b[38;2;255;0;0;48;2;0;0;255m"
        + HALF
        + b"\x1b[38;2;0;255;0;48;2;255;255;255m"
        + HALF
        + b"\x1b[0m\n"
    )
    xterm256 = b""
    for upper, lower in (((255, 0, 0), (0, 0, 255)),
                         ((0, 255, 0), (255, 255, 255))):
        xterm256 += (
            f"\x1b[38;5;{weighted_xterm256(upper)};48;5;"
            f"{weighted_xterm256(lower)}m".encode("ascii")
            + HALF
        )
    xterm256 += b"\x1b[0m\n"
    xterm16 = (
        b"\x1b[91;104m"
        + HALF
        + b"\x1b[92;107m"
        + HALF
        + b"\x1b[0m\n"
    )
    (HALFBLOCK_OUT / "truecolor_2x1.bin").write_bytes(truecolor)
    (HALFBLOCK_OUT / "xterm256_2x1.bin").write_bytes(xterm256)
    (HALFBLOCK_OUT / "xterm16_2x1.bin").write_bytes(xterm16)

    # SGR run-length collapse: two identical red/blue cells → one SGR.
    collapse = (
        b"\x1b[38;2;255;0;0;48;2;0;0;255m" + HALF + HALF + b"\x1b[0m\n"
    )
    (HALFBLOCK_OUT / "truecolor_collapse_2x1.bin").write_bytes(collapse)

    BLOCKFIT_OUT.mkdir(parents=True, exist_ok=True)
    blockfit_full = b"\x1b[38;2;0;0;0;48;2;255;0;0m \x1b[0m\n"
    blockfit_classes = (
        b"\x1b[38;2;255;0;0;48;2;0;0;0m"
        b"\xe2\x96\x8c\xe2\x96\x80\xe2\x96\x98\xe2\x96\x9a\xe2\x96\x81\xe2\x96\x91"
        b"\x1b[0m\n"
    )
    (BLOCKFIT_OUT / "truecolor_uniform_tie_1x1.bin").write_bytes(blockfit_full)
    (BLOCKFIT_OUT / "truecolor_classes_6x1.bin").write_bytes(blockfit_classes)

    DOT_CELL_OUT.mkdir(parents=True, exist_ok=True)
    dot_cell_dark = b"\x1b[38;2;0;0;0;48;2;0;0;0m\xe2\xa0\x80\x1b[0m\n"
    dot_cell_bright = (
        b"\x1b[38;2;255;255;255;48;2;255;255;255m\xe2\xa3\xbf\x1b[0m\n"
    )
    dot_cell_threshold = (
        b"\x1b[38;2;255;255;128;48;2;64;64;32m\xe2\xa1\x81\x1b[0m\n"
    )
    dot_cell_threshold_boundary = (
        b"\x1b[38;2;128;128;128;48;2;32;32;32m\xe2\xa0\x88\x1b[0m\n"
    )
    dot_cell_low = b"\x1b[90;40m\xe2\xa0\x9b\x1b[0m\n"
    dot_cell_extra = b"\x1b[97;40m\xe2\xa0\x89\x1b[0m\n"
    (DOT_CELL_OUT / "dark_1x1.bin").write_bytes(dot_cell_dark)
    (DOT_CELL_OUT / "bright_1x1.bin").write_bytes(dot_cell_bright)
    (DOT_CELL_OUT / "threshold_1x1.bin").write_bytes(dot_cell_threshold)
    (DOT_CELL_OUT / "threshold_boundary_1x1.bin").write_bytes(dot_cell_threshold_boundary)
    (DOT_CELL_OUT / "low_1x1.bin").write_bytes(dot_cell_low)
    (DOT_CELL_OUT / "extra_1x1.bin").write_bytes(dot_cell_extra)

    print(
        f"wrote PNG goldens under {OUTPUT.relative_to(ROOT)} and "
        f"halfblock goldens under {HALFBLOCK_OUT.relative_to(ROOT)} and "
        f"BlockFit goldens under {BLOCKFIT_OUT.relative_to(ROOT)} and "
        f"Dot-cell goldens under {DOT_CELL_OUT.relative_to(ROOT)}"
    )


if __name__ == "__main__":
    main()
