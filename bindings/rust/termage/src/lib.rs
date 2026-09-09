//! Safe idiomatic Rust bindings for termage.
//!
//! # Overview
//!
//! - [`Context`] — owns a `termage_context`; destroyed on [`Drop`].
//! - [`Image`] — owns a `termage_image`; destroyed on [`Drop`].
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
mod error;
mod image;
mod placement;
mod protocol;

pub use config::Config;
pub use context::{CellMetrics, Context};
pub use error::{Error, Result, Status};
pub use image::Image;
pub use placement::{Placement, PlacementBuilder};
pub use protocol::Protocol;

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
