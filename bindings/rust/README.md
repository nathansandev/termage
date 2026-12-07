# termage Rust bindings

The workspace contains `termage-sys` (raw ABI declarations) and `termage` (safe,
ownership-aware wrappers). The default `static` feature compiles the Unix C
sources and pinned vendored codecs, so a system `libtermage` is not required.

## Install from a checkout

```sh
cargo add --path bindings/rust/termage
cargo run -p termage --example showpng -- samples/data/chicky_512.png
```

For a manually vendored consumer, copy the generated bundle to
`thirdparty/termage/` and use the exact parent-free path dependency:

```toml
[dependencies]
termage = { path = "thirdparty/termage/rust" }
```

The bundled Rust crates use a child path for `termage-sys`, set
`publish = false`, and compile the bundled C source with the `cc` crate. A C
compiler is required. Rust consumption is local only, with no system install or
pkg-config workflow, and the crates are not published to crates.io or another
registry.

Animation values borrow their creating `Context` in the safe API, which makes
the required destroy-before-context ordering explicit. The raw crate mirrors
every function in `include/termage.h` for advanced FFI use.
