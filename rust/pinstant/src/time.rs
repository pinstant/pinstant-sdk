//! Time.
//!
//! SPDX-License-Identifier: MIT

use pinstant_sys as ffi;

/// Monotonic microseconds since boot.
pub fn now_us() -> u64 {
    unsafe { ffi::pin_time_us() }
}

/// Seconds since the game started.
pub fn seconds() -> f64 {
    unsafe { ffi::pin_time() }
}

/// Sleep (busy or WFI, kernel's choice). Prefer vsync for frame pacing.
pub fn sleep_us(us: u64) {
    unsafe { ffi::pin_sleep_us(us) }
}

/// Quality of the wall clock (`PIN_TIME_*`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Quality {
    Unknown,
    Estimated,
    Synced,
}

/// Wall-clock time: UTC microseconds since 1970, and how trustworthy it is.
pub fn utc() -> (i64, Quality) {
    let mut us = 0i64;
    let q = unsafe { ffi::pin_utc(&mut us) };
    let q = match q {
        ffi::PIN_TIME_SYNCED => Quality::Synced,
        ffi::PIN_TIME_ESTIMATED => Quality::Estimated,
        _ => Quality::Unknown,
    };
    (us, q)
}
