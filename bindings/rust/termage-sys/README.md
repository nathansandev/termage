# termage-sys

Raw FFI bindings to the termage C ABI (`include/termage.h`).

## Build

By default (`static` feature, on) `build.rs` compiles the library sources and
vendored codecs from the repository root via the [`cc`](https://crates.io/crates/cc)
crate. No system libtermage install is required.

The amalgamation under `dist/` is intentionally **not** the compile input here:
it does not embed the vendored JPEG/WebP/miniz sources. The build script mirrors
`CMakeLists.txt` (`TERMAGE_SOURCES` + `TERMAGE_VENDOR_SOURCES`, with
`HAVE_CONFIG_H` on libwebp files).

Disable the default feature to link a prebuilt `libtermage`:

```toml
termage-sys = { path = "...", default-features = false }
```

## Bindings

Bindings are hand-maintained against the frozen ABI in `include/termage.h`
(allowlist equivalent: every `termage_*` symbol). They are the pregenerated
fallback so consumers do not need libclang/bindgen.

The raw surface includes passthrough probing, explicit GIF loading, and all
animation create/load/query/playback functions. The safe `termage` crate adds
ownership and lifetime checks on top of these declarations.
