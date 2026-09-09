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
}

impl std::fmt::Debug for Config {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.debug_struct("Config")
            .field("write_fd", &self.write_fd)
            .field("has_write_fn", &self.write_fn.is_some())
            .field("probe_timeout_ms", &self.probe_timeout_ms)
            .field("protocol_override", &self.protocol_override)
            .field("color_depth_hint", &self.color_depth_hint)
            .field("background_rgba", &format_args!("{:#010x}", self.background_rgba))
            .field("sixel_dither", &self.sixel_dither)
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
}
