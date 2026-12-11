//! Logging to the kernel log (serial / on-screen debug overlay on dev
//! kernels). `pin_log!` formats with `core::fmt` into a 512-byte stack
//! buffer (longer lines are truncated) and appends a newline.
//!
//! ```ignore
//! pinstant::pin_log!("score {} at {:.1} s", score, t);
//! pinstant::pin_warn!("low memory: {} KB", free / 1024);
//! ```
//!
//! SPDX-License-Identifier: MIT

use crate::util::StackBuf;
use core::fmt::{self, Write};
use pinstant_sys as ffi;

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
#[repr(i32)]
pub enum Level {
    Debug = ffi::PIN_LOG_DEBUG,
    Info = ffi::PIN_LOG_INFO,
    Warn = ffi::PIN_LOG_WARN,
    Error = ffi::PIN_LOG_ERROR,
}

/// Write raw text (no newline added) at `level`.
pub fn write_str(level: Level, s: &str) {
    unsafe {
        let abi = *core::ptr::addr_of!(ffi::__pin_abi);
        if !abi.is_null() {
            ((*abi).sys_log)(level as i32, s.as_ptr() as *const _, s.len());
        }
    }
}

/// Log one line (a newline is appended).
pub fn line(level: Level, s: &str) {
    write_str(level, s);
    write_str(level, "\n");
}

#[doc(hidden)]
pub fn __log_fmt(level: Level, args: fmt::Arguments<'_>) {
    let mut b = StackBuf::<512>::new();
    let _ = b.write_fmt(args);
    if !b.as_bytes().ends_with(b"\n") {
        if b.len() >= 510 {
            // make room for the newline
            let s = b.as_str();
            let mut n = 509;
            while !s.is_char_boundary(n) {
                n -= 1;
            }
            let mut t = StackBuf::<512>::new();
            t.push_str(&s[..n]);
            b = t;
        }
        b.push_str("\n");
    }
    write_str(level, b.as_str());
}

/// Log a formatted line at Info level.
#[macro_export]
macro_rules! pin_log {
    ($($arg:tt)*) => { $crate::log::__log_fmt($crate::log::Level::Info, format_args!($($arg)*)) };
}
/// Log a formatted line at Debug level.
#[macro_export]
macro_rules! pin_debug {
    ($($arg:tt)*) => { $crate::log::__log_fmt($crate::log::Level::Debug, format_args!($($arg)*)) };
}
/// Log a formatted line at Warn level.
#[macro_export]
macro_rules! pin_warn {
    ($($arg:tt)*) => { $crate::log::__log_fmt($crate::log::Level::Warn, format_args!($($arg)*)) };
}
/// Log a formatted line at Error level.
#[macro_export]
macro_rules! pin_error {
    ($($arg:tt)*) => { $crate::log::__log_fmt($crate::log::Level::Error, format_args!($($arg)*)) };
}
