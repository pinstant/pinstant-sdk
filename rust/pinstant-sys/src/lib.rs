//! pinstant-sys - raw, unsafe FFI for the Pinstant SDK.
//!
//! * [`abi`]: the kernel ABI (`include/pinstant/pin_abi.h`): structs,
//!   constants and the `pin_abi` function table.
//! * [`libpin`]: the SDK's C runtime (`pin.h`, `pin_input.h`, `pin_save.h`,
//!   `pin_gfx.h`, `pin_engine.h`) and the libc heap (`malloc`/`free`).
//!
//! Everything is re-exported at the crate root, with the C names. Most games
//! should use the safe `pinstant` crate instead.
//!
//! SPDX-License-Identifier: MIT
//! Copyright (c) 2026 The Pinstant SDK authors
#![no_std]
#![allow(non_camel_case_types, non_upper_case_globals)]

pub mod abi;
pub mod libpin;

pub use abi::*;
pub use libpin::*;

/// The kernel function table. Valid from before `pin_main` until exit.
///
/// # Safety
/// Only call after crt0 has set it up (i.e. from `pin_main` onwards).
#[inline]
pub unsafe fn abi_table() -> &'static pin_abi {
    unsafe { &**core::ptr::addr_of!(__pin_abi) }
}
