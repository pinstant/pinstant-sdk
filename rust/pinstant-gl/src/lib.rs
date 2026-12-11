//! pinstant-gl - pgl, the Pinstant SDK's OpenGL 1.1 subset drawn by the
//! V3D GPU, for Rust games. Add `"libs": ["pgl"]` to pin.json's "build".
//!
//! ```ignore
//! use pinstant_gl::{self as pgl, gl::*};
//! pgl::init(1280, 720);
//! loop {
//!     unsafe {
//!         glClearColor(0.0, 0.0, 0.2, 1.0);
//!         glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
//!         // ... immediate-mode drawing ...
//!     }
//!     pgl::swap(); // submit, wait, present at vsync
//! }
//! ```
//! The GL entry points ([`gl`]) are raw `unsafe` calls: pgl keeps global
//! state and pointers you pass must be valid for the call. Only call them
//! between [`init`] and [`shutdown`].
//!
//! SPDX-License-Identifier: MIT
//! Copyright (c) 2026 The Pinstant SDK authors
#![no_std]
#![allow(non_camel_case_types)]

pub mod gl;

use core::ffi::{c_int, c_uint, c_void, CStr};

/// `struct pgl_stats` (pgl.h).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pgl_stats_t {
    pub draws: c_uint,
    pub verts: c_uint,
    pub flushes_state: c_uint,
    pub frames: c_uint,
    pub dropped: c_uint,
}

/// Raw `pgl/pgl.h`.
pub mod ffi {
    use super::*;
    pub type pgl_present_hook_fn = unsafe extern "C" fn(pixels: *mut c_void, w: c_int, h: c_int, pitch: c_int);
    unsafe extern "C" {
        pub fn pgl_init(width: c_int, height: c_int);
        pub fn pgl_swap();
        pub fn pgl_shutdown();
        pub fn pgl_width() -> c_int;
        pub fn pgl_height() -> c_int;
        pub static mut pgl_stats: pgl_stats_t;
        pub static mut pgl_hud: [u8; 160];
        pub static mut pgl_present_hook: Option<pgl_present_hook_fn>;
        pub static mut pgl_filter: c_int;
    }
}

/// Allocate the GPU buffers for a `width` x `height` render target (the
/// display scales it to the screen). Logs on failure.
pub fn init(width: i32, height: i32) {
    unsafe { ffi::pgl_init(width, height) }
}
/// End of frame: submit to the GPU, wait, present at vsync.
pub fn swap() {
    unsafe { ffi::pgl_swap() }
}
/// Free all textures and GPU memory.
pub fn shutdown() {
    unsafe { ffi::pgl_shutdown() }
}
pub fn width() -> i32 {
    unsafe { ffi::pgl_width() }
}
pub fn height() -> i32 {
    unsafe { ffi::pgl_height() }
}
/// Scaling filter for the frame plane: `pinstant_sys::PIN_FILTER_*`.
pub fn set_filter(filter: u32) {
    unsafe { *core::ptr::addr_of_mut!(ffi::pgl_filter) = filter as c_int }
}
/// Counters for the last frames.
pub fn stats() -> pgl_stats_t {
    unsafe { *core::ptr::addr_of!(ffi::pgl_stats) }
}
/// One line of GPU stats (gpu/cpu ms, draws, pool), refreshed every frame.
pub fn hud() -> &'static str {
    unsafe {
        let p = core::ptr::addr_of!(ffi::pgl_hud) as *const u8;
        let b = core::slice::from_raw_parts(p, 160);
        match CStr::from_bytes_until_nul(b) {
            Ok(s) => s.to_str().unwrap_or(""),
            Err(_) => "",
        }
    }
}
/// Called with each finished frame (XRGB8888, uncached GPU memory) just
/// before it is shown: draw an overlay there. `None` removes it.
pub fn set_present_hook(hook: Option<ffi::pgl_present_hook_fn>) {
    unsafe { *core::ptr::addr_of_mut!(ffi::pgl_present_hook) = hook }
}

pub use pinstant_sys::{PIN_FILTER_DEFAULT, PIN_FILTER_NEAREST, PIN_FILTER_SMOOTH};
