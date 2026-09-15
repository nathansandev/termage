#!/usr/bin/env python3
"""Compare vendored and system codec parity snapshots.

The contract is intentionally wider than a bit-exact JPEG comparison: both
implementations must agree on structure exactly, while channel values may
differ by at most eight levels per channel and 1.0 mean absolute level over
the fixed corpus. Alpha is required to remain bit-exact.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

MAX_CHANNEL_DELTA = 8
MAX_MEAN_ABS_DELTA = 1.0


def read_snapshot(path: Path) -> tuple[dict[str, str], dict[str, tuple[int, int, int, bytes]]]:
    metadata: dict[str, str] = {}
    records: dict[str, tuple[int, int, int, bytes]] = {}
    for raw in path.read_text(encoding="utf-8").splitlines():
        if not raw:
            continue
        if raw.startswith("#"):
            fields = raw[1:].strip().split()
            if not fields or fields[0] != "termage-parity-v1":
                raise ValueError(f"{path}: invalid metadata line")
            for field in fields[1:]:
                key, separator, value = field.partition("=")
                if not separator:
                    raise ValueError(f"{path}: invalid metadata field {field!r}")
                metadata[key] = value
            continue

        fields = raw.split("|", 5)
        if len(fields) != 6:
            raise ValueError(f"{path}: invalid record {raw!r}")
        fmt, name, width, height, stride, hex_pixels = fields
        try:
            record = (int(width), int(height), int(stride), bytes.fromhex(hex_pixels))
        except ValueError as exc:
            raise ValueError(f"{path}: invalid record {name!r}") from exc
        if name in records:
            raise ValueError(f"{path}: duplicate record {name!r}")
        records[f"{fmt}/{name.split('/', 1)[-1]}"] = record
    return metadata, records


def compare(left: Path, right: Path) -> int:
    try:
        left_metadata, left_records = read_snapshot(left)
        right_metadata, right_records = read_snapshot(right)
    except (OSError, ValueError) as exc:
        print(f"parity: {exc}", file=sys.stderr)
        return 2

    if left_metadata.get("jpeg_backend") != "vendor":
        print(f"parity: {left} is not a vendor snapshot", file=sys.stderr)
        return 2
    if right_metadata.get("jpeg_backend") != "system":
        print(f"parity: {right} is not a system snapshot", file=sys.stderr)
        return 2
    if left_metadata.get("webp_backend") != "vendor":
        print(f"parity: {left} is not a vendor snapshot", file=sys.stderr)
        return 2
    if right_metadata.get("webp_backend") != "system":
        print(f"parity: {right} is not a system snapshot", file=sys.stderr)
        return 2

    if set(left_records) != set(right_records):
        print("parity: corpus records differ", file=sys.stderr)
        print(f"  only left: {sorted(set(left_records) - set(right_records))}", file=sys.stderr)
        print(f"  only right: {sorted(set(right_records) - set(left_records))}", file=sys.stderr)
        return 1

    for name in sorted(left_records):
        left_width, left_height, left_stride, left_pixels = left_records[name]
        right_width, right_height, right_stride, right_pixels = right_records[name]

        if (left_width, left_height, left_stride) != (
            right_width,
            right_height,
            right_stride,
        ):
            print(f"parity: structure mismatch for {name}", file=sys.stderr)
            return 1
        if len(left_pixels) != len(right_pixels):
            print(f"parity: plane size mismatch for {name}", file=sys.stderr)
            return 1
        expected_bytes = left_stride * left_height
        if len(left_pixels) != expected_bytes:
            print(f"parity: invalid plane size for {name}", file=sys.stderr)
            return 1

        deltas = [abs(a - b) for a, b in zip(left_pixels, right_pixels)]
        max_delta = max(deltas, default=0)
        mean_delta = sum(deltas) / len(deltas) if deltas else 0.0

        if left_pixels[3::4] != right_pixels[3::4]:
            print(f"parity: alpha mismatch for {name}", file=sys.stderr)
            return 1
        if max_delta > MAX_CHANNEL_DELTA or mean_delta > MAX_MEAN_ABS_DELTA:
            print(
                f"parity: pixel drift for {name}: max={max_delta} "
                f"mean={mean_delta:.6f}",
                file=sys.stderr,
            )
            return 1

    print(
        f"ok: {len(left_records)} codec records; "
        f"max channel delta <= {MAX_CHANNEL_DELTA}, "
        f"mean absolute delta <= {MAX_MEAN_ABS_DELTA}",
    )
    return 0


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("vendor", type=Path)
    parser.add_argument("system", type=Path)
    args = parser.parse_args()
    return compare(args.vendor, args.system)


if __name__ == "__main__":
    raise SystemExit(main())
