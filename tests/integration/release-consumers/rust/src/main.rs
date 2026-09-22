use std::sync::{Arc, Mutex};

use termage::{Config, Context, Placement, Protocol};

fn capture_config() -> (Config, Arc<Mutex<Vec<u8>>>) {
    let output = Arc::new(Mutex::new(Vec::new()));
    let output_callback = Arc::clone(&output);
    let config = Config::new()
        .protocol_override(Protocol::Halfblock)
        .color_depth_hint(24)
        .background_rgba(0xFF00_0000)
        .write_fn(move |data| {
            output_callback
                .lock()
                .expect("capture lock")
                .extend_from_slice(data);
            Ok(())
        });
    (config, output)
}

#[test]
fn runtime_version_matches_compile_time_version() {
    assert_eq!(termage::version(), termage::VERSION_STRING);
}

#[test]
fn halfblock_render_uses_the_bundled_library() {
    let (config, output) = capture_config();
    let mut context = Context::new(config).expect("context");

    let mut pixels = vec![0u8; 4 * 2 * 4];
    for column in 0..4 {
        pixels[column * 4] = 255;
        pixels[column * 4 + 3] = 255;
        pixels[16 + column * 4 + 1] = 255;
        pixels[16 + column * 4 + 3] = 255;
    }

    let image = context
        .create_rgba(&pixels, 4, 2, 16)
        .expect("image");
    let placement = Placement::builder()
        .cols(4)
        .rows(2)
        .preserve_aspect(false)
        .halign(-1)
        .valign(-1)
        .build();
    context
        .draw(&image, Some(&placement))
        .expect("draw");
    context.flush().expect("flush");
    assert_eq!(context.protocol().expect("protocol"), Protocol::Halfblock);

    let output = output.lock().expect("capture lock");
    let text = String::from_utf8_lossy(&output);
    assert!(!output.is_empty());
    assert!(text.contains("38;2;255;0;0"));
    assert!(text.contains("\x1b[0m\n"));
    assert!(output.windows(3).any(|window| window == [0xE2, 0x96, 0x80]));
}

fn main() {}
