//! Save files in the game's save folder (synced to the cloud). Paths are
//! relative, '/' separated, at most 255 bytes. Writes are atomic.
//! Keep files small and few, and don't rewrite unchanged files
//! (docs/files-and-saves.md).
//!
//! SPDX-License-Identifier: MIT

use crate::error::{Error, Result};
use crate::util::c_path;
use alloc::vec::Vec;
use pinstant_sys as ffi;

/// Write `data` atomically (creates parent folders).
pub fn write(path: &str, data: &[u8]) -> Result<()> {
    let mut p = c_path(path).ok_or(Error::NAMETOOLONG)?;
    let r = unsafe { ffi::pin_save_write(p.as_c_ptr(), data.as_ptr() as *const _, data.len()) };
    Error::check(r as i64).map(|_| ())
}

/// Read up to `buf.len()` bytes; returns the file's full size (may be more
/// than `buf.len()`).
pub fn read(path: &str, buf: &mut [u8]) -> Result<usize> {
    let mut p = c_path(path).ok_or(Error::NAMETOOLONG)?;
    let r = unsafe { ffi::pin_save_read(p.as_c_ptr(), buf.as_mut_ptr() as *mut _, buf.len()) };
    Error::check(r).map(|n| n as usize)
}

/// Read the whole file into a `Vec`.
pub fn load(path: &str) -> Result<Vec<u8>> {
    let mut p = c_path(path).ok_or(Error::NAMETOOLONG)?;
    let mut len = 0usize;
    let m = unsafe { ffi::pin_save_load(p.as_c_ptr(), &mut len) };
    if m.is_null() {
        return Err(Error::NOENT);
    }
    let v = unsafe { core::slice::from_raw_parts(m as *const u8, len) }.to_vec();
    unsafe { ffi::free(m) };
    Ok(v)
}

/// Remove a file (or empty folder).
pub fn delete(path: &str) -> Result<()> {
    let mut p = c_path(path).ok_or(Error::NAMETOOLONG)?;
    Error::check(unsafe { ffi::pin_save_delete(p.as_c_ptr()) } as i64).map(|_| ())
}

pub fn exists(path: &str) -> bool {
    match c_path(path) {
        Some(mut p) => unsafe { ffi::pin_save_exists(p.as_c_ptr()) > 0 },
        None => false,
    }
}

/// Bytes the game may still write to its save folder.
pub fn free_bytes() -> Result<u64> {
    Error::check(unsafe { ffi::pin_save_free_bytes() }).map(|n| n as u64)
}

/// Read a file from the game's own (read-only) install folder.
pub fn load_game_file(path: &str) -> Result<Vec<u8>> {
    let mut p = c_path(path).ok_or(Error::NAMETOOLONG)?;
    let mut len = 0usize;
    let m = unsafe { ffi::pin_game_load(p.as_c_ptr(), &mut len) };
    if m.is_null() {
        return Err(Error::NOENT);
    }
    let v = unsafe { core::slice::from_raw_parts(m as *const u8, len) }.to_vec();
    unsafe { ffi::free(m) };
    Ok(v)
}
