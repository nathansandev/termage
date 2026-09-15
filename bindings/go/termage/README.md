# termage Go binding

This package is a Unix-only cgo binding over the frozen C ABI
(`include/termage.h`). It links the **installed** `libtermage` through
pkg-config — the same model `termage-sys` uses by default. The package
contains no C sources and no generated snapshot.

## Install the library first

```sh
cmake -B build -DCMAKE_INSTALL_PREFIX=/usr/local
cmake --build build -j
cmake --install build
```

Then use the package from a local module:

```go
import "github.com/nathansandev/termage/bindings/go/termage"
```

For uninstalled builds, point `PKG_CONFIG_PATH` at a staging prefix:

```sh
cmake --install build --prefix "$PWD/stage"
PKG_CONFIG_PATH="$PWD/stage/lib/pkgconfig" go test ./...
```

`Context`, `Image`, and `Animation` are caller-owned. Call `Animation.Close`
before `Context.Close`; the binding returns `ErrAnimationLive` instead of
destroying a context that still has a bound animation. The write callback
converts callback panics into a C I/O error rather than unwinding through cgo.