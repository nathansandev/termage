# termage Go binding

This package is a Unix-only cgo binding over the public C ABI. The exact import
is:

```go
import "github.com/nathansandev/termage/bindings/go"
```

The default link mode is vendored. The module contains the generated native
implementation in `internal/native/termage.c` and `internal/native/termage.h`,
so cgo compiles it as part of a normal Go build. No system `libtermage`,
pkg-config, or `LD_LIBRARY_PATH` is needed.

CGO and a working C compiler are required. The package uses Unix build
constraints and does not support Windows or a pure-Go build.

## Add from GitHub

Run this from your application's Go module:

```sh
go get github.com/nathansandev/termage/bindings/go@latest
```

For a specific revision, replace `latest` with a version or commit SHA. If
access requires authentication, configure Git credentials and set
`GOPRIVATE=github.com/nathansandev/termage` for the fetch. For a local
`replace` example, see the [Go quickstart](../../docs/bindings.md#go).

## Build

```sh
sh ../../scripts/version.sh generate go-module version_generated.go
sh ../../scripts/version.sh generate c-header internal/native/termage_version_generated.h
env -u PKG_CONFIG_PATH -u LD_LIBRARY_PATH PKG_CONFIG=/bin/false \
  go test -tags termage_version_generated ./...
```

The generated Go adapter is ignored by Git. The commands above pass the
resolved checkout version to the bundled C build. For normal vendored
dependency builds, `Version()` uses the Go module version from build metadata
when the C library reports its development fallback. Local builds without
module version metadata report `0.0.0-dev`.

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
