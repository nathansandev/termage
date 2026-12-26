# Use Termage in TUI applications

Termage draws images into a terminal region while your TUI framework owns
layout, input, and screen state. Supply a rectangle and serialize writes to the
terminal. Your host remains responsible for widgets and terminal modes.

This guide covers C with ncurses, C++ with the header-only wrapper, Go with
Bubble Tea, and Rust with the `termage` crate. The same ownership rules apply
to other TUI libraries.

## Choose an example

- [C with ncurses](#c-with-ncurses)
- [C++ with ncurses](#c-with-ncurses-1)
- [Go with Bubble Tea](#go-with-bubble-tea)
- [Rust with Termage](#rust-with-termage)
- [Troubleshooting](#troubleshooting)

## Integration models

| Model | API | Use when |
| --- | --- | --- |
| Inline draw | `termage_set_origin`, `termage_draw`, `termage_flush` | One image in a known region, redrawn by the host. |
| Surface | `termage_surface_create`, `termage_surface_present` or `termage_surface_draw` | A long-lived preview, video pane, or animation with its own encoder and image IDs. |
| View buffer | `write_fn` into a buffer, then hand the bytes to the framework | The framework can emit raw bytes, or the renderer output is plain text-cell output. |

Use a surface for a long-lived TUI pane. It reserves a non-overlapping
rectangle and repositions itself for every packet, so other UI writes may move
the cursor between frames.

```text
TUI framework --- owns ---> layout, input, redraw, alternate screen
Termage       --- owns ---> scaling, encoding, cursor anchoring
                             inside one reserved rectangle
shared        --- one serialized terminal writer ---
```

## Rules for every host

1. **Supply the sink.** Set `write_fd` or `write_fn`, never both. The library
   never writes to a descriptor it was not given.
2. **Serialize.** A context is not thread-safe. Calls that share a context,
   its surfaces, or its output sink must be serialized. In an event-loop
   framework, keep Termage calls in the update or draw goroutine or thread.
3. **Reserve rectangles.** Surfaces that share a parent must not overlap. Keep
   the framework's own widgets out of the reserved cells.
4. **Share input carefully.** If the framework already reads terminal input,
   use `termage_probe_begin`, `termage_probe_feed`, and `termage_probe_end`
   instead of blocking detection. `termage_probe_read_passthrough` returns
   non-capability bytes, including keystrokes, to the framework's input decoder.
5. **Handle resize.** Cell metrics and protocol results are cached per context.
   After a resize, reconfigure or recreate surfaces and re-run detection or
   probing when the geometry changed.
6. **Clean up in order.** Destroy surfaces, then animations, then images, then
   the context. Restore the framework's terminal state on every exit path.
7. **Do not double-manage cursor state.** Set `preserve_cursor` only when the
   host does not already save and restore the cursor. DEC save slots are
   shared. Enable `synchronized_output` only when the host does not bracket its
   own writes.
8. **Let the host own the alternate screen.** Termage does not enter or leave
   it, track the mouse, or change paste modes.

## Choose a renderer

| Renderer | Composes with line-based views | Notes |
| --- | --- | --- |
| Halfblock | Yes | One glyph and two colors per cell. Safest default for TUI panes. |
| BlockFit | Yes | Highest text-cell fidelity and the most CPU. |
| Dot-cell | Yes | Braille output depends on font coverage. Automatic detection never selects it. |
| Kitty graphics | Partial | Needs a passthrough-aware host and precise cursor ownership. Prefer a surface. |
| iTerm2 | Partial | OSC 1337 payloads may be filtered by a framework's sanitizer. |
| SIXEL | Partial | Cursor-anchored raster output. Avoid drawing it inside the framework's own render pass. |

Text-cell renderers are easier to embed because their output is ordinary characters
and SGR colors. Graphics protocols emit larger binary-like payloads and depend on
the terminal, so reserve them for hosts that pass raw output through.

## C with ncurses

ncurses owns the screen. Draw the image after `refresh`, and do not call
`refresh` over the image afterwards. The Termage writer writes directly to the
terminal descriptor, not through ncurses.

```c
#define _POSIX_C_SOURCE 200809L

#include <ncurses.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <termage.h>
#include <unistd.h>

static int write_all(void *user_data, const void *data, size_t size)
{
    int fd = *(int *)user_data;
    const uint8_t *bytes = data;

    while (size > 0U)
    {
        ssize_t written = write(fd, bytes, size);
        if (written < 0)
            return -1;
        bytes += written;
        size -= (size_t)written;
    }
    return 0;
}

static void fill_gradient(uint8_t *rgba, uint32_t width, uint32_t height)
{
    for (uint32_t y = 0U; y < height; ++y)
    {
        for (uint32_t x = 0U; x < width; ++x)
        {
            uint8_t *pixel = rgba + ((size_t)y * width + x) * 4U;
            pixel[0] = (uint8_t)(x * 255U / (width - 1U));
            pixel[1] = (uint8_t)(y * 255U / (height - 1U));
            pixel[2] = 128U;
            pixel[3] = 255U;
        }
    }
}

int main(void)
{
    enum
    {
        IMAGE_WIDTH = 64,
        IMAGE_HEIGHT = 32
    };
    uint8_t rgba[IMAGE_WIDTH * IMAGE_HEIGHT * 4];
    int tty = STDOUT_FILENO;
    termage_config config = {0};
    termage_context *context = NULL;
    termage_image *image = NULL;
    termage_surface *surface = NULL;
    termage_status status;
    int ch;

    fill_gradient(rgba, IMAGE_WIDTH, IMAGE_HEIGHT);

    config.write_fd = -1;
    config.write_fn = write_all;
    config.write_user_data = &tty;
    config.protocol_override = TERMAGE_PROTOCOL_HALFBLOCK;

    status = termage_context_create(&context, &config);
    if (status == TERMAGE_STATUS_OK)
        status = termage_image_create_rgba(context, rgba, IMAGE_WIDTH, IMAGE_HEIGHT,
                                           IMAGE_WIDTH * 4U, &image);
    if (status != TERMAGE_STATUS_OK)
        return 1;

    initscr();
    cbreak();
    noecho();
    curs_set(0);
    keypad(stdscr, TRUE);

    int rows = 0;
    int cols = 0;
    getmaxyx(stdscr, rows, cols);

    termage_origin origin = {.col = 2U, .row = 2U, .preserve_cursor = 1};
    termage_placement placement = {
        .cols = (uint32_t)(cols > 8 ? cols - 4 : 1),
        .rows = (uint32_t)(rows > 8 ? rows - 4 : 1),
        .preserve_aspect = 1,
        .halign = 0,
        .valign = 0,
        .padding = {.top = 1U, .right = 1U, .bottom = 1U, .left = 1U},
    };

    if (termage_surface_create(context, &origin, &placement, &surface) != TERMAGE_STATUS_OK)
    {
        endwin();
        termage_image_destroy(image);
        termage_context_destroy(context);
        return 1;
    }

    mvprintw(0, 2, "Termage + ncurses: press q to quit");
    refresh();
    termage_surface_draw(surface, image);

    while ((ch = getch()) != 'q')
        ;

    termage_surface_destroy(surface);
    termage_image_destroy(image);
    termage_context_destroy(context);
    endwin();
    return 0;
}
```

Build against an installed library:

```sh
cc -std=c17 tui.c $(pkg-config --cflags --libs termage) -lncurses -o tui
```

Expected on screen: a title line and a gradient image inside a padded rectangle.
Pressing `q` restores the ncurses screen.

On `KEY_RESIZE`, read the new dimensions and call `termage_surface_configure`
with the new origin and placement. Destroy and recreate the surface if the
renderer's input dimensions changed.

## C++ with ncurses

The C++ wrapper is header-only. `Context` tracks its surfaces and animations,
and destroys them before its own handle. Keep the `Surface` with the component
that owns the rectangle.

```cpp
#include <ncurses.h>
#include <termage/termage.hpp>
#include <unistd.h>

#include <cstdint>
#include <utility>

static int WriteAll(void *userData, const void *data, size_t size)
{
    const int fd = *static_cast<int *>(userData);
    const auto *bytes = static_cast<const uint8_t *>(data);
    while (size > 0U)
    {
        const ssize_t written = write(fd, bytes, size);
        if (written < 0)
            return -1;
        bytes += written;
        size -= static_cast<size_t>(written);
    }
    return 0;
}

static void FillGradient(uint8_t *rgba, uint32_t width, uint32_t height)
{
    for (uint32_t y = 0; y < height; ++y)
    {
        for (uint32_t x = 0; x < width; ++x)
        {
            uint8_t *pixel = rgba + (static_cast<size_t>(y) * width + x) * 4U;
            pixel[0] = static_cast<uint8_t>(x * 255U / (width - 1U));
            pixel[1] = static_cast<uint8_t>(y * 255U / (height - 1U));
            pixel[2] = 128U;
            pixel[3] = 255U;
        }
    }
}

int main()
{
    constexpr uint32_t kWidth = 64;
    constexpr uint32_t kHeight = 32;
    uint8_t rgba[kWidth * kHeight * 4];
    int tty = STDOUT_FILENO;

    FillGradient(rgba, kWidth, kHeight);

    termage::Config config;
    config.WriteFn(WriteAll, &tty).ProtocolOverride(termage::Protocol::Halfblock);

    auto created = termage::Context::Create(config);
    if (!created.Ok())
        return 1;
    termage::Context context = std::move(created).Value();

    auto imageResult = context.CreateRgba(rgba, kWidth, kHeight, kWidth * 4U);
    if (!imageResult.Ok())
        return 1;
    termage::Image image = std::move(imageResult).Value();

    initscr();
    cbreak();
    noecho();
    curs_set(0);
    keypad(stdscr, TRUE);

    const int rows = getmaxy(stdscr);
    const int cols = getmaxx(stdscr);

    termage::SurfaceOptions options;
    options.origin.col = 2;
    options.origin.row = 2;
    options.origin.preserveCursor = true;
    options.placement.Cols(static_cast<uint32_t>(cols > 8 ? cols - 4 : 1))
        .Rows(static_cast<uint32_t>(rows > 8 ? rows - 4 : 1))
        .PreserveAspect(true)
        .Padding(termage::CellPadding{.top = 1U, .right = 1U, .bottom = 1U, .left = 1U});

    auto surfaceResult = context.CreateSurface(options);
    if (!surfaceResult.Ok())
    {
        endwin();
        return 1;
    }
    int exitStatus = 0;
    {
        termage::Surface surface = std::move(surfaceResult).Value();
        mvprintw(0, 2, "Termage + ncurses (C++ wrapper): press q to quit");
        refresh();
        if (surface.Draw(image) != termage::Status::Ok)
            exitStatus = 1;
        else
            while (getch() != 'q')
                ;
    }
    endwin();
    return exitStatus;
}
```

Build:

```sh
c++ -std=c++20 tui.cpp $(pkg-config --cflags --libs termage) -lncurses -o tui
```

Expected on screen: the same layout as the C example, with the wrapper managing
handle cleanup.

## Go with Bubble Tea

Bubble Tea owns the renderer and the input loop. Use `tea.Raw` for bytes the
renderer must not measure or wrap, and keep the reserved rows out of `View`.
The example captures Termage output in a buffer, then emits it as one raw
command on the first `WindowSizeMsg` and on every resize.

Create a Go module and fetch the dependencies.

```sh
go mod init example.com/tui
go get charm.land/bubbletea/v2@v2.0.9
go get github.com/davidson-nathan/termage/bindings/go
```

```go
package main

import (
	"bytes"
	"fmt"
	"os"

	tea "charm.land/bubbletea/v2"
	termage "github.com/davidson-nathan/termage/bindings/go"
)

type model struct {
	ctx     *termage.Context
	surface *termage.Surface
	image   *termage.Image
	output  bytes.Buffer
	width   int
	height  int
	status  string
}

func gradient(width, height uint32) []byte {
	pixels := make([]byte, width*height*4)
	for y := uint32(0); y < height; y++ {
		for x := uint32(0); x < width; x++ {
			offset := (y*width + x) * 4
			pixels[offset] = byte(x * 255 / (width - 1))
			pixels[offset+1] = byte(y * 255 / (height - 1))
			pixels[offset+2] = 128
			pixels[offset+3] = 255
		}
	}
	return pixels
}

func newModel() (*model, error) {
	m := &model{}
	ctx, err := termage.NewContext(&termage.Config{
		ProtocolOverride: termage.ProtocolHalfblock,
		WriteFunc: func(p []byte) error {
			m.output.Write(p)
			return nil
		},
	})
	if err != nil {
		return nil, err
	}
	m.ctx = ctx
	m.image, err = ctx.CreateRGBA(gradient(64, 32), 64, 32, 64*4)
	if err != nil {
		ctx.Close()
		return nil, err
	}
	return m, nil
}

// draw reserves a rectangle below the Bubble Tea header and renders one frame.
func (m *model) draw() (tea.Cmd, error) {
	if m.width < 6 || m.height < 8 {
		return nil, fmt.Errorf("terminal too small: %dx%d", m.width, m.height)
	}
	if m.surface != nil {
		if err := m.surface.Close(); err != nil {
			return nil, err
		}
	}
	surface, err := m.ctx.NewSurface(termage.SurfaceOptions{
		Origin: termage.Origin{Col: 1, Row: 3, PreserveCursor: true},
		Placement: termage.Placement{
			Cols:           uint32(m.width - 2),
			Rows:           uint32(m.height - 5),
			PreserveAspect: true,
			Padding:        termage.CellPaddingAll(1),
		},
	})
	if err != nil {
		return nil, err
	}
	m.surface = surface
	if err := surface.Draw(m.image); err != nil {
		return nil, err
	}
	payload := m.output.String()
	m.output.Reset()
	return tea.Raw(payload), nil
}

func (m *model) Init() tea.Cmd { return nil }

func (m *model) Update(msg tea.Msg) (tea.Model, tea.Cmd) {
	switch msg := msg.(type) {
	case tea.WindowSizeMsg:
		m.width, m.height = msg.Width, msg.Height
		cmd, err := m.draw()
		if err != nil {
			m.status = err.Error()
			return m, nil
		}
		return m, cmd
	case tea.KeyPressMsg:
		switch msg.String() {
		case "q", "ctrl+c":
			return m, tea.Quit
		}
	}
	return m, nil
}

func (m *model) View() tea.View {
	return tea.NewView(fmt.Sprintf("Termage + Bubble Tea: press q to quit\n%s", m.status))
}

func (m *model) close() {
	if m.surface != nil {
		_ = m.surface.Close()
	}
	if m.image != nil {
		_ = m.image.Close()
	}
	if m.ctx != nil {
		_ = m.ctx.Close()
	}
}

func run() error {
	m, err := newModel()
	if err != nil {
		return err
	}
	defer m.close()
	_, err = tea.NewProgram(m).Run()
	return err
}

func main() {
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}
```

Run with `go run .`. Expected on screen: a one-line Bubble Tea header and the
gradient below it. `q` or `Ctrl+C` exits and closes the surface before the
context.

Notes:

- `tea.Raw` is unmanaged output. The Bubble Tea renderer does not know those
  rows are occupied, so keep `View` short and do not place widgets over them.
- If the terminal reports no window size, for example in a test harness, pass
  `tea.WithWindowSize(width, height)`.
- Close the surface before the context. `Context.Close` returns
  `ErrAnimationLive` while a child is open.
- The Go binding is Unix-only and requires cgo.

## Rust with Termage

The safe `termage` crate borrows the parent context for each surface. The write
callback must be `'static`, so move an owned handle such as `io::stdout()` into
the closure. This example works without a TUI crate and shows the Termage side
that a TUI widget would own.

```toml
[dependencies]
termage = { git = "https://github.com/davidson-nathan/termage.git" }
```

```rust
use std::io::{self, Read, Write};

use termage::{CellPadding, Config, Context, Origin, Placement, Protocol, SurfaceOptions};

fn gradient(width: u32, height: u32) -> Vec<u8> {
    let mut pixels = vec![0u8; (width * height * 4) as usize];
    for y in 0..height {
        for x in 0..width {
            let offset = ((y * width + x) * 4) as usize;
            pixels[offset] = (x * 255 / (width - 1)) as u8;
            pixels[offset + 1] = (y * 255 / (height - 1)) as u8;
            pixels[offset + 2] = 128;
            pixels[offset + 3] = 255;
        }
    }
    pixels
}

fn main() -> termage::Result<()> {
    let stdout = io::stdout();
    let mut context = Context::new(
        Config::new()
            .protocol_override(Protocol::Halfblock)
            .write_fn(move |bytes| stdout.lock().write_all(bytes).map_err(|_| ())),
    )?;

    let pixels = gradient(64, 32);
    let image = context.create_rgba(&pixels, 64, 32, 64 * 4)?;

    let mut surface = context.new_surface(SurfaceOptions {
        origin: Origin {
            col: 2,
            row: 2,
            preserve_cursor: true,
            synchronized_output: false,
        },
        placement: Placement::builder()
            .cols(40)
            .rows(12)
            .padding(CellPadding {
                top: 1,
                right: 1,
                bottom: 1,
                left: 1,
            })
            .build(),
    })?;

    surface.draw(&image)?;
    println!("\nPress Enter to clear the image.");

    let mut byte = [0u8; 1];
    let _ = io::stdin().read(&mut byte);
    surface.clear()?;
    Ok(())
}
```

Run with `cargo run`. Expected on screen: the gradient at the surface origin,
a prompt, and a cleared region after Enter.

With a Rust TUI framework such as ratatui or crossterm, keep the same split:

- The framework computes the widget `Rect` and owns input, alternate screen,
  and the final flush.
- Configure the Termage surface with that rectangle as its zero-based origin
  and placement, then present frames when the widget has new pixels.
- If the framework already saves the cursor or brackets output, leave
  `preserve_cursor` and `synchronized_output` off.
- Do not let the framework repaint the reserved cells on top of the image. Use
  the framework's own buffer for everything else.

## Animate inside a TUI

Use the host clock to call `termage_animation_play`, then schedule
`termage_animation_tick` for the returned next-due time. Kitty may use
terminal-driven playback, in which case `tick` is a no-op.

Streaming frames use a bounded queue. Choose a drop policy for your latency
goal: `TERMAGE_ANIMATION_DROP_OLDEST` for fresh video, `TERMAGE_ANIMATION_DROP_UNTIL_DUE`
to keep not-yet-due frames, or `TERMAGE_ANIMATION_BACKPRESSURE` to preserve
every frame at the cost of producer stalls. Handle a full queue without blocking the UI thread.

## Popups, layers, and occlusion

Use `termage_context_get_layer_caps` (Go: `LayerCapabilities`, Rust:
`layer_capabilities`) to choose an overlay strategy instead of branching on
protocol names.

- Cell renderers support `termage_surface_set_occlusions`: popups painted by the
  host are skipped on the next submission. Clear the set and present another
  frame when the popup closes.
- Kitty accepts a non-empty occlusion set as a no-op only when the surface sits
  in `TERMAGE_LAYER_BEHIND_BACKGROUND`. Other graphics protocols return
  `TERMAGE_STATUS_UNSUPPORTED`.
- `SupportsForegroundUI` reports whether the backend can keep an opaque popup in
  front of an image without hiding or pausing it.

## Troubleshooting

| Symptom | Cause | Fix |
| --- | --- | --- |
| Image is immediately overwritten | The framework repaints the reserved cells | Reserve rows outside `View`, draw after the framework's paint, or use a raw-output hook. |
| Image appears at the wrong place | Origin is one-based, or the framework moved the cursor | Origins are zero-based cells. Set `preserve_cursor` or re-anchor each packet through a surface. |
| Nothing appears | No output sink, or the protocol is unresolved | Set `write_fn` or `write_fd`, then detect or pin `protocol_override`. |
| Keystrokes are lost during detection | Blocking detection competes with the framework's input reader | Use the probe-feed API and return passthrough bytes to the framework. |
| Image is stretched | Cell metrics are missing or wrong | Re-detect after resize, or set `TERMAGE_CELL=widthxheight`. |
| Colors are wrong in a multiplexer | Passthrough or color depth differs | Configure tmux passthrough and try `color_depth_hint` 256 or 16. |
| Crash or corruption on quit | Surface outlived its context, or cleanup order is wrong | Destroy surfaces, then animations, then images, then the context. |
| Flicker between frames | The framework and Termage both clear the region | Let one owner clear. Enable synchronized output only if the host verified mode 2026 and does not bracket writes itself. |
