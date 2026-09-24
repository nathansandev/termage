//! Context-bound animation handles.

use std::marker::PhantomData;
use std::ptr;

use termage_sys as sys;

use crate::context::Context;
use crate::error::{check, Error, Result, Status};
use crate::placement::Placement;

/// Native packed format accepted by [`Animation::push_frame_copy`].
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[repr(i32)]
pub enum PixelFormat {
    /// Three bytes per pixel, red/green/blue.
    Rgb24 = sys::TERMAGE_PIXFMT_RGB24,
    /// Four bytes per pixel, red/green/blue/alpha.
    Rgba32 = sys::TERMAGE_PIXFMT_RGBA32,
    /// Four bytes per pixel, blue/green/red/alpha.
    Bgra32 = sys::TERMAGE_PIXFMT_BGRA32,
}

/// A caller-owned animation bound to the context that created it.
///
/// The lifetime prevents the owning [`Context`] from being dropped or mutably
/// borrowed while the animation exists. Frames are copied by the C library.
/// A frame-pixel slice is borrowed from the animation and becomes invalid when
/// the animation is mutated or dropped.
pub struct Animation<'ctx> {
    pub(crate) raw: *mut sys::termage_animation,
    context: *mut sys::termage_context,
    _context: PhantomData<&'ctx mut Context>,
}

impl<'ctx> std::fmt::Debug for Animation<'ctx> {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.debug_struct("Animation")
            .field("raw", &self.raw)
            .field("context", &self.context)
            .finish()
    }
}

impl<'ctx> Animation<'ctx> {
    pub(crate) unsafe fn from_raw(
        raw: *mut sys::termage_animation,
        context: *mut sys::termage_context,
    ) -> Self {
        debug_assert!(!raw.is_null());
        Self {
            raw,
            context,
            _context: PhantomData,
        }
    }

    /// Append a copied RGBA8 frame.
    pub fn feed_frame(
        &mut self,
        rgba: &[u8],
        width: u32,
        height: u32,
        stride: u32,
        delay_ms: u32,
    ) -> Result<()> {
        let required = (stride as usize)
            .checked_mul(height as usize)
            .ok_or_else(|| Error::from_status(Status::InvalidArgument))?;
        if rgba.len() < required {
            return Err(Error::from_status(Status::InvalidArgument));
        }
        // SAFETY: raw is owned by self and rgba contains the advertised rows.
        check(unsafe {
            sys::termage_animation_feed_frame(
                self.raw,
                rgba.as_ptr(),
                width,
                height,
                stride,
                delay_ms,
            )
        })
    }

    /// Copy a validated packed frame into the bounded streaming queue.
    #[allow(clippy::too_many_arguments)]
    pub fn push_frame_copy(
        &mut self,
        pixels: &[u8],
        width: u32,
        height: u32,
        stride: usize,
        format: PixelFormat,
        pts_ns: u64,
        duration_ns: u64,
    ) -> Result<()> {
        let bytes_per_pixel = match format {
            PixelFormat::Rgb24 => 3usize,
            PixelFormat::Rgba32 | PixelFormat::Bgra32 => 4usize,
        };
        let row_bytes = (width as usize)
            .checked_mul(bytes_per_pixel)
            .ok_or_else(|| Error::from_status(Status::InvalidArgument))?;
        let required = stride
            .checked_mul(height as usize)
            .ok_or_else(|| Error::from_status(Status::InvalidArgument))?;
        if width == 0
            || height == 0
            || stride < row_bytes
            || stride > isize::MAX as usize
            || pixels.len() < required
        {
            return Err(Error::from_status(Status::InvalidArgument));
        }
        let mut view = sys::termage_frame_view::default();
        view.planes[0] = pixels.as_ptr();
        view.strides[0] = stride as isize;
        view.width = width;
        view.height = height;
        view.plane_count = 1;
        view.format = format as sys::termage_pixel_format;
        // SAFETY: the C call copies all rows before this borrow ends.
        check(unsafe {
            sys::termage_animation_push_frame_copy(
                self.raw,
                &view,
                pts_ns,
                duration_ns,
            )
        })
    }

    /// End a stream after all already accepted frames have been consumed.
    pub fn end_stream(&mut self) -> Result<()> {
        // SAFETY: raw is a live animation owned by self.
        check(unsafe { sys::termage_animation_end_stream(self.raw) })
    }

    // The C-only ownership APIs are intentionally not exposed here:
    // termage_animation_push_frame_ref and termage_animation_set_source.
    // termage_animation_set_options remains available through the raw crate.

    /// Set the playback loop count (`0` means infinite).
    pub fn set_loop(&mut self, loop_count: u32) -> Result<()> {
        // SAFETY: raw is a live animation owned by self.
        check(unsafe { sys::termage_animation_set_loop(self.raw, loop_count) })
    }

    /// Return the number of copied frames.
    pub fn frame_count(&self) -> Result<u32> {
        let mut count = 0u32;
        // SAFETY: raw is a live animation owned by self.
        check(unsafe { sys::termage_animation_get_frame_count(self.raw, &mut count) })?;
        Ok(count)
    }

    /// Return the common `(width, height)` of all frames.
    pub fn size(&self) -> Result<(u32, u32)> {
        let mut width = 0u32;
        let mut height = 0u32;
        // SAFETY: raw is a live animation owned by self.
        check(unsafe { sys::termage_animation_get_size(self.raw, &mut width, &mut height) })?;
        Ok((width, height))
    }

    /// Return a frame delay in milliseconds.
    pub fn frame_delay(&self, index: u32) -> Result<u32> {
        let mut delay = 0u32;
        // SAFETY: raw is a live animation owned by self.
        check(unsafe {
            sys::termage_animation_get_frame_delay(self.raw, index, &mut delay)
        })?;
        Ok(delay)
    }

    /// Borrow a frame's tightly packed RGBA8 pixels and return its stride.
    pub fn frame_pixels(&self, index: u32) -> Result<(&[u8], u32)> {
        let mut pixels = ptr::null();
        let mut stride = 0u32;
        // SAFETY: raw is a live animation owned by self; C returns a borrowed
        // frame pointer whose lifetime is bounded by mutation/drop of self.
        check(unsafe {
            sys::termage_animation_get_frame_pixels(
                self.raw,
                index,
                &mut pixels,
                &mut stride,
            )
        })?;

        let (_, height) = self.size()?;
        let length = (stride as usize)
            .checked_mul(height as usize)
            .ok_or_else(|| Error::from_status(Status::InvalidArgument))?;
        if length > isize::MAX as usize || (length != 0 && pixels.is_null()) {
            return Err(Error::from_status(Status::Protocol));
        }
        // SAFETY: the C contract guarantees `length` readable bytes until the
        // animation is mutated or destroyed; this method holds an immutable
        // borrow for the returned slice.
        Ok((unsafe { std::slice::from_raw_parts(pixels, length) }, stride))
    }

    /// Start playback and return the next host deadline in the caller's clock
    /// domain. A zero deadline means the terminal is driving playback or the
    /// finite animation has stopped.
    pub fn play(&mut self, placement: Option<&Placement>, now_ms: u64) -> Result<u64> {
        let raw_placement;
        let placement_ptr = match placement {
            Some(p) => {
                raw_placement = p.to_raw();
                &raw_placement as *const sys::termage_placement
            }
            None => ptr::null(),
        };
        let mut next_due = 0u64;
        // SAFETY: raw and the borrowed placement are live for this call.
        check(unsafe {
            sys::termage_animation_play(self.raw, placement_ptr, now_ms, &mut next_due)
        })?;
        Ok(next_due)
    }

    /// Advance host-driven playback and return the next deadline.
    pub fn tick(&mut self, now_ms: u64) -> Result<u64> {
        let mut next_due = 0u64;
        // SAFETY: raw is a live animation owned by self.
        check(unsafe { sys::termage_animation_tick(self.raw, now_ms, &mut next_due) })?;
        Ok(next_due)
    }

    /// Stop playback. The operation is idempotent at the C ABI level.
    pub fn stop(&mut self) -> Result<()> {
        // SAFETY: raw is a live animation owned by self.
        check(unsafe { sys::termage_animation_stop(self.raw) })
    }

    /// Flush bytes emitted by host-driven playback through the bound context.
    pub fn flush(&mut self) -> Result<()> {
        // SAFETY: the lifetime marker keeps the bound context alive.
        check(unsafe { sys::termage_flush(self.context) })
    }

    /// Borrow the raw C animation handle for advanced interoperation.
    pub fn as_raw(&self) -> *mut sys::termage_animation {
        self.raw
    }
}

impl Drop for Animation<'_> {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            // SAFETY: we own the handle and the lifetime marker guarantees its
            // bound context is still alive during destruction.
            unsafe { sys::termage_animation_destroy(self.raw) };
            self.raw = ptr::null_mut();
        }
    }
}
