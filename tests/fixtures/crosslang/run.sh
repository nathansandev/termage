#!/usr/bin/env bash
# Build/run the four binding programs and compare their deterministic stdout
# with golden.hashes using FNV-1a-64. This is a Unix-only contract: Go cgo,
# termage's POSIX C core, and the existing Rust/CMake policy all remain Unix.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"
LIB="${TERMAGE_C_LIBRARY:-$BUILD_DIR/libtermage.a}"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/termage-crosslang.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

if [[ ! -f "$LIB" ]]; then
    echo "error: C static library not found: $LIB" >&2
    echo "hint: pass the CMake build directory as the first argument" >&2
    exit 1
fi

"${CC:-cc}" -std=c17 -Wall -Wextra -Wpedantic -Werror \
    -I"$ROOT/include" \
    "$ROOT/tests/fixtures/crosslang/c/main.c" "$LIB" -lm \
    -o "$WORK/crosslang-c"

"${CXX:-c++}" -std=c++20 -Wall -Wextra -Wpedantic -Werror \
    -I"$ROOT/include" -I"$ROOT/bindings/cpp/include" \
    "$ROOT/tests/fixtures/crosslang/cpp/main.cpp" "$LIB" -lm \
    -o "$WORK/crosslang-cpp"

"$WORK/crosslang-c" >"$WORK/c.out"
"$WORK/crosslang-cpp" >"$WORK/cpp.out"

CARGO_TARGET_DIR="${CARGO_TARGET_DIR:-$WORK/cargo}" cargo run --quiet --manifest-path \
    "$ROOT/tests/fixtures/crosslang/rust/Cargo.toml" >"$WORK/rust.out"

# The Go binding compiles its committed amalgamation without system discovery.
(cd "$ROOT/tests/fixtures/crosslang/go" && \
    env -u PKG_CONFIG_PATH -u LD_LIBRARY_PATH PKG_CONFIG=/bin/false \
    go run .) >"$WORK/go.out"

python3 "$ROOT/tests/fixtures/crosslang/compare.py" \
    --golden "$ROOT/tests/fixtures/crosslang/golden.hashes" \
    "c=$WORK/c.out" "cpp=$WORK/cpp.out" \
    "rust=$WORK/rust.out" "go=$WORK/go.out"
