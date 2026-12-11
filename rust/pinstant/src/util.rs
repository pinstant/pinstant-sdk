//! Small no-alloc helpers: a fixed-size text buffer (`core::fmt` target) and
//! C-string conversion.
//!
//! SPDX-License-Identifier: MIT

use core::ffi::{c_char, CStr};
use core::fmt;

/// A fixed-capacity byte buffer that implements `fmt::Write`. Text past the
/// capacity is dropped (at a UTF-8 boundary); one byte is always kept free
/// for a terminating NUL.
pub struct StackBuf<const N: usize> {
    buf: [u8; N],
    len: usize,
}

impl<const N: usize> StackBuf<N> {
    pub const fn new() -> Self {
        StackBuf { buf: [0; N], len: 0 }
    }
    pub fn as_bytes(&self) -> &[u8] {
        &self.buf[..self.len]
    }
    pub fn as_str(&self) -> &str {
        // only whole UTF-8 sequences are ever pushed
        unsafe { core::str::from_utf8_unchecked(self.as_bytes()) }
    }
    pub fn len(&self) -> usize {
        self.len
    }
    pub fn is_empty(&self) -> bool {
        self.len == 0
    }
    pub fn clear(&mut self) {
        self.len = 0;
    }
    /// Append as much of `s` as fits (keeping one byte for NUL).
    pub fn push_str(&mut self, s: &str) {
        let room = N.saturating_sub(1) - self.len;
        let mut n = s.len().min(room);
        while n > 0 && !s.is_char_boundary(n) {
            n -= 1;
        }
        self.buf[self.len..self.len + n].copy_from_slice(&s.as_bytes()[..n]);
        self.len += n;
    }
    /// NUL-terminated pointer to the contents (valid while `self` lives and
    /// isn't modified). Interior NULs end the C string early.
    pub fn as_c_ptr(&mut self) -> *const c_char {
        self.buf[self.len] = 0;
        self.buf.as_ptr() as *const c_char
    }
}

impl<const N: usize> Default for StackBuf<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> fmt::Write for StackBuf<N> {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        self.push_str(s);
        Ok(())
    }
}

/// Copy `s` into a NUL-terminated stack buffer for a C call. Returns None if
/// it is too long or contains a NUL byte.
pub(crate) fn c_path(s: &str) -> Option<StackBuf<256>> {
    if s.len() > 255 || s.as_bytes().contains(&0) {
        return None;
    }
    let mut b = StackBuf::<256>::new();
    b.push_str(s);
    Some(b)
}

/// Borrow a C string as `&str` (lossy: invalid UTF-8 gives "").
///
/// # Safety
/// `p` must be NULL or a NUL-terminated string living for `'a`.
pub unsafe fn c_str<'a>(p: *const c_char) -> &'a str {
    if p.is_null() {
        return "";
    }
    unsafe { CStr::from_ptr(p) }.to_str().unwrap_or("")
}
