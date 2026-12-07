# Codec parity contract

`test_parity` emits a deterministic snapshot of the fixed JPEG/WebP corpus,
including all three frames of `webp/animated.webp` through the animation demux
API. The vendored and system configurations must have exactly the same
dimensions, RGBA plane shape, stride, and alpha channel. JPEG IDCT/upsampling
implementations may differ in low bits, so `compare_parity.py` permits a maximum
absolute channel difference of **8** and a corpus-record mean absolute
difference of **1.0**. These thresholds are deliberately fixed here rather than
discovered per run; a change that exceeds them is a compatibility bug or
requires an explicitly reviewed contract update.

The CI parity job produces one snapshot with `TERMAGE_JPEG=vendor` /
`TERMAGE_WEBP=vendor` and one with both knobs set to `system`, then invokes the
comparator. The normal unit test still runs in every individual configuration so
a missing or malformed corpus cannot silently pass a system build.

Run the same contract locally from the repository root (with system JPEG/WebP
development packages and pkg-config available):

```sh
cmake -S . -B build/parity-vendor -DTERMAGE_JPEG=vendor -DTERMAGE_WEBP=vendor
cmake --build build/parity-vendor --target test_parity
build/parity-vendor/tests/parity/test_parity --output /tmp/termage-vendor.parity

cmake -S . -B build/parity-system -DTERMAGE_JPEG=system -DTERMAGE_WEBP=system
cmake --build build/parity-system --target test_parity
build/parity-system/tests/parity/test_parity --output /tmp/termage-system.parity

python3 tests/parity/compare_parity.py \
  /tmp/termage-vendor.parity /tmp/termage-system.parity
```
