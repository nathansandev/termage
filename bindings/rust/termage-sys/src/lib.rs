//! Raw FFI bindings to the termage C ABI.
//!
//! These declarations mirror `include/termage.h` exactly. They are
//! hand-maintained (pregenerated fallback) so consumers do not
//! need libclang. Every public `termage_*` symbol is covered.

#![allow(non_camel_case_types)]
#![allow(non_snake_case)]
#![allow(clippy::all)]

use std::os::raw::{c_char, c_int, c_void};

#[cfg(termage_version_generated)]
include!("version_generated.rs");
#[cfg(not(termage_version_generated))]
include!("version.rs");

pub const TERMAGE_DEFAULT_PROBE_TIMEOUT_MS: c_int = 200;
pub const TERMAGE_MAX_IMAGE_DIMENSION: u32 = 16384;
pub const TERMAGE_MAX_IMAGE_PIXELS: u32 = 67_108_864;
pub const TERMAGE_MAX_PNG_UNCOMPRESSED_BYTES: u32 = 268_435_456;
pub const TERMAGE_DEFAULT_BG_RGBA: u32 = 0xFF00_0000;
pub const TERMAGE_KITTY_GRAPHICS_MAX_CHUNK_RAW: u32 = 3072;

pub type termage_status = c_int;

pub const TERMAGE_STATUS_OK: termage_status = 0;
pub const TERMAGE_STATUS_INVALID_ARGUMENT: termage_status = 1;
pub const TERMAGE_STATUS_OUT_OF_MEMORY: termage_status = 2;
pub const TERMAGE_STATUS_IO: termage_status = 3;
pub const TERMAGE_STATUS_TIMEOUT: termage_status = 4;
pub const TERMAGE_STATUS_UNSUPPORTED: termage_status = 5;
pub const TERMAGE_STATUS_DECODE: termage_status = 6;
pub const TERMAGE_STATUS_ENCODE: termage_status = 7;
pub const TERMAGE_STATUS_PROTOCOL: termage_status = 8;
pub const TERMAGE_STATUS_WOULD_BLOCK: termage_status = 9;

pub type termage_protocol = c_int;

pub const TERMAGE_PROTOCOL_NONE: termage_protocol = 0;
pub const TERMAGE_PROTOCOL_HALFBLOCK: termage_protocol = 1;
pub const TERMAGE_PROTOCOL_SIXEL: termage_protocol = 2;
pub const TERMAGE_PROTOCOL_ITERM2: termage_protocol = 3;
pub const TERMAGE_PROTOCOL_KITTY_GRAPHICS: termage_protocol = 4;
pub const TERMAGE_PROTOCOL_BLOCKFIT: termage_protocol = 5;
pub const TERMAGE_PROTOCOL_DOT_CELL: termage_protocol = 6;

pub type termage_cell_resolution = c_int;
pub const TERMAGE_CELL_RESOLUTION_AUTO: termage_cell_resolution = 0;
pub const TERMAGE_CELL_RESOLUTION_LOW: termage_cell_resolution = 1;
pub const TERMAGE_CELL_RESOLUTION_MEDIUM: termage_cell_resolution = 2;
pub const TERMAGE_CELL_RESOLUTION_HIGH: termage_cell_resolution = 3;
pub const TERMAGE_CELL_RESOLUTION_EXTRA: termage_cell_resolution = 4;

pub type termage_cell_dither = c_int;
pub const TERMAGE_CELL_DITHER_INHERIT: termage_cell_dither = 0;
pub const TERMAGE_CELL_DITHER_OFF: termage_cell_dither = 1;
pub const TERMAGE_CELL_DITHER_FS: termage_cell_dither = 2;

pub type termage_blockfit_glyphs = c_int;
pub const TERMAGE_BLOCKFIT_GLYPHS_INHERIT: termage_blockfit_glyphs = 0;
pub const TERMAGE_BLOCKFIT_GLYPHS_MINIMAL: termage_blockfit_glyphs = 1;
pub const TERMAGE_BLOCKFIT_GLYPHS_STANDARD: termage_blockfit_glyphs = 2;
pub const TERMAGE_BLOCKFIT_GLYPHS_FULL: termage_blockfit_glyphs = 3;

pub type termage_pixel_format = c_int;
pub const TERMAGE_PIXFMT_RGB24: termage_pixel_format = 1;
pub const TERMAGE_PIXFMT_RGBA32: termage_pixel_format = 2;
pub const TERMAGE_PIXFMT_BGRA32: termage_pixel_format = 3;
pub const TERMAGE_PIXFMT_YUV420P: termage_pixel_format = 4;
pub const TERMAGE_PIXFMT_NV12: termage_pixel_format = 5;

pub type termage_animation_drop_policy = c_int;
pub const TERMAGE_ANIMATION_DROP_OLDEST: termage_animation_drop_policy = 0;
pub const TERMAGE_ANIMATION_DROP_UNTIL_DUE: termage_animation_drop_policy = 1;
pub const TERMAGE_ANIMATION_BACKPRESSURE: termage_animation_drop_policy = 2;

pub const TERMAGE_FRAME_PTS_UNKNOWN: u64 = u64::MAX;
pub const TERMAGE_COLOR_INFO_VERSION: u32 = 1;
pub const TERMAGE_FRAME_VIEW_VERSION: u32 = 1;
pub const TERMAGE_FRAME_REF_VERSION: u32 = 1;
pub const TERMAGE_FRAME_SOURCE_OPS_VERSION: u32 = 1;
pub const TERMAGE_ANIMATION_OPTIONS_VERSION: u32 = 1;

/// Write callback. Return 0 on success, nonzero on error.
pub type termage_write_fn =
    Option<unsafe extern "C" fn(user_data: *mut c_void, data: *const c_void, size: usize) -> c_int>;

#[repr(C)]
#[derive(Debug, Copy, Clone, Default)]
pub struct termage_color_info {
    pub struct_size: u32,
    pub version: u32,
    pub primaries: u32,
    pub transfer: u32,
    pub matrix: u32,
    pub range: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct termage_frame_view {
    pub struct_size: u32,
    pub version: u32,
    pub planes: [*const u8; 4],
    pub strides: [isize; 4],
    pub width: u32,
    pub height: u32,
    pub plane_count: u8,
    pub format: termage_pixel_format,
    pub pts_ns: u64,
    pub duration_ns: u64,
    pub color: termage_color_info,
}

impl Default for termage_frame_view {
    fn default() -> Self {
        Self {
            struct_size: std::mem::size_of::<Self>() as u32,
            version: TERMAGE_FRAME_VIEW_VERSION,
            planes: [std::ptr::null(); 4],
            strides: [0; 4],
            width: 0,
            height: 0,
            plane_count: 0,
            format: TERMAGE_PIXFMT_RGBA32,
            pts_ns: TERMAGE_FRAME_PTS_UNKNOWN,
            duration_ns: 0,
            color: termage_color_info::default(),
        }
    }
}

pub type termage_frame_release_fn = Option<unsafe extern "C" fn(*mut c_void)>;

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct termage_frame_ref {
    pub struct_size: u32,
    pub version: u32,
    pub view: termage_frame_view,
    pub release: termage_frame_release_fn,
    pub release_userdata: *mut c_void,
}

pub type termage_frame_next_fn =
    Option<unsafe extern "C" fn(*mut c_void, *mut termage_frame_ref) -> c_int>;
pub type termage_frame_seek_fn = Option<unsafe extern "C" fn(*mut c_void, u64) -> c_int>;
pub type termage_frame_close_fn = Option<unsafe extern "C" fn(*mut c_void)>;

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct termage_frame_source_ops {
    pub struct_size: u32,
    pub version: u32,
    pub next_frame: termage_frame_next_fn,
    pub seek: termage_frame_seek_fn,
    pub close: termage_frame_close_fn,
    pub cancel: termage_frame_close_fn,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct termage_animation_options {
    pub struct_size: u32,
    pub version: u32,
    pub queue_depth: u32,
    pub working_set_bytes: u32,
    pub drop_policy: termage_animation_drop_policy,
    pub max_lateness_ns: u64,
    pub prepared_queue_depth: u32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct termage_config {
    pub write_fd: c_int,
    pub write_fn: termage_write_fn,
    pub write_user_data: *mut c_void,
    pub probe_timeout_ms: c_int,
    pub protocol_override: c_int,
    pub color_depth_hint: c_int,
    pub background_rgba: u32,
    pub sixel_dither: c_int,
    pub cell_resolution: termage_cell_resolution,
    pub cell_dither: termage_cell_dither,
    pub blockfit_grid: u32,
    pub blockfit_glyphs: termage_blockfit_glyphs,
}

impl Default for termage_config {
    fn default() -> Self {
        Self {
            write_fd: -1,
            write_fn: None,
            write_user_data: std::ptr::null_mut(),
            probe_timeout_ms: 0,
            protocol_override: 0,
            color_depth_hint: 0,
            background_rgba: 0,
            sixel_dither: 0,
            cell_resolution: TERMAGE_CELL_RESOLUTION_AUTO,
            cell_dither: TERMAGE_CELL_DITHER_INHERIT,
            blockfit_grid: 0,
            blockfit_glyphs: TERMAGE_BLOCKFIT_GLYPHS_INHERIT,
        }
    }
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default)]
pub struct termage_cell_metrics {
    pub cell_width_px: u32,
    pub cell_height_px: u32,
    pub grid_cols: u32,
    pub grid_rows: u32,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct termage_placement {
    pub cols: u32,
    pub rows: u32,
    pub preserve_aspect: c_int,
    pub halign: i32,
    pub valign: i32,
    pub z_index: i32,
    pub offset_x_px: u32,
    pub offset_y_px: u32,
}

impl Default for termage_placement {
    fn default() -> Self {
        Self {
            cols: 0,
            rows: 0,
            preserve_aspect: 1,
            halign: 0,
            valign: 0,
            z_index: 0,
            offset_x_px: 0,
            offset_y_px: 0,
        }
    }
}

#[repr(C)]
pub struct termage_context {
    _private: [u8; 0],
}

#[repr(C)]
pub struct termage_image {
    _private: [u8; 0],
}

#[repr(C)]
pub struct termage_animation {
    _private: [u8; 0],
}

extern "C" {
    pub fn termage_version() -> *const c_char;
    pub fn termage_status_string(status: termage_status) -> *const c_char;

    pub fn termage_context_create(
        context: *mut *mut termage_context,
        config: *const termage_config,
    ) -> termage_status;
    pub fn termage_context_destroy(context: *mut termage_context);
    pub fn termage_context_get_protocol(
        context: *const termage_context,
        protocol: *mut termage_protocol,
    ) -> termage_status;
    pub fn termage_context_get_cell_metrics(
        context: *const termage_context,
        metrics: *mut termage_cell_metrics,
    ) -> termage_status;

    pub fn termage_detect(context: *mut termage_context, tty_fd: c_int) -> termage_status;
    pub fn termage_probe_begin(context: *mut termage_context) -> termage_status;
    pub fn termage_probe_feed(
        context: *mut termage_context,
        data: *const c_void,
        size: usize,
    ) -> termage_status;
    pub fn termage_probe_end(
        context: *mut termage_context,
        protocol: *mut termage_protocol,
    ) -> termage_status;
    pub fn termage_probe_read_passthrough(
        context: *mut termage_context,
        data: *mut c_void,
        capacity: usize,
        size: *mut usize,
    ) -> termage_status;

    pub fn termage_image_load(
        context: *mut termage_context,
        data: *const c_void,
        size: usize,
        image: *mut *mut termage_image,
    ) -> termage_status;
    pub fn termage_image_load_file(
        context: *mut termage_context,
        path: *const c_char,
        image: *mut *mut termage_image,
    ) -> termage_status;
    pub fn termage_image_load_png(
        context: *mut termage_context,
        data: *const c_void,
        size: usize,
        image: *mut *mut termage_image,
    ) -> termage_status;
    pub fn termage_image_load_png_file(
        context: *mut termage_context,
        path: *const c_char,
        image: *mut *mut termage_image,
    ) -> termage_status;
    pub fn termage_image_load_jpeg(
        context: *mut termage_context,
        data: *const c_void,
        size: usize,
        image: *mut *mut termage_image,
    ) -> termage_status;
    pub fn termage_image_load_webp(
        context: *mut termage_context,
        data: *const c_void,
        size: usize,
        image: *mut *mut termage_image,
    ) -> termage_status;
    pub fn termage_image_load_gif(
        context: *mut termage_context,
        data: *const c_void,
        size: usize,
        image: *mut *mut termage_image,
    ) -> termage_status;
    pub fn termage_image_create_rgba(
        context: *mut termage_context,
        rgba: *const u8,
        width: u32,
        height: u32,
        stride: u32,
        image: *mut *mut termage_image,
    ) -> termage_status;
    pub fn termage_image_get_size(
        image: *const termage_image,
        width: *mut u32,
        height: *mut u32,
    ) -> termage_status;
    pub fn termage_image_destroy(image: *mut termage_image);

    pub fn termage_draw(
        context: *mut termage_context,
        image: *const termage_image,
        placement: *const termage_placement,
    ) -> termage_status;
    pub fn termage_clear_screen(context: *mut termage_context) -> termage_status;
    pub fn termage_clear_region(
        context: *mut termage_context,
        col: u32,
        row: u32,
        cols: u32,
        rows: u32,
    ) -> termage_status;
    pub fn termage_flush(context: *mut termage_context) -> termage_status;

    pub fn termage_animation_create(
        context: *mut termage_context,
        animation: *mut *mut termage_animation,
    ) -> termage_status;
    pub fn termage_animation_destroy(animation: *mut termage_animation);
    pub fn termage_animation_feed_frame(
        animation: *mut termage_animation,
        rgba: *const u8,
        width: u32,
        height: u32,
        stride: u32,
        delay_ms: u32,
    ) -> termage_status;
    pub fn termage_animation_push_frame_copy(
        animation: *mut termage_animation,
        view: *const termage_frame_view,
        pts_ns: u64,
        duration_ns: u64,
    ) -> termage_status;
    pub fn termage_animation_push_frame_ref(
        animation: *mut termage_animation,
        owned_ref: *mut termage_frame_ref,
    ) -> termage_status;
    pub fn termage_animation_set_source(
        animation: *mut termage_animation,
        ops: *const termage_frame_source_ops,
        userdata: *mut c_void,
    ) -> termage_status;
    pub fn termage_animation_end_stream(animation: *mut termage_animation) -> termage_status;
    pub fn termage_animation_set_options(
        animation: *mut termage_animation,
        options: *const termage_animation_options,
    ) -> termage_status;
    pub fn termage_animation_set_loop(
        animation: *mut termage_animation,
        loop_count: u32,
    ) -> termage_status;
    pub fn termage_animation_load_gif(
        context: *mut termage_context,
        data: *const c_void,
        size: usize,
        animation: *mut *mut termage_animation,
    ) -> termage_status;
    pub fn termage_animation_load_webp(
        context: *mut termage_context,
        data: *const c_void,
        size: usize,
        animation: *mut *mut termage_animation,
    ) -> termage_status;
    pub fn termage_animation_get_frame_count(
        animation: *const termage_animation,
        count: *mut u32,
    ) -> termage_status;
    pub fn termage_animation_get_size(
        animation: *const termage_animation,
        width: *mut u32,
        height: *mut u32,
    ) -> termage_status;
    pub fn termage_animation_get_frame_delay(
        animation: *const termage_animation,
        index: u32,
        delay_ms: *mut u32,
    ) -> termage_status;
    pub fn termage_animation_get_frame_pixels(
        animation: *const termage_animation,
        index: u32,
        rgba: *mut *const u8,
        stride: *mut u32,
    ) -> termage_status;
    pub fn termage_animation_play(
        animation: *mut termage_animation,
        placement: *const termage_placement,
        now_ms: u64,
        next_due_ms: *mut u64,
    ) -> termage_status;
    pub fn termage_animation_tick(
        animation: *mut termage_animation,
        now_ms: u64,
        next_due_ms: *mut u64,
    ) -> termage_status;
    pub fn termage_animation_stop(animation: *mut termage_animation) -> termage_status;
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CStr;

    #[test]
    fn version_smoke() {
        unsafe {
            let ptr = termage_version();
            assert!(!ptr.is_null());
            let s = CStr::from_ptr(ptr).to_string_lossy();
            assert!(s.contains('0'), "unexpected version string: {s}");
            assert_eq!(s.as_ref(), TERMAGE_VERSION_STRING);
        }
    }

    #[test]
    fn status_string_ok() {
        unsafe {
            let ptr = termage_status_string(TERMAGE_STATUS_OK);
            assert!(!ptr.is_null());
            let s = CStr::from_ptr(ptr).to_string_lossy();
            assert!(!s.is_empty());
        }
    }
}
