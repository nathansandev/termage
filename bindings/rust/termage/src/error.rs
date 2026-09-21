//! Status codes and error type.

use std::fmt;

use termage_sys as sys;

/// Result alias for termage operations.
pub type Result<T> = std::result::Result<T, Error>;

/// ABI status codes (mirrors `termage_status`).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
#[repr(i32)]
pub enum Status {
    /// Success.
    Ok = sys::TERMAGE_STATUS_OK,
    /// Invalid argument.
    InvalidArgument = sys::TERMAGE_STATUS_INVALID_ARGUMENT,
    /// Allocation failure.
    OutOfMemory = sys::TERMAGE_STATUS_OUT_OF_MEMORY,
    /// I/O failure (write callback or fd).
    Io = sys::TERMAGE_STATUS_IO,
    /// Probe timed out.
    Timeout = sys::TERMAGE_STATUS_TIMEOUT,
    /// Feature or protocol unavailable.
    Unsupported = sys::TERMAGE_STATUS_UNSUPPORTED,
    /// Image decode failure.
    Decode = sys::TERMAGE_STATUS_DECODE,
    /// Image encode failure.
    Encode = sys::TERMAGE_STATUS_ENCODE,
    /// Protocol-level failure.
    Protocol = sys::TERMAGE_STATUS_PROTOCOL,
    /// The bounded queue cannot accept another frame yet.
    WouldBlock = sys::TERMAGE_STATUS_WOULD_BLOCK,
}

impl Status {
    /// Convert a raw C status. Unknown values map to [`Status::Protocol`].
    pub fn from_raw(raw: sys::termage_status) -> Self {
        match raw {
            sys::TERMAGE_STATUS_OK => Self::Ok,
            sys::TERMAGE_STATUS_INVALID_ARGUMENT => Self::InvalidArgument,
            sys::TERMAGE_STATUS_OUT_OF_MEMORY => Self::OutOfMemory,
            sys::TERMAGE_STATUS_IO => Self::Io,
            sys::TERMAGE_STATUS_TIMEOUT => Self::Timeout,
            sys::TERMAGE_STATUS_UNSUPPORTED => Self::Unsupported,
            sys::TERMAGE_STATUS_DECODE => Self::Decode,
            sys::TERMAGE_STATUS_ENCODE => Self::Encode,
            sys::TERMAGE_STATUS_PROTOCOL => Self::Protocol,
            sys::TERMAGE_STATUS_WOULD_BLOCK => Self::WouldBlock,
            _ => Self::Protocol,
        }
    }

    /// Raw C ABI value.
    pub fn to_raw(self) -> sys::termage_status {
        self as sys::termage_status
    }

    /// Static description from `termage_status_string`.
    pub fn as_str(self) -> &'static str {
        // SAFETY: termage_status_string returns a static string for every known status.
        unsafe {
            let ptr = sys::termage_status_string(self.to_raw());
            if ptr.is_null() {
                return "unknown";
            }
            std::ffi::CStr::from_ptr(ptr)
                .to_str()
                .unwrap_or("unknown")
        }
    }
}

impl fmt::Display for Status {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.as_str())
    }
}

/// Error carrying a non-OK [`Status`] and its description.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Error {
    status: Status,
    message: String,
}

impl Error {
    /// Build from a raw C status (no-op if OK — prefer [`check`]).
    pub fn from_status(status: Status) -> Self {
        Self {
            message: status.as_str().to_owned(),
            status,
        }
    }

    /// Build from a raw C integer status.
    pub fn from_raw(raw: sys::termage_status) -> Self {
        Self::from_status(Status::from_raw(raw))
    }

    /// The ABI status.
    pub fn status(&self) -> Status {
        self.status
    }

    /// Human-readable message (from `termage_status_string`).
    pub fn message(&self) -> &str {
        &self.message
    }
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{} ({:?})", self.message, self.status)
    }
}

impl std::error::Error for Error {}

/// Convert a raw status into `Result<()>`.
#[inline]
pub(crate) fn check(raw: sys::termage_status) -> Result<()> {
    if raw == sys::TERMAGE_STATUS_OK {
        Ok(())
    } else {
        Err(Error::from_raw(raw))
    }
}
