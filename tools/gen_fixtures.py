#!/usr/bin/env python3
"""Generate the small, deterministic PNG decoder golden files."""

from pathlib import Path
import struct
import zlib


ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "tests" / "golden" / "png"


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
    (OUTPUT / name).write_bytes(png)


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


if __name__ == "__main__":
    main()
