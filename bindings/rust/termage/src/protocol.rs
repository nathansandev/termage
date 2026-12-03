//! Terminal graphics protocols.

use termage_sys as sys;

/// Detected or forced terminal image protocol.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Default)]
#[repr(i32)]
pub enum Protocol {
    /// Not yet resolved / no graphics.
    #[default]
    None = sys::TERMAGE_PROTOCOL_NONE,
    /// Unicode half-block fallback.
    Halfblock = sys::TERMAGE_PROTOCOL_HALFBLOCK,
    /// SIXEL.
    Sixel = sys::TERMAGE_PROTOCOL_SIXEL,
    /// iTerm2 inline images (OSC 1337).
    Iterm2 = sys::TERMAGE_PROTOCOL_ITERM2,
    /// Kitty graphics protocol.
    KittyGraphics = sys::TERMAGE_PROTOCOL_KITTY_GRAPHICS,
    /// BlockFit cell renderer.
    Blockfit = sys::TERMAGE_PROTOCOL_BLOCKFIT,
    /// Dot-cell renderer using Unicode Braille Patterns.
    DotCell = sys::TERMAGE_PROTOCOL_DOT_CELL,
}

impl Protocol {
    /// Convert from a raw C protocol value.
    pub fn from_raw(raw: sys::termage_protocol) -> Self {
        match raw {
            sys::TERMAGE_PROTOCOL_NONE => Self::None,
            sys::TERMAGE_PROTOCOL_HALFBLOCK => Self::Halfblock,
            sys::TERMAGE_PROTOCOL_SIXEL => Self::Sixel,
            sys::TERMAGE_PROTOCOL_ITERM2 => Self::Iterm2,
            sys::TERMAGE_PROTOCOL_KITTY_GRAPHICS => Self::KittyGraphics,
            sys::TERMAGE_PROTOCOL_BLOCKFIT => Self::Blockfit,
            sys::TERMAGE_PROTOCOL_DOT_CELL => Self::DotCell,
            _ => Self::None,
        }
    }

    /// Raw C ABI value.
    pub fn to_raw(self) -> sys::termage_protocol {
        self as sys::termage_protocol
    }
}
