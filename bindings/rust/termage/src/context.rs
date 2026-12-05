//! Context lifecycle, detection, load, and draw.

use std::ffi::{c_void, CString};
use std::os::raw::c_int;
use std::path::Path;
use std::ptr;

use termage_sys as sys;

use crate::animation::Animation;
use crate::config::{Config, WriteFn};
use crate::error::{check, Result};
use crate::image::Image;
use crate::placement::Placement;
use crate::protocol::Protocol;

/// Cell and grid metrics reported by the terminal (after detection).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct CellMetrics {
    /// Cell width in pixels.
    pub cell_width_px: u32,
    /// Cell height in pixels.
    pub cell_height_px: u32,
    /// Terminal grid columns.
    pub grid_cols: u32,
    /// Terminal grid rows.
    pub grid_rows: u32,
}

/// Heap box held stable for the C write trampoline.
struct WriteCallbackInner {
    cb: WriteFn,
}

/// Owning handle for a `termage_context`.
///
/// Destroyed exactly once on [`Drop`]. Not thread-safe.
pub struct Context {
    raw: *mut sys::termage_context,
    /// Stable pointer passed to C as `write_user_data`; freed on drop.
    write_callback: Option<*mut WriteCallbackInner>,
}

impl std::fmt::Debug for Context {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.debug_struct("Context")
            .field("raw", &self.raw)
            .field("has_write_callback", &self.write_callback.is_some())
            .finish()
    }
}

impl Context {
    /// Create a context from `config`.
    ///
    /// # Examples
    ///
    /// ```
    /// use termage::{Config, Context, Protocol};
    ///
    /// let ctx = Context::new(
    ///     Config::new().protocol_override(Protocol::Halfblock),
    /// ).expect("create");
    /// drop(ctx);
    /// ```
    pub fn new(mut config: Config) -> Result<Self> {
        let mut write_callback: Option<*mut WriteCallbackInner> = None;
        let mut c_config = sys::termage_config {
            write_fd: config.write_fd,
            write_fn: None,
            write_user_data: ptr::null_mut(),
            probe_timeout_ms: config.probe_timeout_ms,
            protocol_override: config.protocol_override.to_raw(),
            color_depth_hint: config.color_depth_hint,
            background_rgba: config.background_rgba,
            sixel_dither: if config.sixel_dither { 1 } else { 0 },
            cell_resolution: config.cell_resolution,
            cell_dither: config.cell_dither,
            blockfit_grid: config.blockfit_grid,
            blockfit_glyphs: config.blockfit_glyphs,
        };

        if let Some(cb) = config.write_fn.take() {
            let boxed = Box::new(WriteCallbackInner { cb });
            let raw_cb = Box::into_raw(boxed);
            write_callback = Some(raw_cb);
            c_config.write_fn = Some(write_trampoline);
            c_config.write_user_data = raw_cb.cast::<c_void>();
            c_config.write_fd = -1;
        }

        let mut raw: *mut sys::termage_context = ptr::null_mut();
        // SAFETY: c_config is fully initialized; out-param starts null.
        let status = unsafe { sys::termage_context_create(&mut raw, &c_config) };
        if let Err(e) = check(status) {
            // Roll back callback allocation on failure.
            if let Some(p) = write_callback {
                // SAFETY: we just created this pointer and C did not retain it on failure.
                drop(unsafe { Box::from_raw(p) });
            }
            return Err(e);
        }
        if raw.is_null() {
            if let Some(p) = write_callback {
                drop(unsafe { Box::from_raw(p) });
            }
            return Err(crate::Error::from_status(crate::Status::OutOfMemory));
        }

        Ok(Self {
            raw,
            write_callback,
        })
    }

    /// Probe the given tty fd and cache the negotiated protocol.
    pub fn detect(&mut self, tty_fd: i32) -> Result<()> {
        // SAFETY: raw is a live context.
        check(unsafe { sys::termage_detect(self.raw, tty_fd) })
    }

    /// Begin host-driven probing (emit queries via the write sink).
    pub fn probe_begin(&mut self) -> Result<()> {
        check(unsafe { sys::termage_probe_begin(self.raw) })
    }

    /// Feed terminal response bytes into the probe parser.
    pub fn probe_feed(&mut self, data: &[u8]) -> Result<()> {
        check(unsafe {
            sys::termage_probe_feed(self.raw, data.as_ptr().cast::<c_void>(), data.len())
        })
    }

    /// Finish probing and return the resolved protocol.
    pub fn probe_end(&mut self) -> Result<Protocol> {
        let mut protocol: sys::termage_protocol = sys::TERMAGE_PROTOCOL_NONE;
        check(unsafe { sys::termage_probe_end(self.raw, &mut protocol) })?;
        Ok(Protocol::from_raw(protocol))
    }

    /// Read and consume bytes that were not capability replies.
    ///
    /// Call after `probe_end` to recover mixed-stream keystrokes and malformed
    /// or incomplete escape sequences without losing their original bytes.
    pub fn probe_read_passthrough(&mut self, data: &mut [u8]) -> Result<usize> {
        let mut size = 0usize;
        let ptr = if data.is_empty() {
            ptr::null_mut()
        } else {
            data.as_mut_ptr().cast::<c_void>()
        };
        check(unsafe {
            sys::termage_probe_read_passthrough(self.raw, ptr, data.len(), &mut size)
        })?;
        Ok(size)
    }

    /// Cached protocol (`None` until detect/probe/override resolves).
    pub fn protocol(&self) -> Result<Protocol> {
        let mut protocol: sys::termage_protocol = sys::TERMAGE_PROTOCOL_NONE;
        check(unsafe { sys::termage_context_get_protocol(self.raw, &mut protocol) })?;
        Ok(Protocol::from_raw(protocol))
    }

    /// Cell / grid metrics (may be defaults before detection).
    pub fn cell_metrics(&self) -> Result<CellMetrics> {
        let mut m = sys::termage_cell_metrics::default();
        check(unsafe { sys::termage_context_get_cell_metrics(self.raw, &mut m) })?;
        Ok(CellMetrics {
            cell_width_px: m.cell_width_px,
            cell_height_px: m.cell_height_px,
            grid_cols: m.grid_cols,
            grid_rows: m.grid_rows,
        })
    }

    /// Sniffing loader: detect format from magic bytes.
    pub fn load(&mut self, data: &[u8]) -> Result<Image> {
        self.load_with(|ctx, out| unsafe {
            sys::termage_image_load(ctx, data.as_ptr().cast::<c_void>(), data.len(), out)
        })
    }

    /// Sniffing loader from a filesystem path.
    pub fn load_file(&mut self, path: impl AsRef<Path>) -> Result<Image> {
        let c_path = path_to_cstring(path.as_ref())?;
        self.load_with(|ctx, out| unsafe {
            sys::termage_image_load_file(ctx, c_path.as_ptr(), out)
        })
    }

    /// Load PNG bytes (explicit; format mismatch → Decode).
    pub fn load_png(&mut self, data: &[u8]) -> Result<Image> {
        self.load_with(|ctx, out| unsafe {
            sys::termage_image_load_png(ctx, data.as_ptr().cast::<c_void>(), data.len(), out)
        })
    }

    /// Load a PNG file.
    pub fn load_png_file(&mut self, path: impl AsRef<Path>) -> Result<Image> {
        let c_path = path_to_cstring(path.as_ref())?;
        self.load_with(|ctx, out| unsafe {
            sys::termage_image_load_png_file(ctx, c_path.as_ptr(), out)
        })
    }

    /// Load JPEG bytes.
    pub fn load_jpeg(&mut self, data: &[u8]) -> Result<Image> {
        self.load_with(|ctx, out| unsafe {
            sys::termage_image_load_jpeg(ctx, data.as_ptr().cast::<c_void>(), data.len(), out)
        })
    }

    /// Load WebP bytes.
    pub fn load_webp(&mut self, data: &[u8]) -> Result<Image> {
        self.load_with(|ctx, out| unsafe {
            sys::termage_image_load_webp(ctx, data.as_ptr().cast::<c_void>(), data.len(), out)
        })
    }

    /// Load a still/composited GIF frame from bytes.
    pub fn load_gif(&mut self, data: &[u8]) -> Result<Image> {
        self.load_with(|ctx, out| unsafe {
            sys::termage_image_load_gif(ctx, data.as_ptr().cast::<c_void>(), data.len(), out)
        })
    }

    /// Create an image from tightly or strided RGBA8 pixels (copied by C).
    pub fn create_rgba(
        &mut self,
        rgba: &[u8],
        width: u32,
        height: u32,
        stride: u32,
    ) -> Result<Image> {
        let need = stride
            .checked_mul(height)
            .ok_or_else(|| crate::Error::from_status(crate::Status::InvalidArgument))?
            as usize;
        if rgba.len() < need {
            return Err(crate::Error::from_status(crate::Status::InvalidArgument));
        }
        self.load_with(|ctx, out| unsafe {
            sys::termage_image_create_rgba(ctx, rgba.as_ptr(), width, height, stride, out)
        })
    }

    /// Draw `image` with optional placement (`None` = C defaults).
    pub fn draw(&mut self, image: &Image, placement: Option<&Placement>) -> Result<()> {
        let raw_placement;
        let placement_ptr = match placement {
            Some(p) => {
                raw_placement = p.to_raw();
                &raw_placement as *const sys::termage_placement
            }
            None => ptr::null(),
        };
        // SAFETY: both handles are live and owned by Rust wrappers.
        check(unsafe { sys::termage_draw(self.raw, image.raw, placement_ptr) })
    }

    /// Clear the screen via the active backend.
    pub fn clear_screen(&mut self) -> Result<()> {
        check(unsafe { sys::termage_clear_screen(self.raw) })
    }

    /// Clear a rectangular cell region.
    pub fn clear_region(&mut self, col: u32, row: u32, cols: u32, rows: u32) -> Result<()> {
        check(unsafe { sys::termage_clear_region(self.raw, col, row, cols, rows) })
    }

    /// Flush buffered output to the configured sink.
    pub fn flush(&mut self) -> Result<()> {
        check(unsafe { sys::termage_flush(self.raw) })
    }

    /// Create an empty animation bound to this context.
    ///
    /// The returned lifetime keeps this context alive and exclusively borrowed
    /// until the animation is dropped, matching the C ABI requirement that an
    /// animation be destroyed before its context.
    pub fn create_animation(&mut self) -> Result<Animation<'_>> {
        self.load_animation_with(|ctx, out| unsafe { sys::termage_animation_create(ctx, out) })
    }

    /// Load a GIF animation bound to this context.
    pub fn load_gif_animation(&mut self, data: &[u8]) -> Result<Animation<'_>> {
        self.load_animation_with(|ctx, out| unsafe {
            sys::termage_animation_load_gif(ctx, data.as_ptr().cast::<c_void>(), data.len(), out)
        })
    }

    /// Alias for [`Context::load_gif_animation`].
    pub fn load_animation_gif(&mut self, data: &[u8]) -> Result<Animation<'_>> {
        self.load_gif_animation(data)
    }

    /// Load an animated WebP bound to this context.
    pub fn load_webp_animation(&mut self, data: &[u8]) -> Result<Animation<'_>> {
        self.load_animation_with(|ctx, out| unsafe {
            sys::termage_animation_load_webp(ctx, data.as_ptr().cast::<c_void>(), data.len(), out)
        })
    }

    /// Alias for [`Context::load_webp_animation`].
    pub fn load_animation_webp(&mut self, data: &[u8]) -> Result<Animation<'_>> {
        self.load_webp_animation(data)
    }

    /// Borrow the raw C handle.
    pub fn as_raw(&self) -> *mut sys::termage_context {
        self.raw
    }

    fn load_with<F>(&mut self, f: F) -> Result<Image>
    where
        F: FnOnce(*mut sys::termage_context, *mut *mut sys::termage_image) -> sys::termage_status,
    {
        let mut image: *mut sys::termage_image = ptr::null_mut();
        let status = f(self.raw, &mut image);
        check(status)?;
        if image.is_null() {
            return Err(crate::Error::from_status(crate::Status::OutOfMemory));
        }
        // SAFETY: C transferred ownership of a non-null image on OK.
        Ok(unsafe { Image::from_raw(image) })
    }

    fn load_animation_with<'ctx, F>(&'ctx mut self, f: F) -> Result<Animation<'ctx>>
    where
        F: FnOnce(
            *mut sys::termage_context,
            *mut *mut sys::termage_animation,
        ) -> sys::termage_status,
    {
        let mut animation: *mut sys::termage_animation = ptr::null_mut();
        let status = f(self.raw, &mut animation);
        check(status)?;
        if animation.is_null() {
            return Err(crate::Error::from_status(crate::Status::OutOfMemory));
        }
        // SAFETY: C transferred ownership of a non-null animation on OK, and
        // the lifetime marker binds it to this live context.
        Ok(unsafe { Animation::from_raw(animation, self.raw) })
    }
}

impl Drop for Context {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            // SAFETY: we own the context; destroy is null-safe.
            unsafe { sys::termage_context_destroy(self.raw) };
            self.raw = ptr::null_mut();
        }
        if let Some(p) = self.write_callback.take() {
            // SAFETY: C no longer holds this pointer after context destroy.
            drop(unsafe { Box::from_raw(p) });
        }
    }
}

/// FFI trampoline: catch panics so they never unwind into C.
///
/// # Safety
///
/// `user_data` must be a `*mut WriteCallbackInner` live for the call.
/// `data` must point to `size` readable bytes when `size > 0`.
unsafe extern "C" fn write_trampoline(
    user_data: *mut c_void,
    data: *const c_void,
    size: usize,
) -> c_int {
    if user_data.is_null() {
        return 1;
    }

    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        // SAFETY: caller contract — user_data is our WriteCallbackInner.
        let inner = &mut *user_data.cast::<WriteCallbackInner>();
        let bytes = if size == 0 {
            &[][..]
        } else if data.is_null() {
            return 1;
        } else {
            // SAFETY: C promises `data` is size bytes.
            std::slice::from_raw_parts(data.cast::<u8>(), size)
        };
        match (inner.cb)(bytes) {
            Ok(()) => 0,
            Err(()) => 1,
        }
    }));

    // Panic in user callback → I/O error to C; do not resume unwind.
    result.unwrap_or(1)
}

fn path_to_cstring(path: &Path) -> Result<CString> {
    let s = path
        .to_str()
        .ok_or_else(|| crate::Error::from_status(crate::Status::InvalidArgument))?;
    CString::new(s).map_err(|_| crate::Error::from_status(crate::Status::InvalidArgument))
}

#[cfg(test)]
mod tests {
    use super::Context;
    use crate::{Config, Protocol};

    #[test]
    fn c_accepts_and_normalizes_invalid_cell_options() {
        let config = Config::new()
            .protocol_override(Protocol::Blockfit)
            .cell_resolution(99)
            .cell_dither(99)
            .blockfit_grid(3)
            .blockfit_glyphs(99);
        let context = Context::new(config).expect("invalid option values are normalized by C");
        assert_eq!(context.protocol().expect("protocol"), Protocol::Blockfit);
    }
}
