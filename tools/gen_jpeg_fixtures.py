#!/usr/bin/env python3
"""Generate deterministic JPEG fixtures used by the unit tests.

The three baseline fixtures (baseline_gradient.jpg, grayscale_4x4.jpg,
one_by_one.jpg) were produced by an earlier toolchain and are kept as-is;
this script only (re)generates the fixtures that depend on this encoder:
progressive.jpg, truncated.jpg, and corrupt.jpg.
"""

from pathlib import Path

from PIL import Image


def build_gradient():
    image = Image.new("RGB", (8, 6))
    pixels = image.load()

    for y in range(6):
        for x in range(8):
            pixels[x, y] = (x * 30, y * 40, 128)

    return image


def marker_end(data, offset):
    """Return the offset just past the segment that starts at `offset`."""
    length = int.from_bytes(data[offset + 2:offset + 4], "big")
    return offset + 2 + length


def main():
    output_directory = Path(__file__).resolve().parents[1] / "tests" / "golden" / "jpeg"
    output_directory.mkdir(parents=True, exist_ok=True)

    gradient = build_gradient()
    # quality=100 with 4:4:4 (no chroma subsampling) keeps the small 8x6
    # gradient within the unit test's +-3 per-channel tolerance.
    gradient.save(output_directory / "progressive.jpg", "JPEG",
                  progressive=True, quality=100, subsampling=0)

    baseline = (output_directory / "baseline_gradient.jpg").read_bytes()

    # Truncated mid-scan: stb_image leniently decodes partial entropy-coded
    # scan data (its byte reader returns 0 past EOF, so truncated scans decode
    # as garbage), so the cut lands inside the SOS scan header (byte 600 of
    # 678) where the decoder must reject the incomplete scan.
    (output_directory / "truncated.jpg").write_bytes(baseline[:600])

    # Valid header (SOI + APP0 + DQT + SOF0) followed by garbage bytes.
    # stb_image treats unknown post-header markers as success, so the garbage
    # leads with a corrupt SOS (FF DA, length 0) to force a scan-header error.
    offset = 2  # skip SOI, which carries no length field
    while offset < len(baseline):
        marker = baseline[offset + 1]
        if marker == 0xC0:  # SOF0: keep through the end of this segment
            header_end = marker_end(baseline, offset)
            break
        offset = marker_end(baseline, offset)
    else:
        raise RuntimeError("baseline_gradient.jpg has no SOF0 marker")

    garbage = bytes((i * 7 + 3) % 254 + 1 for i in range(252))
    (output_directory / "corrupt.jpg").write_bytes(
        baseline[:header_end] + b"\xff\xda\x00\x00" + garbage)


if __name__ == "__main__":
    main()