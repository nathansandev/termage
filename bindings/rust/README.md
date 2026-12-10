# termage Rust bindings

The workspace contains `termage-sys` (raw ABI declarations) and `termage` (safe,
ownership-aware wrappers). The default `static` feature compiles the Unix C
sources and pinned vendored codecs, so a system `libtermage` is not required.

## Add from GitHub

Add this to your application's `Cargo.toml`:

```toml
[dependencies]
termage = { git = "https://github.com/nathansandev/termage.git" }
```

Cargo resolves the default branch and builds the C sources using a C compiler
and a POSIX shell. To refresh an existing lockfile, run
`cargo update -p termage`. To pin a commit, add `rev = "COMMIT_SHA"`.

## Use from a local checkout or bundle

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
compiler is required. Use the Git dependency or a local path to obtain the
crate.

Animation values borrow their creating `Context` in the safe API, which makes
the required destroy-before-context ordering explicit. The raw crate mirrors
every function in `include/termage.h` for advanced FFI use.
