# Play video and animations

This guide uses the Termage v0.3.1 API. Start with
[embedding Termage](embedding.md) for terminal detection, placement and cleanup.

## Choose a playback path

| Input | API | Clock owner |
| --- | --- | --- |
| Decoded video or live RGBA frames | `termage_surface_present` / Go `Surface.PresentRGBA` | Your player |
| Generated finite frames | `termage_animation_feed_frame` then `play` / `tick` | Termage or the terminal |
| Animated GIF or WebP bytes | `termage_animation_load_gif` / `termage_animation_load_webp` | Termage or the terminal |
| Bounded stream of frames | `termage_animation_push_frame_copy` or a frame source | Termage or your player |

Termage renders pixels to the terminal. Your application supplies a video
decoder and handles audio, seeking and synchronization when needed.

## Play a video in a surface

The [Go video example](examples/video/main.go) creates one surface,
reads packed RGBA frames from FFmpeg,
waits on a monotonic playback clock and presents each frame. It closes the
surface before the context. The example uses a fixed 15 fps output and does
not play audio.

Install Go 1.22 or later, a C compiler and FFmpeg. From the repository root,
build the example in a temporary Go module using the published binding.

```sh
example_dir="$(mktemp -d)"
cp docs/examples/video/main.go "$example_dir/"
cd "$example_dir"
go mod init example.com/video
go get github.com/davidson-nathan/termage/bindings/go
go build -o video .
./video /path/to/video.mp4
```

Run in an interactive terminal. Press Ctrl+C to stop. The example reserves
40 columns by 12 rows at the top left. Adjust the surface options to fit your
layout.

### Integrate an existing decoder

For C, create the surface once on a detected context, then submit each frame
when the player clock says it is due.

```c
termage_origin origin = {.col = 4, .row = 2, .preserve_cursor = 1};
termage_placement box = {.cols = 40, .rows = 12, .preserve_aspect = 1};
termage_surface *video = NULL;
termage_status st = termage_surface_create(ctx, &origin, &box, &video);
```

With a successfully created surface, the following helper submits one frame.

```c
termage_status present_rgba(termage_surface *video, const uint8_t *rgba,
                            uint32_t width, uint32_t height, ptrdiff_t stride)
{
    termage_frame_view frame = TERMAGE_FRAME_VIEW_INIT;
    frame.planes[0] = rgba;
    frame.strides[0] = stride;
    frame.width = width;
    frame.height = height;
    frame.plane_count = 1;
    frame.format = TERMAGE_PIXFMT_RGBA32;
    return termage_surface_present(video, &frame);
}
```

The call is synchronous. Reuse the pixel buffer after it returns. RGB24 and
BGRA32 are also supported. Check every status and call
`termage_surface_destroy` before destroying the context. Use
`termage_surface_configure` when the rectangle changes and
`termage_surface_clear` to hide it.

For audio synchronization, compare decoded presentation timestamps with your
audio clock, wait for early frames and discard late frames according to your
player's policy. Serialize surface calls and terminal writes. Keep host text
out of the reserved rectangle or use supported layering and occlusion
capabilities. See [surface integration](embedding.md#embedded-images-video-and-animations).

## Generate an animation

The [C animation example](examples/animate.c) generates a moving stripe,
copies each frame into an animation and plays it for three seconds.

From the repository root, build and run it in an interactive terminal.

```sh
make lib
cc -std=c17 -Iinclude docs/examples/animate.c build/libtermage.a -lm -o animate
./animate
```

The example creates a context, detects the terminal and sets an origin before
feeding frames. All frames must have the same dimensions.
`termage_animation_feed_frame` copies RGBA pixels, so the generator can reuse
its buffer. A zero frame delay becomes 100 ms. Set the loop count to zero for
infinite playback.

### Schedule playback in an event loop

1. Call `termage_animation_play` with the current monotonic time in milliseconds.
2. If the returned deadline is nonzero, schedule `termage_animation_tick` for
   that time using the same clock. Flush the context after emitting output.
3. Repeat with the new deadline. Zero means the terminal is driving playback
   or host-driven playback has finished.
4. Call `termage_animation_stop`, destroy the animation and then destroy the
   context.

With verified Kitty animation support, finite animations can be paced by the
terminal. Large preloads may fall back to host pacing. Other renderers use
host pacing. Late ticks may skip frames.

## Play an existing GIF or WebP

Load the file bytes in your application, then pass them to
`termage_animation_load_gif` or `termage_animation_load_webp`. The loader
copies what it needs. Use the same play/tick loop as above.

For a Go surface, load and play a finite animation with the following helper.
The caller owns the context and surface.

```go
func playGIF(ctx context.Context, renderer *termage.Context,
    surface *termage.Surface, data []byte) error {
    anim, err := renderer.LoadGIFAnimation(data)
    if err != nil {
        return err
    }
    defer anim.Close()
    return surface.Play(ctx, anim, termage.PlaybackOptions{Loops: 1, DropLate: true})
}
```

Here `termage` is `github.com/davidson-nathan/termage/bindings/go` and
`context` is the standard Go package. Surface playback blocks until completion,
cancellation or error. The last frame remains visible. In Go playback options,
`Loops: 0` plays once and `Loops: -1` repeats until canceled.

## Stream frames through an animation

Use `termage_animation_push_frame_copy` when Termage should schedule a bounded
stream. Initialize each view with `TERMAGE_FRAME_VIEW_INIT` and provide
presentation timestamps and durations in nanoseconds. Use
`TERMAGE_FRAME_PTS_UNKNOWN` to continue from the previous timestamp.
Configure queue depth, working-set limit and drop policy with
`TERMAGE_ANIMATION_OPTIONS_INIT` and `termage_animation_set_options` before
pushing frames.

The default queue depth is 3. `TERMAGE_ANIMATION_DROP_OLDEST` favors fresh
frames. `TERMAGE_ANIMATION_BACKPRESSURE` returns
`TERMAGE_STATUS_WOULD_BLOCK` when full so the producer can retry.
`TERMAGE_ANIMATION_DROP_UNTIL_DUE` only discards frames already due.
`termage_animation_push_frame_ref` transfers ownership through a release
callback, including on rejection. Use it only when the producer can honor that
lifetime.

Call `termage_animation_end_stream` when the producer finishes. A live stream
with no available frame can return `TERMAGE_STATUS_WOULD_BLOCK` from play or
tick. Retry at the returned deadline. For a nonblocking source, install
`termage_animation_set_source` with a `next_frame` callback that returns
`TERMAGE_FRAME_SOURCE_NOT_READY` while waiting. See the
[animation API reference](api.md#animation) for callback ownership and options.
