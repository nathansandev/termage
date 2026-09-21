//! Safe idiomatic Rust bindings for termage.
//!
//! # Overview
//!
//! - [`Context`] — owns a `termage_context`; destroyed on [`Drop`].
//! - [`Image`] — owns a `termage_image`; destroyed on [`Drop`].
//! - [`Animation`] — owns a context-bound `termage_animation`; its lifetime
//!   prevents the context from being dropped first.
//! - [`Error`] / [`Result`] — status codes mapped from the C ABI.
//! - [`Placement`] — geometry for [`Context::draw`], with a builder.
//!
//! All FFI calls live behind thin wrappers. The only `catch_unwind` is the
//! write-callback trampoline (documented on [`Config::write_fn`]): a panic in
//! user write code must not unwind into C.
//!
//! # Threading
//!
//! A context is **not** thread-safe. Use one context per thread, or serialize
//! access. This crate does not introduce background threads.

#![deny(missing_docs)]
#![warn(clippy::all)]

mod config;
mod context;
mod animation;
mod error;
mod image;
mod placement;
mod protocol;

pub use config::Config;
pub use animation::{Animation, PixelFormat};
pub use context::{CellMetrics, Context};
pub use error::{Error, Result, Status};
pub use image::Image;
pub use placement::{Placement, PlacementBuilder};
pub use protocol::Protocol;

/// Compile-time version and resource-limit constants mirrored from the C ABI.
pub const VERSION_MAJOR: u32 = termage_sys::TERMAGE_VERSION_MAJOR;
/// Compile-time minor version.
pub const VERSION_MINOR: u32 = termage_sys::TERMAGE_VERSION_MINOR;
/// Compile-time patch version.
pub const VERSION_PATCH: u32 = termage_sys::TERMAGE_VERSION_PATCH;
/// Compile-time version string.
pub const VERSION_STRING: &str = termage_sys::TERMAGE_VERSION_STRING;
/// Default probe timeout in milliseconds.
pub const DEFAULT_PROBE_TIMEOUT_MS: i32 = termage_sys::TERMAGE_DEFAULT_PROBE_TIMEOUT_MS;
/// Maximum image dimension per axis.
pub const MAX_IMAGE_DIMENSION: u32 = termage_sys::TERMAGE_MAX_IMAGE_DIMENSION;
/// Maximum decoded image pixel count.
pub const MAX_IMAGE_PIXELS: u32 = termage_sys::TERMAGE_MAX_IMAGE_PIXELS;
/// Maximum PNG inflate/RGBA working set.
pub const MAX_PNG_UNCOMPRESSED_BYTES: u32 =
    termage_sys::TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES;
/// Default alpha-compositing background.
pub const DEFAULT_BACKGROUND_RGBA: u32 = termage_sys::TERMAGE_DEFAULT_BG_RGBA;
/// Maximum raw Kitty graphics chunk.
pub const KITTY_GRAPHICS_MAX_CHUNK_RAW: u32 = termage_sys::TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW;

/// Library version string from the linked C core (static storage).
///
/// # Examples
///
/// ```
/// let v = termage::version();
/// assert!(!v.is_empty());
/// ```
pub fn version() -> &'static str {
    // SAFETY: termage_version returns a pointer to a static NUL-terminated string.
    unsafe {
        let ptr = termage_sys::termage_version();
        if ptr.is_null() {
            return "";
        }
        std::ffi::CStr::from_ptr(ptr)
            .to_str()
            .unwrap_or("")
    }
}
