//! `#[panic_handler]` (feature "panic-handler", on by default): log the
//! message and location at Error level, then exit to the dashboard with
//! code 101. Turn the feature off to install your own handler.
//!
//! SPDX-License-Identifier: MIT

use crate::util::StackBuf;
use core::fmt::Write;
use core::panic::PanicInfo;

#[panic_handler]
fn panic(info: &PanicInfo<'_>) -> ! {
    let mut b = StackBuf::<512>::new();
    let _ = write!(b, "panic: {}", info.message());
    if let Some(loc) = info.location() {
        let _ = write!(b, " at {}:{}:{}", loc.file(), loc.line(), loc.column());
    }
    crate::log::line(crate::log::Level::Error, b.as_str());
    crate::sys::exit(101)
}
