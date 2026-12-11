//! pinstant - write Pinstant games in Rust (`#![no_std]` + `alloc`).
//!
//! ```ignore
//! #![no_std]
//! use pinstant::{fb::Framebuffer, input::{self, Key}, rgb};
//!
//! fn game() -> i32 {
//!     let mut fb = Framebuffer::new(640, 360).expect("framebuffer");
//!     while !input::quit_requested() {
//!         input::update();
//!         if input::pressed(Key::ESCAPE) { break; }
//!         fb.clear(rgb(16, 24, 48));
//!         fb.text(16, 16, 2, rgb(255, 255, 255), "Hello from Rust");
//!         fb.present();
//!     }
//!     0
//! }
//! pinstant::main!(game);
//! ```
//!
//! The game is built as a `staticlib` for `aarch64-unknown-none` and linked
//! by `pin build` with the SDK's C runtime (crt0, libpin, libc), which calls
//! the `pin_main` that [`main!`] defines. See docs/rust.md.
//!
//! SPDX-License-Identifier: MIT
//! Copyright (c) 2026 The Pinstant SDK authors
#![no_std]

extern crate alloc;

pub use pinstant_sys as ffi;

pub mod engine;
pub mod error;
pub mod fb;
pub mod input;
pub mod lifecycle;
pub mod log;
pub mod overlay;
pub mod save;
pub mod sys;
pub mod time;
pub mod util;
pub mod vinput;

#[cfg(feature = "allocator")]
pub mod heap;

#[cfg(feature = "panic-handler")]
mod panic;

pub use error::{Error, Result};
pub use fb::{rgb, Framebuffer};
pub use input::{Event, Key};

/// What a game's main function may return: `()` (exit code 0), an `i32`
/// exit code, or a `Result` (Err logs the error and exits with 1).
pub trait ExitCode {
    fn code(self) -> i32;
}
impl ExitCode for () {
    fn code(self) -> i32 {
        0
    }
}
impl ExitCode for i32 {
    fn code(self) -> i32 {
        self
    }
}
impl<E: core::fmt::Debug> ExitCode for core::result::Result<(), E> {
    fn code(self) -> i32 {
        match self {
            Ok(()) => 0,
            Err(e) => {
                crate::pin_error!("game returned an error: {:?}", e);
                1
            }
        }
    }
}

#[doc(hidden)]
pub fn __run<R: ExitCode>(argc: i32, argv: *mut *mut core::ffi::c_char, f: fn() -> R) -> i32 {
    sys::__set_args(argc, argv);
    f().code()
}

/// Define the game's entry point. `$f` is a `fn() -> R` where `R` is `()`,
/// `i32` or `Result<(), E: Debug>`; its value is the exit code. Arguments
/// are available through [`sys::args`].
///
/// ```ignore
/// fn game() { /* ... */ }
/// pinstant::main!(game);
/// ```
#[macro_export]
macro_rules! main {
    ($f:path) => {
        #[unsafe(no_mangle)]
        pub extern "C" fn pin_main(argc: i32, argv: *mut *mut ::core::ffi::c_char) -> i32 {
            $crate::__run(argc, argv, $f)
        }
    };
}
