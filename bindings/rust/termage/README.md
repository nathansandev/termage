# termage

Safe, idiomatic Rust bindings for the [termage](https://github.com/vx/termage)
terminal image library. Wraps the frozen C ABI with RAII (`Drop`),
`Result`-based errors, and a placement builder.

```rust
use termage::{Config, Context, Placement, Protocol};

let mut ctx = Context::new(
    Config::new()
        .write_fd(1)
        .protocol_override(Protocol::Halfblock),
)?;
let image = ctx.load_png_file("photo.png")?;
let place = Placement::builder().cols(40).preserve_aspect(true).build();
ctx.draw(&image, Some(&place))?;
ctx.flush()?;
# Ok::<(), termage::Error>(())
```

See `samples/rust/showpng.rs` (copied to `examples/showpng.rs` for cargo)
for a full CLI mirror of the C sample.
