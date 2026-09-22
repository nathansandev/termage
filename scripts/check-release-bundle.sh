#!/usr/bin/env bash
set -euo pipefail

script_dir="$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$script_dir/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

cd "$repo_root"

fail() {
    printf '%s\n' "$1" >&2
    exit 1
}

macro_value() {
    local name="$1"
    local file="$2"
    if [[ "$name" == "TERMAGE_VERSION_STRING" ]]; then
        sed -n "s/^#define[[:space:]]\+$name[[:space:]]\+\"\([^\"]*\)\".*/\1/p" "$file" \
            | sed -n '1p'
    else
        sed -n "s/^#define[[:space:]]\+$name[[:space:]]\+\([^[:space:]]*\).*/\1/p" "$file" \
            | sed -n '1p'
    fi
}

rust_constant_value() {
    local name="$1"
    local file="$2"
    if [[ "$name" == "TERMAGE_VERSION_STRING" ]]; then
        sed -n "s/^pub const[[:space:]]\+$name:[[:space:]]*&str[[:space:]]*=[[:space:]]*\"\([^\"]*\)\";.*/\1/p" "$file" \
            | sed -n '1p'
    else
        sed -n "s/^pub const[[:space:]]\+$name:[[:space:]]*u32[[:space:]]*=[[:space:]]*\([^;]*\);.*/\1/p" "$file" \
            | sed -n '1p'
    fi
}

manifest_version() {
    sed -n 's/^version[[:space:]]*=[[:space:]]*"\([^"]*\)".*/\1/p' "$1" | sed -n '1p'
}

require_equal() {
    local label="$1"
    local expected="$2"
    local actual="$3"
    if [[ -z "$expected" ]]; then
        fail "error: missing expected value for $label"
    fi
    if [[ -z "$actual" ]]; then
        fail "error: missing generated value for $label"
    fi
    if [[ "$expected" != "$actual" ]]; then
        fail "error: $label mismatch: expected '$expected', got '$actual'"
    fi
}

version="$(macro_value TERMAGE_VERSION_STRING include/termage.h)"
if [[ -z "$version" ]]; then
    fail "error: TERMAGE_VERSION_STRING is missing from include/termage.h"
fi

bundle_a="$tmp/bundle-a"
bundle_b="$tmp/bundle-b"
reference="$tmp/amalgamation"

if ! python3 tools/make_release_bundle.py --out-dir "$bundle_a"; then
    fail "error: first release bundle generation failed"
fi
if ! python3 tools/make_release_bundle.py --out-dir "$bundle_b"; then
    fail "error: second release bundle generation failed"
fi
if ! diff -r "$bundle_a" "$bundle_b" >/dev/null; then
    fail "error: generated release bundles differ between runs"
fi

if ! python3 tools/amalgamate.py --out-dir "$reference" --version "$version"; then
    fail "error: direct amalgamation generation failed"
fi
if ! cmp "$bundle_a/termage.c" "$reference/termage.c" >/dev/null; then
    fail "error: bundled termage.c differs from direct amalgamation output"
fi
if ! cmp "$bundle_a/termage.h" "$reference/termage.h" >/dev/null; then
    fail "error: bundled termage.h differs from direct amalgamation output"
fi

for macro in \
    TERMAGE_VERSION_MAJOR \
    TERMAGE_VERSION_MINOR \
    TERMAGE_VERSION_PATCH \
    TERMAGE_VERSION_STRING; do
    expected="$(macro_value "$macro" include/termage.h)"
    actual="$(macro_value "$macro" "$bundle_a/termage.h")"
    require_equal "$macro" "$expected" "$actual"
done

sys_source="$bundle_a/rust/sys/src/lib.rs"
for constant in \
    TERMAGE_VERSION_MAJOR \
    TERMAGE_VERSION_MINOR \
    TERMAGE_VERSION_PATCH \
    TERMAGE_VERSION_STRING; do
    expected="$(macro_value "$constant" include/termage.h)"
    actual="$(rust_constant_value "$constant" "$sys_source")"
    require_equal "$constant in vendored Rust FFI" "$expected" "$actual"
done

for manifest in "$bundle_a/rust/Cargo.toml" "$bundle_a/rust/sys/Cargo.toml"; do
    actual="$(manifest_version "$manifest")"
    require_equal "version in $manifest" "$version" "$actual"
done

if ! diff -r bindings/cpp/include/termage "$bundle_a/cpp/include/termage" >/dev/null; then
    fail "error: bundled C++ wrapper headers differ from bindings/cpp"
fi
if ! diff -r bindings/rust/termage/src "$bundle_a/rust/src" >/dev/null; then
    fail "error: bundled safe Rust sources differ from bindings/rust/termage/src"
fi
if ! cmp bindings/rust/termage-sys/src/lib.rs "$bundle_a/rust/sys/src/lib.rs" >/dev/null; then
    fail "error: bundled raw Rust FFI differs from bindings/rust/termage-sys/src/lib.rs"
fi

if ! grep -qx 'publish = false' "$bundle_a/rust/Cargo.toml"; then
    fail "error: bundled safe Rust manifest is not publish = false"
fi
if ! grep -qx 'publish = false' "$bundle_a/rust/sys/Cargo.toml"; then
    fail "error: bundled sys Rust manifest is not publish = false"
fi
if ! grep -qx 'termage-sys = { path = "sys" }' "$bundle_a/rust/Cargo.toml"; then
    fail "error: bundled safe Rust manifest does not use child sys path"
fi
if grep -nE 'path[[:space:]]*=[[:space:]]*"\.\.' "$bundle_a/rust/Cargo.toml" "$bundle_a/rust/sys/Cargo.toml" >/dev/null; then
    fail "error: vendored Cargo.toml contains a parent dependency path"
fi

printf '%s\n' "release bundle checks passed"
