//! Owned image handle.

use termage_sys as sys;

use crate::error::{check, Result};

/// An RGBA image independently owned by the caller.
///
/// An image may be dropped before or after its [`Context`](crate::Context).
/// A live context is required only for operations that draw the image.
///
/// Destroyed exactly once on [`Drop`] via `termage_image_destroy`.
pub struct Image {
    pub(crate) raw: *mut sys::termage_image,
}

impl std::fmt::Debug for Image {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.debug_struct("Image").field("raw", &self.raw).finish()
    }
}

impl Image {
    pub(crate) unsafe fn from_raw(raw: *mut sys::termage_image) -> Self {
        debug_assert!(!raw.is_null());
        Self { raw }
    }

    /// Pixel dimensions `(width, height)`.
    pub fn size(&self) -> Result<(u32, u32)> {
        let mut width = 0u32;
        let mut height = 0u32;
        // SAFETY: raw is a live image handle owned by self.
        let status =
            unsafe { sys::termage_image_get_size(self.raw, &mut width, &mut height) };
        check(status)?;
        Ok((width, height))
    }

    /// Borrow the raw C handle (for advanced interop).
    pub fn as_raw(&self) -> *mut sys::termage_image {
        self.raw
    }
}

impl Drop for Image {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            // SAFETY: we own the handle; destroy is null-safe and called once.
            unsafe { sys::termage_image_destroy(self.raw) };
            self.raw = std::ptr::null_mut();
        }
    }
}
