# termage Rust bindings

The workspace contains `termage-sys` (raw ABI declarations) and `termage`
(safe, ownership-aware wrappers). The default `static` feature compiles the
Unix C sources and pinned vendored codecs, so a system `libtermage` is not
required.

## Install from a checkout

```sh
cargo add --path bindings/rust/termage
cargo run -p termage --example showpng -- samples/data/chicky_512.png
```

For a prebuilt system library, disable the default feature and provide the
library search path:

```toml
termage-sys = { version = "0.1", default-features = false }
```

Animation values borrow their creating `Context` in the safe API, which makes
the required destroy-before-context ordering explicit. The raw crate mirrors
every function in `include/termage.h` for advanced FFI use.
