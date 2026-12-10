# Cross-language golden contract

This directory is the deterministic ABI contract for the C, C++20, safe Rust,
and Go bindings. Each program performs the same public operations:

1. create a half-block context without a terminal or output sink;
1. perform a zero-capacity passthrough read and reject malformed GIF bytes
   through the explicit loader;
1. create a 2×2 RGBA image and verify its dimensions;
1. create an animation, feed two copied frames, set a finite loop count, and
   verify frame count, dimensions, normalized delays, stride, and pixels; and
1. stop and destroy the animation before the context.

Only after all checks pass does a program write the fixed 11-byte token
`hello world` to stdout. `compare.py` computes FNV-1a-64 over the exact stdout
bytes and compares each result with [`golden.hashes`](golden.hashes). The fixed
token keeps the hash vector independent of compiler, allocator, terminal, and
line-ending behavior; the API assertions are the binding parity portion of the
contract.

Run from a Unix checkout after a CMake static build:

```sh
bash tests/fixtures/crosslang/run.sh build
```

The runner builds no Windows variant: the library and the Go binding are
explicitly Unix-only. It is wired into the `crosslang-golden` CI job.
