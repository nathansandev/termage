#!/usr/bin/env python3
"""Generate deterministic WebP fixtures used by the unit tests."""

from pathlib import Path

from PIL import Image


def make_image(width, height, pixels):
    return Image.frombytes("RGBA", (width, height), bytes(pixels))


def write_webp(image, path, lossless):
    options = {"format": "WEBP", "lossless": lossless, "method": 6}

    if not lossless:
        options["quality"] = 100

    image.save(path, **options)


def build_lossy_gradient():
    pixels = []

    for y in range(6):
        for x in range(8):
            pixels.extend((64 + x * 4 + y * 2,
                           96 + x * 3 + y * 4,
                           128 + x * 2 + y * 3,
                           255))

    return make_image(8, 6, pixels)


def build_lossless_exact():
    pixels = []

    for y in range(6):
        for x in range(8):
            pixels.extend(((x * 31 + y * 17 + 3) % 256,
                           (x * 7 + y * 29 + 11) % 256,
                           (x * 13 + y * 5 + 19) % 256,
                           255))

    return make_image(8, 6, pixels)


def build_lossy_alpha():
    pixels = []

    for y in range(4):
        for x in range(4):
            pixels.extend((80 + x * 4 + y * 3,
                           100 + x * 3 + y * 4,
                           120 + x * 2 + y * 3,
                           192 + x * 8 + y * 4))

    return make_image(4, 4, pixels)


def main():
    output_directory = Path(__file__).resolve().parents[1] / "tests" / "golden" / "webp"
    output_directory.mkdir(parents=True, exist_ok=True)

    write_webp(build_lossy_gradient(), output_directory / "lossy_gradient.webp", False)
    write_webp(build_lossless_exact(), output_directory / "lossless_exact.webp", True)
    write_webp(build_lossy_alpha(), output_directory / "lossy_alpha.webp", False)
    write_webp(make_image(1, 1, (12, 34, 56, 255)),
               output_directory / "one_pixel_lossless.webp", True)

    truncated_source = (output_directory / "lossless_exact.webp").read_bytes()
    (output_directory / "truncated.webp").write_bytes(
        truncated_source[:len(truncated_source) // 2])

    corrupt_source = bytearray(
        (output_directory / "lossless_exact.webp").read_bytes())
    corrupt_offset = corrupt_source.index(b"VP8L") + 4
    corrupt_source[corrupt_offset] ^= 0xFF
    (output_directory / "corrupt.webp").write_bytes(corrupt_source)

    # animated.webp — 4x4, 3 solid frames, differing durations.
    frames = [
        Image.new("RGBA", (4, 4), (255, 0, 0, 255)),
        Image.new("RGBA", (4, 4), (0, 0, 255, 255)),
        Image.new("RGBA", (4, 4), (0, 255, 0, 255)),
    ]
    frames[0].save(
        output_directory / "animated.webp",
        save_all=True,
        append_images=frames[1:],
        duration=[50, 100, 150],
        loop=0,
        lossless=True,
    )


if __name__ == "__main__":
    main()
