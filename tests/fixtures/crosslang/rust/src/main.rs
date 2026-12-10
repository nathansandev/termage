use std::io::{self, Write};

use termage::{Config, Context, Protocol, Status};

const FRAME0: [u8; 16] = [
    255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255,
];
const FRAME1: [u8; 16] = [
    0, 255, 255, 255, 255, 0, 255, 255, 255, 255, 255, 255, 0, 0, 0, 255,
];

fn exercise_abi() -> Result<(), String> {
    let mut context = Context::new(
        Config::new()
            .write_fd(-1)
            .protocol_override(Protocol::Halfblock),
    )
    .map_err(|e| e.to_string())?;

    let mut passthrough = [];
    if context
        .probe_read_passthrough(&mut passthrough)
        .map_err(|e| e.to_string())?
        != 0
    {
        return Err("passthrough capacity-zero read was not empty".into());
    }
    match context.load_gif(b"not a gif") {
        Err(error) if error.status() == Status::Decode => {}
        Err(error) => return Err(format!("invalid GIF status: {}", error.status())),
        Ok(_) => return Err("invalid GIF unexpectedly decoded".into()),
    }

    let image = context
        .create_rgba(&FRAME0, 2, 2, 8)
        .map_err(|e| e.to_string())?;
    if image.size().map_err(|e| e.to_string())? != (2, 2) {
        return Err("image size mismatch".into());
    }

    let mut animation = context
        .create_animation()
        .map_err(|e| e.to_string())?;
    animation
        .feed_frame(&FRAME0, 2, 2, 8, 40)
        .map_err(|e| e.to_string())?;
    animation
        .feed_frame(&FRAME1, 2, 2, 8, 0)
        .map_err(|e| e.to_string())?;
    animation.set_loop(2).map_err(|e| e.to_string())?;
    if animation.frame_count().map_err(|e| e.to_string())? != 2
        || animation.size().map_err(|e| e.to_string())? != (2, 2)
        || animation.frame_delay(0).map_err(|e| e.to_string())? != 40
        || animation.frame_delay(1).map_err(|e| e.to_string())? != 100
    {
        return Err("animation metadata mismatch".into());
    }
    let (pixels, stride) = animation.frame_pixels(1).map_err(|e| e.to_string())?;
    if stride != 8 || pixels != FRAME1.as_slice() {
        return Err("animation pixels mismatch".into());
    }
    animation.stop().map_err(|e| e.to_string())
}

fn main() {
    if let Err(error) = exercise_abi() {
        eprintln!("crosslang rust: {error}");
        std::process::exit(1);
    }
    let _ = io::stdout().write_all(b"hello world");
}
