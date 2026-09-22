#!/usr/bin/env bash
set -euo pipefail

script_dir="$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$script_dir/../../.." && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

export PKG_CONFIG=/bin/false
unset PKG_CONFIG_PATH LD_LIBRARY_PATH

bundle="$work/thirdparty/termage"
mkdir -p "$work/thirdparty"
python3 "$repo_root/tools/make_release_bundle.py" --out-dir "$bundle"

cc -std=c17 -I"$bundle" -c "$bundle/termage.c" -o "$work/termage.o"

cc -std=c17 -Wall -Wextra -Werror \
    -I"$bundle" \
    "$script_dir/c/consumer.c" "$work/termage.o" -lm \
    -o "$work/c-consumer"
"$work/c-consumer"

c++ -std=c++20 -Wall -Wextra -Werror \
    -I"$bundle/cpp/include" -I"$bundle" \
    "$script_dir/cpp/consumer.cpp" "$work/termage.o" -lm \
    -o "$work/cpp-consumer"
"$work/cpp-consumer"

cp -a "$script_dir/cmake" "$work/cmake"
cmake -S "$work/cmake" -B "$work/cmake-build"
cmake --build "$work/cmake-build"
"$work/cmake-build/release-cmake-consumer"

cp "$script_dir/rust/Cargo.toml" "$work/Cargo.toml"
cp -a "$script_dir/rust/src" "$work/src"
export CARGO_TARGET_DIR="$work/cargo-target"
cargo test --manifest-path "$work/Cargo.toml"
cargo build --manifest-path "$work/Cargo.toml"
