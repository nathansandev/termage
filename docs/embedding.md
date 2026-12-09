# Embed Termage in a terminal application

Start by [drawing a still image](#draw-a-still-image). Your application owns
terminal I/O, the event loop, and terminal state. Use
[blocking detection](#quick-path-blocking-detect) for a simple program or the
[probe-feed API](#probe-feed-pattern-host-event-loop) when an event loop already
reads terminal input. See the [animation host loop](#animation-host-loop) for
scheduling frames.

## Draw a still image

The [`showpng` sample](../samples/c/showpng.c) demonstrates the steps for
loading and displaying a still image. From the repository root:

```sh
make lib c-sample-build
./build/showpng_c samples/data/chicky_512.png 40
```

The width is in terminal columns. Omit the optional row argument to let Termage
compute the height. In a terminal without a graphics protocol, use a
[text-cell renderer](renderers.md#display-images-without-a-graphics-protocol).

1. Create a context with stdout as the output sink and detect the terminal. The
   sample forces Halfblock if the resolved protocol is `NONE`, or if
   `TERMAGE_PROTOCOL` is unset and detection fails or stdout is redirected.
1. Load the file with `termage_image_load_file`. The sample's `--format` option
   pins the decoder. For QOI, it validates the `qoif` signature and uses the
   automatic loader. See [Image formats and limits](image-formats.md).
1. Set the placement, call `termage_draw`, then call `termage_flush` to write
   the buffered image output. The sample sends diagnostics to stderr.
1. Destroy the image when finished. An embedded application should also destroy
   its context during cleanup. The one-shot sample lets the process reclaim its
   context on success so the Kitty image remains visible after exit. Context
   teardown would delete the Kitty image IDs it registered.

The [API reference](api.md) documents ownership, drawing, and flushing.

## Host responsibilities

1. **You own I/O.** Supply one output sink, `write_fd` or `write_fn`. When using
   `write_fn`, set `write_fd` to a negative value. Call `termage_flush` when you
   need bytes on the wire.
1. **One context per thread.** Contexts are not thread-safe.
1. **Detect once, re-probe on resize.** Cache stays on the context; `SIGWINCH` →
   update metrics (re-run detect or probe).
1. **Restore the terminal.** If you enter raw mode yourself, restore on every
   exit path. `termage_detect` saves/restores termios around its own probe; the
   feed API does not change termios.
1. **Own handles explicitly.** Contexts do not own images or animations. An
   image may be destroyed before or after its context; animations remain bound
   to their context and should be destroyed before it. Kitty context teardown
   deletes only IDs registered by that context.

## Choose a detection path

- Call `termage_detect` once, right after `termage_context_create`. The resolved
  protocol and cell metrics are stored on the context and reused by every draw;
  read them back with `termage_context_get_protocol`.
- The library reads the `TERMAGE_PROTOCOL` env var
  (`kitty|iterm2|sixel|halfblock|blockfit|dot-cell|auto`) during detection. Here
  `kitty` is the short selector for the Kitty graphics protocol. A named
  protocol skips capability selection and is forced; `auto` runs normal
  detection. It is the only value that delegates to detection.
- Active probing is gated on the `tty_fd` argument (not on whether stdout is a
  tty). A non-tty `tty_fd` skips probes only; the env scan still runs and can
  resolve the Kitty graphics protocol, iTerm2, or SIXEL from the environment
  into a pipe. Hosts that want deterministic piped output typically force
  halfblock themselves when stdout is not a tty (see `samples/*/showpng`).
- If nothing conclusive is found, resolution falls back to BlockFit. Dot-cell is
  available as an explicit selection, but is not an automatic fallback. GNU
  Screen sessions identified by `STY` select halfblock. See
  [terminals.md](terminals.md) for terminal behavior and
  [renderers.md](renderers.md) for cell-renderer configuration and font
  considerations.

## Quick path (blocking detect)

```c
#include "termage.h"
#include <unistd.h>

int show_file(const char *path)
{
    termage_config cfg = {0};
    termage_context *ctx = NULL;
    termage_image *img = NULL;
    termage_status st;

    cfg.write_fd = STDOUT_FILENO;
    st = termage_context_create(&ctx, &cfg);
    if (st != TERMAGE_STATUS_OK)
        return 1;

    st = termage_detect(ctx, STDOUT_FILENO);
    if (st != TERMAGE_STATUS_OK) {
        termage_context_destroy(ctx);
        return 1;
    }

    st = termage_image_load_file(ctx, path, &img);
    if (st != TERMAGE_STATUS_OK) {
        termage_context_destroy(ctx);
        return 1;
    }

    st = termage_draw(ctx, img, NULL);
    (void)termage_flush(ctx);

    termage_image_destroy(img);
    termage_context_destroy(ctx);
    return st == TERMAGE_STATUS_OK ? 0 : 1;
}
```

## Probe-feed pattern (host event loop)

Use when the host already reads the tty (editors, multiplexers, async apps).
termage only emits queries and parses responses you forward.

### Worked epoll sketch (Linux)

```c
/* snippet: embedding-epoll */
#include "termage.h"

#include <sys/epoll.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>

/* Illustrative only: error handling elided. */
static int write_stdout(void *user, const void *data, size_t size)
{
    (void)user;
    const uint8_t *p = data;
    size_t off = 0;
    while (off < size) {
        ssize_t n = write(STDOUT_FILENO, p + off, size - off);
        if (n < 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

int probe_with_epoll(int tty_fd)
{
    termage_config cfg;
    termage_context *ctx = NULL;
    termage_protocol proto = TERMAGE_PROTOCOL_NONE;
    struct epoll_event ev, got;
    int ep = -1;
    uint8_t buf[512];

    memset(&cfg, 0, sizeof cfg);
    cfg.write_fn = write_stdout;
    if (termage_context_create(&ctx, &cfg) != TERMAGE_STATUS_OK)
        return -1;

    ep = epoll_create1(0);
    if (ep < 0)
        goto fail;
    memset(&ev, 0, sizeof ev);
    ev.events = EPOLLIN;
    ev.data.fd = tty_fd;
    if (epoll_ctl(ep, EPOLL_CTL_ADD, tty_fd, &ev) < 0)
        goto fail;

    if (termage_probe_begin(ctx) != TERMAGE_STATUS_OK)
        goto fail;
    (void)termage_flush(ctx);

    for (;;) {
        int n = epoll_wait(ep, &got, 1, /*timeout_ms*/ 200);
        if (n == 0) {
            /* deadline: finalize with whatever was seen */
            break;
        }
        if (n < 0)
            goto fail;
        {
            ssize_t r = read(tty_fd, buf, sizeof buf);
            if (r > 0)
                (void)termage_probe_feed(ctx, buf, (size_t)r);
            else
                break;
        }
        /* Keep forwarding until the host deadline or its own completion
         * policy. Do not stop merely because one capability reply arrived:
         * this read may also contain user keystrokes. */
    }

    (void)termage_probe_end(ctx, &proto);
    for (;;) {
        size_t count = 0;
        if (termage_probe_read_passthrough(ctx, buf, sizeof buf, &count) !=
                TERMAGE_STATUS_OK || count == 0)
            break;
        /* Dispatch buf[0..count) to the host's normal input decoder. */
    }
    close(ep);
    termage_context_destroy(ctx);
    return (int)proto;

fail:
    if (ep >= 0)
        close(ep);
    termage_context_destroy(ctx);
    return -1;
}
```

### Worked Rust-async sketch

```rust
// snippet: embedding-rust-async
// Uses the safe `termage` crate over termage-sys.
// Async shape is fine without a runtime; swap Read for your event-loop wait.
use std::io::{Read, Write};
use std::time::{Duration, Instant};

use termage::{Config, Context, Protocol, Result};

pub async fn probe_async<R, W>(mut reader: R, mut writer: W) -> Result<Protocol>
where
    R: Read,
    W: Write + 'static,
{
    let cfg = Config::new().write_fn(move |data| writer.write_all(data).map_err(|_| ()));
    let mut ctx = Context::new(cfg)?;
    ctx.probe_begin()?;
    ctx.flush()?;

    let mut buf = [0u8; 512];
    let deadline = Instant::now() + Duration::from_millis(200);
    while Instant::now() < deadline {
        match reader.read(&mut buf) {
            Ok(0) => break,
            Ok(n) => ctx.probe_feed(&buf[..n])?,
            Err(e) if e.kind() == std::io::ErrorKind::Interrupted => continue,
            Err(e) if e.kind() == std::io::ErrorKind::WouldBlock => {
                std::thread::yield_now();
                continue;
            }
            Err(_) => break,
        }
    }

    let protocol = ctx.probe_end()?;
    // Drain non-capability bytes into the host input decoder.
    loop {
        match ctx.probe_read_passthrough(&mut buf)? {
            0 => break,
            _n => { /* dispatch buf[0.._n) */ }
        }
    }
    Ok(protocol)
}
```

The **pattern** (begin → feed until deadline → end, then passthrough) is the
contract; names match the safe `termage` crate (`Config::write_fn`,
`Context::new`, `probe_*`).

## Manage raw mode

| Actor | What it touches |
| --- | --- |
| `termage_detect` | Temporarily sets the tty raw/non-canonical for probing; always restores on return (including error paths) |
| `termage_probe_*` | Does **not** change termios; host must already be able to read responses |
| Draw / animation | Emits bytes only; no termios |

Host checklist when you own raw mode:

1. Save termios before entering raw.
1. Install `atexit` / signal-safe restore where practical (best-effort for
   `SIGTERM`; unavoidable for `SIGKILL`).
1. On `SIGWINCH`, refresh cell metrics.
1. Leave alternate screen / mouse / paste modes as you found them — termage does
   not enable mouse tracking.

When using the feed API, always perform the passthrough hand-off after
`termage_probe_end`. It preserves keystrokes that arrived in the same read as a
capability reply, malformed terminal replies, and a final incomplete escape
sequence (including a lone `ESC`).

## Restore-on-exit checklist

- [ ] `termage_animation_stop` on any playing animation
- [ ] `termage_clear_screen` or region clear if you painted over the UI
- [ ] `termage_flush`
- [ ] destroy animations, images, context
- [ ] restore termios if the host changed it
- [ ] leave the cursor visible if you hid it

## Handle signals

| Signal | Action |
| --- | --- |
| `SIGWINCH` | Re-query metrics (`termage_detect` or ioctl + manual metrics if you skip probes) |
| `SIGINT` / `SIGTERM` | Run the restore checklist; avoid calling non-async-signal-safe APIs from the handler itself — set a flag |

## tmux nesting

termage detects outer tmux and wraps graphics sequences with passthrough DCS
when needed. Host still must ensure the tmux server allows passthrough
(`allow-passthrough on`). Half-block always works as plain text without
passthrough.

## Animation host loop

```c
uint64_t now = host_monotonic_ms();
uint64_t next = 0;
termage_animation_play(anim, &placement, now, &next);
for (;;) {
    host_sleep_until(next);
    now = host_monotonic_ms();
    if (termage_animation_tick(anim, now, &next) != TERMAGE_STATUS_OK)
        break;
    if (next == 0)
        break; /* finished finite loop */
    termage_flush(ctx);
}
```

With the Kitty graphics protocol, `tick` is a no-op only for non-streaming
playback when verified terminal-driven animation is active. Kitty basic and
streaming playback use host pacing through `next_due_ms`; `stop` ends either
mode.
