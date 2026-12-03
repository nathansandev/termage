//! Context configuration.

use crate::protocol::Protocol;

/// User write callback: return `Ok(())` on success.
pub type WriteFn = Box<dyn FnMut(&[u8]) -> std::result::Result<(), ()> + 'static>;

/// Configuration for [`crate::Context::new`].
///
/// Mirrors `termage_config`. Either a write fd **or** a write callback may be
/// set, not both (the C ABI rejects that combination).
pub struct Config {
    pub(crate) write_fd: i32,
    pub(crate) write_fn: Option<WriteFn>,
    pub(crate) probe_timeout_ms: i32,
    pub(crate) protocol_override: Protocol,
    pub(crate) color_depth_hint: i32,
    pub(crate) background_rgba: u32,
    pub(crate) sixel_dither: bool,
    pub(crate) cell_resolution: i32,
    pub(crate) cell_dither: i32,
    pub(crate) blockfit_grid: u32,
    pub(crate) blockfit_glyphs: i32,
}

impl std::fmt::Debug for Config {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.debug_struct("Config")
            .field("write_fd", &self.write_fd)
            .field("has_write_fn", &self.write_fn.is_some())
            .field("probe_timeout_ms", &self.probe_timeout_ms)
            .field("protocol_override", &self.protocol_override)
            .field("color_depth_hint", &self.color_depth_hint)
            .field(
                "background_rgba",
                &format_args!("{:#010x}", self.background_rgba),
            )
            .field("sixel_dither", &self.sixel_dither)
            .field("cell_resolution", &self.cell_resolution)
            .field("cell_dither", &self.cell_dither)
            .field("blockfit_grid", &self.blockfit_grid)
            .field("blockfit_glyphs", &self.blockfit_glyphs)
            .finish()
    }
}

impl Default for Config {
    fn default() -> Self {
        Self::new()
    }
}

impl Config {
    /// Defaults: no sink, auto-detect protocol, default probe timeout / background.
    pub fn new() -> Self {
        Self {
            write_fd: -1,
            write_fn: None,
            probe_timeout_ms: 0,
            protocol_override: Protocol::None,
            color_depth_hint: 0,
            background_rgba: 0,
            sixel_dither: false,
            cell_resolution: 0,
            cell_dither: 0,
            blockfit_grid: 0,
            blockfit_glyphs: 0,
        }
    }

    /// Deliver output to this file descriptor (`-1` = none).
    ///
    /// Ignored when [`Config::write_fn`] is set. Do not set both.
    pub fn write_fd(mut self, fd: i32) -> Self {
        self.write_fd = fd;
        self
    }

    /// Deliver output through a Rust closure.
    ///
    /// The closure is invoked from C via a trampoline that wraps the call in
    /// `std::panic::catch_unwind`. A panic inside the closure is converted to a
    /// nonzero C return (I/O error) and **must not** unwind across the FFI
    /// boundary — this is the only sanctioned `catch_unwind` in the binding.
    ///
    /// Clears `write_fd` to `-1` so the C ABI does not see both sinks.
    pub fn write_fn<F>(mut self, f: F) -> Self
    where
        F: FnMut(&[u8]) -> std::result::Result<(), ()> + 'static,
    {
        self.write_fn = Some(Box::new(f));
        self.write_fd = -1;
        self
    }

    /// Probe timeout in milliseconds (`0` = library default of 200).
    pub fn probe_timeout_ms(mut self, ms: i32) -> Self {
        self.probe_timeout_ms = ms;
        self
    }

    /// Force a protocol instead of auto-detect (`Protocol::None` = auto).
    pub fn protocol_override(mut self, protocol: Protocol) -> Self {
        self.protocol_override = protocol;
        self
    }

    /// Color depth hint: `0` auto, or `24` / `256` / `16`.
    pub fn color_depth_hint(mut self, hint: i32) -> Self {
        self.color_depth_hint = hint;
        self
    }

    /// Alpha-composite background as `0xAARRGGBB` (`0` = library default black).
    pub fn background_rgba(mut self, rgba: u32) -> Self {
        self.background_rgba = rgba;
        self
    }

    /// Enable SIXEL dithering.
    pub fn sixel_dither(mut self, enable: bool) -> Self {
        self.sixel_dither = enable;
        self
    }

    /// Set cell-resolution preset (0 inherit, 1 low, 2 medium, 3 high, 4 extra).
    pub fn cell_resolution(mut self, resolution: i32) -> Self {
        self.cell_resolution = resolution;
        self
    }

    /// Set cell dithering (0 inherit, 1 off, 2 Floyd-Steinberg).
    pub fn cell_dither(mut self, dither: i32) -> Self {
        self.cell_dither = dither;
        self
    }

    /// Set BlockFit grid size (0 inherit, or 2, 4, or 8).
    pub fn blockfit_grid(mut self, grid: u32) -> Self {
        self.blockfit_grid = grid;
        self
    }

    /// Set BlockFit glyph set (0 inherit, 1 minimal, 2 standard, 3 full).
    pub fn blockfit_glyphs(mut self, glyphs: i32) -> Self {
        self.blockfit_glyphs = glyphs;
        self
    }
}

#[cfg(test)]
mod tests {
    use super::Config;

    #[test]
    fn cell_options_default_to_inherit() {
        let config = Config::default();
        assert_eq!(config.cell_resolution, 0);
        assert_eq!(config.cell_dither, 0);
        assert_eq!(config.blockfit_grid, 0);
        assert_eq!(config.blockfit_glyphs, 0);
    }

    #[test]
    fn cell_option_builders_preserve_values() {
        let config = Config::new()
            .cell_resolution(4)
            .cell_dither(2)
            .blockfit_grid(8)
            .blockfit_glyphs(1);
        assert_eq!(config.cell_resolution, 4);
        assert_eq!(config.cell_dither, 2);
        assert_eq!(config.blockfit_grid, 8);
        assert_eq!(config.blockfit_glyphs, 1);
    }

    #[test]
    fn cell_option_builders_preserve_invalid_values_for_c_validation() {
        let config = Config::new()
            .cell_resolution(99)
            .cell_dither(99)
            .blockfit_grid(3)
            .blockfit_glyphs(99);
        assert_eq!(config.cell_resolution, 99);
        assert_eq!(config.cell_dither, 99);
        assert_eq!(config.blockfit_grid, 3);
        assert_eq!(config.blockfit_glyphs, 99);
    }
}
