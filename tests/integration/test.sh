#!/usr/bin/env bash
set -euo pipefail

script_dir="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$script_dir/../.." && pwd)"
work="$(mktemp -d)"
passed=0
failed=0
mkdir -p "$work/logs"
trap 'status=$?; rm -rf "$work"; printf "\nSummary: %d passed, %d failed\n" "$passed" "$failed"' EXIT

run_step() {
    local label="$1"
    local name="$2"
    shift 2
    local log="$work/logs/$name.log"
    local status

    printf '[ RUN  ] %s\n' "$label"
    if "$@" >"$log" 2>&1; then
        passed=$((passed + 1))
        printf '[ PASS ] %s\n' "$label"
    else
        status=$?
        failed=$((failed + 1))
        printf '[ FAIL ] %s (exit %d)\n' "$label" "$status"
        cat "$log"
        return "$status"
    fi
}

compile_c_integration() {
    cc -std=c17 -Wall -Wextra -Werror \
        -I"$bundle" \
        "$script_dir/c/integration.c" "$work/termage.o" -lm \
        -o "$work/c-integration"
    "$work/c-integration"
}

compile_cpp_integration() {
    c++ -std=c++20 -Wall -Wextra -Werror \
        -I"$bundle/cpp/include" -I"$bundle" \
        "$script_dir/cpp/integration.cpp" "$work/termage.o" -lm \
        -o "$work/cpp-integration"
    "$work/cpp-integration"
}

build_cmake_integration() {
    cmake -S "$work/cmake" -B "$work/cmake-build"
    cmake --build "$work/cmake-build"
    "$work/cmake-build/cmake-integration"
}

run_go_tests() {
    (
        cd "$script_dir/go"
        go test ./...
    )
}

build_go_integration() {
    (
        cd "$script_dir/go"
        go build -o "$work/go-integration" .
    )
}

run_rust_tests() {
    cargo test --manifest-path "$work/Cargo.toml"
}

build_rust_integration() {
    cargo build --manifest-path "$work/Cargo.toml"
}

export PKG_CONFIG=/bin/false
unset PKG_CONFIG_PATH LD_LIBRARY_PATH

bundle="$work/thirdparty/termage"
mkdir -p "$work/thirdparty"
if [[ $# -gt 0 ]]; then
    ln -s "$(cd "$1" && pwd)" "$bundle"
    printf 'Using bundle: %s\n' "$(cd "$1" && pwd)"
else
    run_step "Generate bundle" bundle \
        python3 "$repo_root/tools/make_release_bundle.py" --out-dir "$bundle"
fi

run_step "Compile bundled C library" bundle-compile \
    cc -std=c17 -Werror=pragmas -I"$bundle" -c "$bundle/termage.c" -o "$work/termage.o"

run_step "C integration" c-integration compile_c_integration

run_step "C++ integration" cpp-integration compile_cpp_integration

cp -a "$script_dir/cmake" "$work/cmake"
run_step "CMake integration" cmake-integration build_cmake_integration

run_step "Go tests" go-tests run_go_tests
run_step "Go build" go-build build_go_integration

cp "$script_dir/rust/Cargo.toml" "$work/Cargo.toml"
cp -a "$script_dir/rust/src" "$work/src"
export CARGO_TARGET_DIR="$work/cargo-target"
run_step "Rust tests" rust-tests run_rust_tests
run_step "Rust build" rust-build build_rust_integration
