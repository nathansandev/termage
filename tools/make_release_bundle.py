#!/usr/bin/env python3
"""Build a self-contained Termage release bundle."""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path


CPP_HEADERS = tuple(
    sorted(
        Path(path)
        for path in (
            "bindings/cpp/include/termage/abi.hpp",
            "bindings/cpp/include/termage/animation.hpp",
            "bindings/cpp/include/termage/config.hpp",
            "bindings/cpp/include/termage/context.hpp",
            "bindings/cpp/include/termage/image.hpp",
            "bindings/cpp/include/termage/placement.hpp",
            "bindings/cpp/include/termage/result.hpp",
            "bindings/cpp/include/termage/termage.hpp",
            "bindings/cpp/include/termage/types.hpp",
        )
    )
)

RUST_SAFE_SOURCES = tuple(
    sorted(
        Path(path)
        for path in (
            "bindings/rust/termage/src/animation.rs",
            "bindings/rust/termage/src/config.rs",
            "bindings/rust/termage/src/context.rs",
            "bindings/rust/termage/src/error.rs",
            "bindings/rust/termage/src/image.rs",
            "bindings/rust/termage/src/lib.rs",
            "bindings/rust/termage/src/placement.rs",
            "bindings/rust/termage/src/protocol.rs",
        )
    )
)

RUST_SYS_SOURCE = Path("bindings/rust/termage-sys/src/lib.rs")


def repository_root() -> Path:
    return Path(__file__).resolve().parents[1]


def extract_version(include_dir: Path) -> str:
    root = include_dir.parent
    result = subprocess.run(
        ["sh", str(root / "scripts/version.sh"), "full"],
        cwd=root,
        check=True,
        capture_output=True,
        text=True,
    )
    version = result.stdout.strip()
    if not version:
        raise ValueError("Git version derivation returned an empty version")
    return version


def reset_output(out_dir: Path, repo_root: Path) -> None:
    if out_dir == repo_root:
        raise ValueError("output directory must not be the repository root")
    protected_roots = tuple(
        repo_root / name for name in ("src", "include", "bindings", "vendor")
    )
    if any(
        out_dir == protected or protected in out_dir.parents
        for protected in protected_roots
    ):
        raise ValueError("output directory overlaps a repository input")
    if out_dir.is_symlink() or out_dir.is_file():
        out_dir.unlink()
    elif out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)


def copy_file(source: Path, destination: Path) -> None:
    if not source.is_file():
        raise FileNotFoundError(f"missing bundle input: {source}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, destination)


def write_generated(path: Path, content: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(content)


def run_amalgamation(repo_root: Path, out_dir: Path, version: str) -> None:
    subprocess.run(
        [
            sys.executable,
            str(repo_root / "tools/amalgamate.py"),
            "--out-dir",
            str(out_dir),
            "--version",
            version,
        ],
        cwd=repo_root,
        check=True,
    )


def write_cmake(out_dir: Path) -> None:
    write_generated(
        out_dir / "CMakeLists.txt",
        """cmake_minimum_required(VERSION 3.16)
project(termage LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(termage STATIC termage.c)
add_library(termage::termage ALIAS termage)
target_include_directories(termage PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/cpp/include
)

if(UNIX)
    target_link_libraries(termage PUBLIC m)
endif()
""",
    )


def write_rust_manifests(out_dir: Path, version: str) -> None:
    write_generated(
        out_dir / "rust/Cargo.toml",
        f"""[package]
name = "termage"
version = "{version}"
edition = "2021"
license = "Apache-2.0"
publish = false

[dependencies]
termage-sys = {{ path = "sys" }}

[workspace]
members = ["sys"]
""",
    )
    write_generated(
        out_dir / "rust/sys/Cargo.toml",
        f"""[package]
name = "termage-sys"
version = "{version}"
edition = "2021"
license = "Apache-2.0"
publish = false
links = "termage"

[build-dependencies]
cc = "1.2"
""",
    )


def write_rust_build_script(out_dir: Path) -> None:
    write_generated(
        out_dir / "rust/sys/build.rs",
        """use std::env;
use std::path::PathBuf;

fn main() {
    println!("cargo:rustc-cfg=termage_version_generated");
    println!("cargo:rustc-check-cfg=cfg(termage_version_generated)");
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let c_file = manifest_dir.join("../../termage.c");
    let bundle_dir = manifest_dir.join("../..");

    println!("cargo:rerun-if-changed={}", c_file.display());

    cc::Build::new()
        .file(&c_file)
        .include(&bundle_dir)
        .std("c17")
        .compile("termage");

    println!("cargo:rustc-link-lib=m");
}
""",
    )


def write_bundle_readme(out_dir: Path, version: str) -> None:
    write_generated(
        out_dir / "README.md",
        f"""# Termage release bundle

This generated directory contains a self-contained Termage {version} bundle
for C, C++, and Rust consumers. Copy it to `thirdparty/termage` in a project
that needs a local source dependency.

Regenerate it from the Termage repository with:

```sh
python3 tools/make_release_bundle.py --out-dir dist/bundle
```

The bundle contains the deterministic C amalgamation, the header-only C++
wrapper, and Rust crates that compile the amalgamation through `cc`. It has no
system installation or pkg-config dependency.

## C

```sh
cc -std=c17 -Ithirdparty/termage app.c \\
  thirdparty/termage/termage.c -lm
```

## C++

```sh
cc -std=c17 -Ithirdparty/termage -c \\
  thirdparty/termage/termage.c -o termage.o
c++ -std=c++20 -Ithirdparty/termage/cpp/include \\
  -Ithirdparty/termage app.cpp termage.o -lm
```

## CMake

```cmake
add_subdirectory(thirdparty/termage)
target_link_libraries(app PRIVATE termage::termage)
```

## Rust

```toml
[dependencies]
termage = {{ path = "thirdparty/termage/rust" }}
```

The Rust crate requires a C compiler and links the system math library. The
Apache-2.0 license is in `LICENSE`; third-party notices are in
`vendor-licenses/`.

## Provenance

The C amalgamation includes miniz 3.0.2, the JPEG portion of stb_image 2.30
from commit `2c980bb59875b0d32144a71867fbdebb2f77cd20`, and the libwebp v1.4.0
decode and demux sources. Their license notices are copied into
`vendor-licenses/`.
""",
    )


def write_licenses(repo_root: Path, out_dir: Path) -> None:
    copy_file(repo_root / "LICENSE", out_dir / "LICENSE")
    licenses = {
        "vendor/miniz/LICENSE": "vendor-licenses/miniz.LICENSE",
        "vendor/jpeg/LICENSE": "vendor-licenses/stb_image.LICENSE",
        "vendor/webp/LICENSE": "vendor-licenses/libwebp.LICENSE",
    }
    for source, destination in sorted(licenses.items()):
        copy_file(repo_root / source, out_dir / destination)


def write_wrappers(repo_root: Path, out_dir: Path, version: str) -> None:
    for source_rel in CPP_HEADERS:
        copy_file(
            repo_root / source_rel,
            out_dir / "cpp/include/termage" / source_rel.name,
        )
    for source_rel in RUST_SAFE_SOURCES:
        copy_file(repo_root / source_rel, out_dir / "rust/src" / source_rel.name)
    copy_file(repo_root / RUST_SYS_SOURCE, out_dir / "rust/sys/src/lib.rs")
    copy_file(
        repo_root / "bindings/rust/termage-sys/src/version.rs",
        out_dir / "rust/sys/src/version.rs",
    )
    subprocess.run(
        [
            "sh",
            str(repo_root / "scripts/version.sh"),
            "generate",
            "rust-module",
            str(out_dir / "rust/sys/src/version_generated.rs"),
            version,
        ],
        cwd=repo_root,
        check=True,
    )


def generate_bundle(repo_root: Path, out_dir: Path) -> str:
    version = extract_version(repo_root / "include")
    reset_output(out_dir, repo_root)
    run_amalgamation(repo_root, out_dir, version)
    write_wrappers(repo_root, out_dir, version)
    write_licenses(repo_root, out_dir)
    write_cmake(out_dir)
    write_bundle_readme(out_dir, version)
    write_rust_manifests(out_dir, version)
    write_rust_build_script(out_dir)
    return version


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Build a Termage release bundle")
    parser.add_argument(
        "--out-dir",
        default="dist/bundle",
        help="bundle output directory, relative to the repository root",
    )
    args = parser.parse_args(argv)

    repo_root = repository_root()
    out_dir = Path(args.out_dir)
    if not out_dir.is_absolute():
        out_dir = repo_root / out_dir
    out_dir = out_dir.resolve()

    try:
        version = generate_bundle(repo_root, out_dir)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    print(f"generated Termage release bundle {version} at {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
