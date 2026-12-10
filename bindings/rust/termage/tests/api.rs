//! Integration tests for the safe termage crate.
//!
//! Fixtures live in the repo-root `tests/fixtures/` tree. Backend tests force a
//! protocol via `Config::protocol_override` and capture emitted sequences
//! through a write callback.

use std::path::PathBuf;
use std::sync::{Arc, Mutex};

use termage::{Config, Context, Placement, Protocol, Status};

fn repo_root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../..")
}

fn golden(rel: &str) -> PathBuf {
    repo_root().join("tests/fixtures").join(rel)
}

fn capture_config(protocol: Protocol) -> (Config, Arc<Mutex<Vec<u8>>>) {
    let buf = Arc::new(Mutex::new(Vec::new()));
    let buf_cb = Arc::clone(&buf);
    let config = Config::new()
        .protocol_override(protocol)
        .color_depth_hint(24)
        .background_rgba(0xFF00_0000)
        .write_fn(move |data| {
            buf_cb.lock().expect("lock").extend_from_slice(data);
            Ok(())
        });
    (config, buf)
}

#[test]
fn version_nonempty() {
    let v = termage::version();
    assert_eq!(v, termage::VERSION_STRING);
}

#[test]
fn context_create_destroy() {
    let ctx = Context::new(Config::new()).expect("create");
    assert_eq!(ctx.protocol().unwrap(), Protocol::None);
    drop(ctx);
}

#[test]
fn image_outlives_context() {
    let mut ctx = Context::new(Config::new()).expect("create");
    let image = ctx
        .create_rgba(&[1, 2, 3, 255], 1, 1, 4)
        .expect("image");
    drop(ctx);
    assert_eq!(image.size().unwrap(), (1, 1));
    drop(image);
}

#[test]
fn invalid_config_rejected() {
    let err = Context::new(Config::new().color_depth_hint(13)).unwrap_err();
    assert_eq!(err.status(), Status::InvalidArgument);
}

#[test]
fn load_png_fixture_and_size() {
    let data = std::fs::read(golden("png/rgb_gradient.png")).expect("fixture");
    let mut ctx = Context::new(Config::new().protocol_override(Protocol::Halfblock))
        .expect("create");
    let image = ctx.load_png(&data).expect("load_png");
    let (w, h) = image.size().expect("size");
    assert!(w > 0 && h > 0);

    // Sniffing loader should accept the same bytes.
    let image2 = ctx.load(&data).expect("load sniff");
    assert_eq!(image2.size().unwrap(), (w, h));
}

#[test]
fn load_jpeg_and_webp_fixtures() {
    let mut ctx = Context::new(Config::new()).expect("create");

    let jpeg = std::fs::read(golden("jpeg/one_by_one.jpg")).expect("jpeg");
    let img = ctx.load_jpeg(&jpeg).expect("jpeg");
    assert_eq!(img.size().unwrap(), (1, 1));

    let webp = std::fs::read(golden("webp/one_pixel_lossless.webp")).expect("webp");
    let img = ctx.load_webp(&webp).expect("webp");
    assert_eq!(img.size().unwrap(), (1, 1));

    // Sniffing path.
    let img = ctx.load(&jpeg).expect("sniff jpeg");
    assert_eq!(img.size().unwrap(), (1, 1));
    let img = ctx.load(&webp).expect("sniff webp");
    assert_eq!(img.size().unwrap(), (1, 1));
}

#[test]
fn load_png_file_path() {
    let mut ctx = Context::new(Config::new()).expect("create");
    let path = golden("png/rgb_gradient.png");
    let image = ctx.load_png_file(&path).expect("load_png_file");
    let (w, h) = image.size().unwrap();
    assert!(w > 0 && h > 0);
}

#[test]
fn decode_garbage_is_error() {
    let mut ctx = Context::new(Config::new()).expect("create");
    let err = ctx.load_png(b"not a png").unwrap_err();
    assert_eq!(err.status(), Status::Decode);
}

#[test]
fn create_rgba_and_draw_halfblock() {
    let (config, buf) = capture_config(Protocol::Halfblock);
    let mut ctx = Context::new(config).expect("create");

    // 4x2 red/green bands (mirrors C test_halfblock).
    let mut pixels = vec![0u8; 4 * 2 * 4];
    for i in 0..4 {
        pixels[i * 4] = 255;
        pixels[i * 4 + 3] = 255;
        pixels[16 + i * 4 + 1] = 255;
        pixels[16 + i * 4 + 3] = 255;
    }
    let image = ctx.create_rgba(&pixels, 4, 2, 16).expect("rgba");
    let place = Placement::builder()
        .cols(4)
        .rows(2)
        .preserve_aspect(false)
        .halign(-1)
        .valign(-1)
        .build();
    ctx.draw(&image, Some(&place)).expect("draw");
    ctx.flush().expect("flush");

    let out = buf.lock().expect("lock");
    assert!(!out.is_empty(), "halfblock should emit bytes");
    let text = String::from_utf8_lossy(&out);
    // Cursor-relative draw: no absolute CUP home.
    assert!(
        !text.contains("\x1b[1;1H"),
        "must not emit absolute CUP home, got {text:?}"
    );
    assert!(
        !text.contains("\x1b[1B"),
        "must not use CUD row advance, got {text:?}"
    );
    assert!(
        text.contains("\x1b[0m\n"),
        "expected SGR reset before row newline (BCE), got {text:?}"
    );
    assert!(
        text.contains("38;2;255;0;0"),
        "expected truecolor red SGR, got {text:?}"
    );
    // UTF-8 upper half block U+2580
    assert!(out.windows(3).any(|w| w == [0xE2, 0x96, 0x80]));
}

#[test]
fn draw_sixel_emits_dcs() {
    let (config, buf) = capture_config(Protocol::Sixel);
    let mut ctx = Context::new(config).expect("create");
    let pixels = [255u8, 0, 0, 255];
    let image = ctx.create_rgba(&pixels, 1, 1, 4).expect("rgba");
    let place = Placement::builder().cols(2).rows(2).build();
    ctx.draw(&image, Some(&place)).expect("draw");
    ctx.flush().expect("flush");
    let out = buf.lock().expect("lock");
    let text = String::from_utf8_lossy(&out);
    assert!(
        text.contains("\x1bPq") || text.contains("\x1bP"),
        "expected SIXEL DCS opener, got {text:?}"
    );
}

#[test]
fn draw_iterm2_emits_osc_1337() {
    let (config, buf) = capture_config(Protocol::Iterm2);
    let mut ctx = Context::new(config).expect("create");
    let pixels = [0u8, 255, 0, 255];
    let image = ctx.create_rgba(&pixels, 1, 1, 4).expect("rgba");
    let place = Placement::builder().cols(4).build();
    ctx.draw(&image, Some(&place)).expect("draw");
    ctx.flush().expect("flush");
    let out = buf.lock().expect("lock");
    let text = String::from_utf8_lossy(&out);
    assert!(
        text.contains("\x1b]1337;File="),
        "expected OSC 1337, got {text:?}"
    );
}

#[test]
fn draw_kitty_emits_apc() {
    let (config, buf) = capture_config(Protocol::KittyGraphics);
    let mut ctx = Context::new(config).expect("create");
    let pixels = [0u8, 0, 255, 255];
    let image = ctx.create_rgba(&pixels, 1, 1, 4).expect("rgba");
    let place = Placement::builder().cols(4).rows(2).build();
    ctx.draw(&image, Some(&place)).expect("draw");
    ctx.flush().expect("flush");
    let out = buf.lock().expect("lock");
    let text = String::from_utf8_lossy(&out);
    assert!(
        text.contains("\x1b_G"),
        "expected Kitty APC, got {text:?}"
    );
}

#[test]
fn placement_builder_doctest_shape() {
    let p = Placement::builder().cols(40).preserve_aspect(true).build();
    assert_eq!(p.cols, 40);
    assert!(p.preserve_aspect);
}

#[test]
fn write_callback_panic_does_not_abort() {
    // A panicking write callback must be caught; draw/flush should surface I/O
    // error rather than unwind across FFI.
    let config = Config::new()
        .protocol_override(Protocol::Halfblock)
        .write_fn(|_| panic!("user panic in write_fn"));
    let mut ctx = Context::new(config).expect("create");
    let pixels = [1u8, 2, 3, 255];
    let image = ctx.create_rgba(&pixels, 1, 1, 4).expect("rgba");
    let place = Placement::builder().cols(2).rows(1).build();
    // draw buffers; flush invokes the callback.
    let _ = ctx.draw(&image, Some(&place));
    let result = ctx.flush();
    // Either draw or flush may fail with Io depending on when the sink is hit.
    // The important part is we did not abort / unwind across FFI.
    if let Err(e) = result {
        assert!(
            matches!(e.status(), Status::Io | Status::Protocol | Status::Unsupported),
            "unexpected status: {e:?}"
        );
    }
}

#[test]
fn undetected_draw_is_unsupported_without_override() {
    let buf = Arc::new(Mutex::new(Vec::new()));
    let buf_cb = Arc::clone(&buf);
    let mut ctx = Context::new(Config::new().write_fn(move |d| {
        buf_cb.lock().unwrap().extend_from_slice(d);
        Ok(())
    }))
    .expect("create");
    let pixels = [1u8, 2, 3, 255];
    let image = ctx.create_rgba(&pixels, 1, 1, 4).expect("rgba");
    let err = ctx.draw(&image, None).unwrap_err();
    assert_eq!(err.status(), Status::Unsupported);
    assert!(buf.lock().unwrap().is_empty());
}
