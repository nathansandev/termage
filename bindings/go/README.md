# Termage for Go

Render images and animations in a Unix terminal with Go 1.22 or newer.
Windows is not supported.

## Install

Enable cgo and install a C compiler. The default build compiles the bundled
C library, so you can use Termage without installing `libtermage` or pkg-config.

Run this command in your application's Go module.

```sh
go get github.com/davidson-nathan/termage/bindings/go
```

Go records the selected version in your application's `go.mod`.

The standalone sample uses the published module. The integration tests have a
separate `tests/integration/go/go.work` that selects the local binding.
Run `make go-sample-build` to refresh the sample to the latest stable release
and build it. This updates the sample's `go.mod` and `go.sum`.

## Display an image

Save this as `main.go` and run `go run main.go` in a directory containing
`picture.png`. This example uses half-block characters and writes to stdout.

```go
package main

import (
    "log"

    "github.com/davidson-nathan/termage/bindings/go"
)

func main() {
    if err := display(); err != nil {
        log.Fatal(err)
    }
}

func display() error {
    ctx, err := termage.NewContext(&termage.Config{
        WriteFD:          1,
        ProtocolOverride: termage.ProtocolHalfblock,
    })
    if err != nil {
        return err
    }
    defer ctx.Close()

    img, err := ctx.LoadFile("picture.png")
    if err != nil {
        return err
    }
    defer img.Close()

    place := termage.Placement{Cols: 40, PreserveAspect: true}
    if err := ctx.Draw(img, &place); err != nil {
        return err
    }
    return ctx.Flush()
}
```

## Animation buffers

Close each `Animation` before its `Context`. `PushFrameRef` keeps the
pixel slice pinned until the C layer releases the frame, then invokes the
release callback exactly once. Rejected pushes release ownership synchronously
when the C layer has taken ownership; wrapper validation failures do not take
ownership or invoke the callback.

## Embedded surfaces

Create the surface once on a detected or protocol-pinned context. Use
zero-based cell coordinates and positive dimensions. Serialize access to the
context, its children and the terminal writer. Close every surface before
its context. The parent returns `ErrAnimationLive` while a child is open.

```go
func openVideo(ctx *termage.Context) (*termage.Surface, error) {
    return ctx.NewSurface(termage.SurfaceOptions{
        Origin: termage.Origin{Col: 4, Row: 2, PreserveCursor: true},
        Placement: termage.Placement{
            Cols: 60, Rows: 16, PreserveAspect: true,
            Layer:   termage.BehindBackground(0),
            Padding: termage.CellPaddingSymmetric(1, 2),
        },
    })
}
```

### Draw images and play video

- Use `video.Draw(img)` for a still image or call
  `video.PresentRGBA(pixels, width, height, stride)` for each decoded frame.
  Both flush synchronously, so you can reuse the pixels on return.
  `Present` also accepts RGB24 and BGRA32.
- For a GIF, WebP, or finite animation built with `FeedFrame`, call
  `video.Play(playCtx, anim, termage.PlaybackOptions{})`. Pass a cancellable
  Go `context.Context` as `playCtx`. Playback blocks until it finishes,
  fails, or is cancelled. The last frame stays visible.
- The default plays once at source speed. Set `Speed: 2` for double speed,
  `MinDelay` for a minimum frame interval, or `Loops: -1, DropLate: true`
  to loop and skip late frames. For event-driven playback, use
  `Animation.Play` and `Tick` on a context anchored with `SetOrigin`.

### Layout and cleanup

- Use `video.Configure(options)` to clear and reposition the surface,
  `video.Clear()` to hide it, and `video.Close()` to release it. Check each
  error. Inspect `video.Stats()` for submission and writer totals.
- Set `Placement.Padding` with `CellPaddingAll(n)` or
  `CellPaddingSymmetric(vertical, horizontal)`. Give each padded axis an
  explicit size larger than its total padding.
- Check `ctx.LayerCapabilities()` before choosing a layer. Change it with
  `video.SetLayer(...)` without clearing the surface.
- Mask menus on cell backends with `video.SetOcclusions(rects...)`. Call
  `video.ClearOcclusions()` and present another frame to remove the mask.
  Kitty accepts non-empty masks only on `BehindBackground`. Other native
  graphics protocols return an error matching `ErrUnsupported`.

If your compositor brackets output itself, leave `PreserveCursor` and
`SynchronizedOutput` off. See [placement and compositor rules](https://github.com/davidson-nathan/termage/blob/main/docs/embedding.md#placement-and-compositor-rules)
for terminal limitations and cleanup behavior.

For a complete viewer, see [samples/go/showpng](https://github.com/davidson-nathan/termage/tree/main/samples/go/showpng).

## Build and test the checkout

From `bindings/go`, generate the version adapters and run the tests.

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

To test against an installed C library instead, use the `termage_system` build
tag. This mode requires pkg-config and the matching library headers.

```sh
go test -tags termage_system ./...
```

### Update the bundled C library

After changing the native sources, refresh the committed amalgamation from
the repository root.

```sh
make go-amalgamation-sync
```
