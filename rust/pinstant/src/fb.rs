//! 2D: a double-buffered XRGB8888 CPU framebuffer shown as a scaled HVS
//! plane (libpin `pin_fb`), with clear / rect / pixel / 8x8 text.
//! For 3D use the `pinstant-gl` crate instead (not both on one screen).
//!
//! SPDX-License-Identifier: MIT

use crate::error::{Error, Result};
use crate::util::StackBuf;
use core::fmt::{self, Write};
use pinstant_sys as ffi;

/// Opaque XRGB8888 colour (`PIN_RGB`).
#[inline]
pub const fn rgb(r: u8, g: u8, b: u8) -> u32 {
    ffi::pin_rgb(r, g, b)
}

/// Scaling filter used when the frame is shown.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Filter {
    Default,
    /// Integer / pixel-art scaling.
    Nearest,
    Smooth,
}

pub struct Framebuffer {
    fb: ffi::pin_fb,
}

impl Framebuffer {
    /// Any size; the display scales it to the screen.
    pub fn new(width: i32, height: i32) -> Result<Framebuffer> {
        let mut fb: ffi::pin_fb = unsafe { core::mem::zeroed() };
        let r = unsafe { ffi::pin_fb_init(&mut fb, width, height) };
        Error::check(r as i64)?;
        Ok(Framebuffer { fb })
    }

    pub fn width(&self) -> i32 {
        self.fb.width
    }
    pub fn height(&self) -> i32 {
        self.fb.height
    }
    /// Pixels per row of [`pixels_mut`](Self::pixels_mut) (>= width).
    pub fn pitch(&self) -> i32 {
        self.fb.pitch
    }

    pub fn set_filter(&mut self, f: Filter) {
        self.fb.filter = match f {
            Filter::Default => ffi::PIN_FILTER_DEFAULT,
            Filter::Nearest => ffi::PIN_FILTER_NEAREST,
            Filter::Smooth => ffi::PIN_FILTER_SMOOTH,
        } as i32;
    }

    /// The back buffer: `pitch * height` XRGB8888 pixels.
    pub fn pixels_mut(&mut self) -> &mut [u32] {
        let n = self.fb.pitch as usize * self.fb.height as usize;
        unsafe { core::slice::from_raw_parts_mut(self.fb.pixels, n) }
    }

    pub fn clear(&mut self, color: u32) {
        unsafe { ffi::pin_fb_clear(&mut self.fb, color) }
    }
    /// Filled rectangle, clipped to the buffer.
    pub fn rect(&mut self, x: i32, y: i32, w: i32, h: i32, color: u32) {
        unsafe { ffi::pin_fb_rect(&mut self.fb, x, y, w, h, color) }
    }
    pub fn pixel(&mut self, x: i32, y: i32, color: u32) {
        unsafe { ffi::pin_fb_pixel(&mut self.fb, x, y, color) }
    }

    /// 8x8 font text (ASCII 32..126) at `scale` >= 1. Returns the x after it.
    pub fn text(&mut self, x: i32, y: i32, scale: i32, color: u32, s: &str) -> i32 {
        let mut x = x;
        let mut chunk = StackBuf::<128>::new();
        for part in s.split('\0') {
            let mut rest = part;
            while !rest.is_empty() {
                chunk.clear();
                chunk.push_str(rest);
                let n = chunk.len();
                if n == 0 {
                    break; // a single char wider than the buffer: impossible for 128
                }
                x = unsafe { ffi::pin_fb_text(&mut self.fb, x, y, scale, color, chunk.as_c_ptr()) };
                rest = &rest[n..];
            }
        }
        x
    }

    /// Formatted text: `fb.text_fmt(x, y, 1, col, format_args!("{} fps", fps))`.
    /// Up to 255 bytes. Returns the x after it.
    pub fn text_fmt(&mut self, x: i32, y: i32, scale: i32, color: u32, args: fmt::Arguments<'_>) -> i32 {
        let mut b = StackBuf::<256>::new();
        let _ = b.write_fmt(args);
        self.text(x, y, scale, color, b.as_str())
    }

    /// Show the back buffer and swap (waits for vsync; blocks while paused).
    pub fn present(&mut self) {
        unsafe { ffi::pin_fb_present(&mut self.fb) }
    }

    /// The raw libpin struct.
    pub fn raw(&mut self) -> &mut ffi::pin_fb {
        &mut self.fb
    }
}

impl Drop for Framebuffer {
    fn drop(&mut self) {
        unsafe { ffi::pin_fb_free(&mut self.fb) }
    }
}

/// Screen size in pixels (e.g. 1920x1080).
pub fn screen_size() -> (i32, i32) {
    let (mut w, mut h) = (0, 0);
    unsafe { ffi::pin_screen_size(&mut w, &mut h) };
    (w, h)
}

/// `fb_print!(fb, x, y, scale, color, "fmt", args...)` - formatted text.
#[macro_export]
macro_rules! fb_print {
    ($fb:expr, $x:expr, $y:expr, $scale:expr, $color:expr, $($arg:tt)*) => {
        $fb.text_fmt($x, $y, $scale, $color, format_args!($($arg)*))
    };
}
