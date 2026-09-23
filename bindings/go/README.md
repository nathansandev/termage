# termage Go binding

This package is a Unix-only cgo binding over the public C ABI. The exact
import is:

```go
import "github.com/nathansandev/termage/bindings/go"
```

The default link mode is vendored. The module contains the generated native
implementation in `internal/native/termage.c` and `internal/native/termage.h`,
so cgo compiles it as part of a normal Go build. No system `libtermage`,
pkg-config, or `LD_LIBRARY_PATH` is needed.

CGO and a working C compiler are required. The package uses Unix build
constraints and does not support Windows or a pure-Go build.

## Build

```sh
env PKG_CONFIG=/bin/false -u PKG_CONFIG_PATH -u LD_LIBRARY_PATH go test ./...
```

The system-library mode is an explicit opt-in. It uses the installed C library
through pkg-config:

```sh
go test -tags termage_system ./...
```

Applications must close `Animation` before `Context`. `PushFrameRef` keeps the
pixel slice pinned until the C layer releases the frame, then invokes the
release callback exactly once. Rejected pushes release ownership synchronously
when the C layer has taken ownership; wrapper validation failures do not take
ownership or invoke the callback.

Refresh the committed amalgamation from the repository root with:

```sh
make go-amalgamation-sync
```

The Go module is an in-tree and local-replacement dependency. It is not
published through a module proxy.
