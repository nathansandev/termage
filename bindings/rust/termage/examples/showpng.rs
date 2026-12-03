//! showpng — Rust mirror of `samples/c/showpng.c`.
//!
//! ```text
//! cargo run -p termage --example showpng -- <file.png> [cols] [rows]
//! ```
//!
//! Auto-detects the terminal graphics protocol (Kitty graphics / iTerm2 / SIXEL /
//! halfblock) honoring `TERMAGE_PROTOCOL` when set. Falls back to a forced
//! halfblock context when the resolved protocol is `none`, detection fails,
//! or stdout is not a tty — so piped/CI output stays deterministic.
//!
//! Viewer layout: writes a fresh newline before drawing so the image starts
//! below existing content, then another newline after a successful flush so
//! the shell prompt lands below the image (not on top of it).

use std::env;
use std::io::{self, IsTerminal, Write};
use std::process::ExitCode;

use termage::{Config, Context, Placement, Protocol};

/// Stable lowercase protocol name for the stderr report.
fn protocol_name(protocol: Protocol) -> &'static str {
    match protocol {
        Protocol::None => "none",
        Protocol::Halfblock => "halfblock",
        Protocol::Blockfit => "blockfit",
        Protocol::DotCell => "dot-cell",
        Protocol::Sixel => "sixel",
        Protocol::Iterm2 => "iterm2",
        Protocol::KittyGraphics => "kitty-graphics",
    }
}

fn main() -> ExitCode {
    let mut args = env::args().skip(1);
    let Some(path) = args.next() else {
        eprintln!("usage: showpng <file.png> [cols] [rows]");
        return ExitCode::from(1);
    };

    let cols: u32 = match args.next() {
        Some(s) => match s.parse() {
            Ok(v) => v,
            Err(_) => {
                eprintln!("showpng: cols must be a non-negative integer");
                return ExitCode::from(1);
            }
        },
        None => 40,
    };

    let rows: u32 = match args.next() {
        Some(s) => match s.parse() {
            Ok(v) => v,
            Err(_) => {
                eprintln!("showpng: rows must be a non-negative integer");
                return ExitCode::from(1);
            }
        },
        None => 0,
    };

    // Auto-detect (protocol_override 0). The library honors the
    // TERMAGE_PROTOCOL environment variable when it is set.
    let config = Config::new().write_fd(1); // stdout

    let mut context = match Context::new(config) {
        Ok(c) => c,
        Err(e) => {
            eprintln!("showpng: context create failed: {e}");
            return ExitCode::from(1);
        }
    };

    // Presence check: empty TERMAGE_PROTOCOL="" still counts as set.
    let env_set = env::var_os("TERMAGE_PROTOCOL").is_some();

    let detect_ok = context.detect(1).is_ok();
    let mut protocol = context.protocol().unwrap_or(Protocol::None);

    // Unified fallback/source rule (C/C++/Rust/Go):
    // - env set: honor resolved protocol; None → halfblock fallback.
    // - env unset: detect; fallback if detect failed, resolved None, or
    //   stdout is not a tty. Keep halfblock when it was genuinely detected.
    let source: &str = if protocol == Protocol::None
        || (!env_set && (!detect_ok || !io::stdout().is_terminal()))
    {
        drop(context);
        let config = Config::new()
            .write_fd(1)
            .protocol_override(Protocol::Halfblock);
        context = match Context::new(config) {
            Ok(c) => c,
            Err(e) => {
                eprintln!("showpng: context create failed: {e}");
                return ExitCode::from(1);
            }
        };
        protocol = Protocol::Halfblock;
        "fallback"
    } else if env_set {
        "TERMAGE_PROTOCOL"
    } else {
        "detected"
    };

    eprintln!("showpng: protocol: {} ({source})", protocol_name(protocol));

    let image = match context.load_png_file(&path) {
        Ok(img) => img,
        Err(e) => {
            eprintln!("showpng: load failed: {e}");
            return ExitCode::from(1);
        }
    };

    let placement = Placement::builder()
        .cols(cols)
        .rows(rows)
        .preserve_aspect(true)
        .build();

    // Fresh line below existing content before the image.
    println!();
    let _ = io::stdout().flush();

    if let Err(e) = context.draw(&image, Some(&placement)) {
        eprintln!("showpng: draw failed: {e}");
        return ExitCode::from(1);
    }

    if let Err(e) = context.flush() {
        eprintln!("showpng: flush failed: {e}");
        return ExitCode::from(1);
    }

    // Leave the cursor below the image for the shell prompt.
    println!();
    let _ = io::stdout().flush();

    // Viewer semantics: do NOT drop the context on the success path.
    // Context's Drop impl removes the Kitty IDs owned by this context and
    // flushes the cleanup to the terminal, which would erase the image we just
    // drew. Like `kitty +kitten icat`, the image must persist after we exit;
    // mem::forget leaks the C context and the OS reclaims it at process exit.
    // The error paths above still drop the context — nothing was drawn yet,
    // so the cleanup is harmless there.
    std::mem::forget(context);

    ExitCode::SUCCESS
}
