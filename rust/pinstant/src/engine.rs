//! Engines (PLATFORM_PLAN.md 6d): native programs (`"type": "engine"` in
//! pin.json) that run games of some format ("nes", "doom-wad"...).
//!
//! When a player starts an engine-run game, the kernel starts the default
//! engine for the game's format with [`launch`] describing the game:
//!
//! ```ignore
//! use pinstant::{engine, save};
//! match engine::launch() {
//!     None => { /* opened on its own: "start a game from the dashboard" */ }
//!     Some(l) => {
//!         let rom = save::load_game_file(l.main_content())?;   // game folder (ro)
//!         save::write("battery.sav", &sram)?;                   // game's save folder (rw)
//!         engine::settings_write("settings.ini", b"scale=2")?;  // engine-wide (rw)
//!     }
//! }
//! ```
//!
//! Folders: [`save`](crate::save) and [`save::load_game_file`](crate::save::load_game_file)
//! work on the GAME's save / install folders; [`settings_write`] /
//! [`settings_load`] on the engine's own save folder and [`data_load`] on
//! its own install folder. Save states live in [`state`]; the overlay tab in
//! [`overlay`](crate::overlay).
//!
//! SPDX-License-Identifier: MIT

use crate::error::{Error, Result};
use crate::util::{c_path, c_str};
use alloc::string::String;
use alloc::vec::Vec;
use core::ffi::c_char;
use pinstant_sys as ffi;

/// True when this program was installed as an engine (`app_type ==
/// PIN_APP_ENGINE`), whether or not it was started for a game.
pub fn is_engine() -> bool {
    unsafe { ffi::pin_is_engine() != 0 }
}

/// The game this engine was started for; `None` for a plain game, or an
/// engine opened on its own.
pub fn launch() -> Option<Launch> {
    let p = unsafe { ffi::pin_engine_launch() };
    if p.is_null() {
        None
    } else {
        Some(Launch { raw: unsafe { &*p } })
    }
}

/// Launch info (kernel memory, valid until exit).
#[derive(Clone, Copy)]
pub struct Launch {
    raw: &'static ffi::pin_engine_launch,
}

impl Launch {
    /// The format being run, e.g. "nes".
    pub fn format(&self) -> &'static str {
        unsafe { c_str(self.raw.format) }
    }
    /// The engine's `provides[].format_api` for this format.
    pub fn format_api(&self) -> u32 {
        self.raw.format_api
    }
    /// The GAME's manifest id (`sys::game_id` is the engine's).
    pub fn game_id(&self) -> &'static str {
        unsafe { c_str(self.raw.game_id) }
    }
    /// The game's manifest "version".
    pub fn game_version(&self) -> u32 {
        self.raw.game_version
    }
    /// Number of content files (>= 1).
    pub fn content_count(&self) -> usize {
        self.raw.content_count as usize
    }
    /// Content file `i`, relative to the game folder; `None` if out of range.
    pub fn content_at(&self, i: usize) -> Option<&'static str> {
        if i >= self.content_count() || self.raw.content.is_null() {
            return None;
        }
        Some(unsafe { c_str(*self.raw.content.add(i)) })
    }
    /// The main content file (the manifest's first "content" entry).
    pub fn main_content(&self) -> &'static str {
        self.content_at(0).unwrap_or("")
    }
    /// All content files (relative to the game folder), main file first.
    /// Load them with [`save::load_game_file`](crate::save::load_game_file).
    pub fn content(&self) -> impl ExactSizeIterator<Item = &'static str> + Clone {
        let l = *self;
        (0..self.content_count()).map(move |i| l.content_at(i).unwrap_or(""))
    }
    /// The game's manifest.json text.
    pub fn manifest(&self) -> &'static str {
        if self.raw.manifest_json.is_null() {
            return "";
        }
        let b = unsafe {
            core::slice::from_raw_parts(self.raw.manifest_json as *const u8, self.raw.manifest_len as usize)
        };
        core::str::from_utf8(b).unwrap_or("")
    }
    /// A string value from the game's manifest: `"title"` (top level) or
    /// `"a.b"` (one level down). `None` if absent or not a string.
    pub fn manifest_str(&self, key: &str) -> Option<String> {
        manifest_str(key)
    }
    /// The raw kernel struct.
    pub fn raw(&self) -> &'static ffi::pin_engine_launch {
        self.raw
    }
}

/// [`Launch::manifest_str`] without a `Launch` (`None` without a game).
pub fn manifest_str(key: &str) -> Option<String> {
    let mut k = c_path(key)?;
    let n = unsafe { ffi::pin_engine_manifest_str(k.as_c_ptr(), core::ptr::null_mut(), 0) };
    if n < 0 {
        return None;
    }
    let mut buf: Vec<u8> = alloc::vec![0; n as usize + 1];
    unsafe { ffi::pin_engine_manifest_str(k.as_c_ptr(), buf.as_mut_ptr() as *mut c_char, buf.len()) };
    buf.truncate(n as usize);
    Some(String::from_utf8(buf).unwrap_or_else(|e| String::from_utf8_lossy(e.as_bytes()).into_owned()))
}

fn take_malloced(m: *mut core::ffi::c_void, len: usize) -> Result<Vec<u8>> {
    if m.is_null() {
        return Err(Error::NOENT);
    }
    let v = unsafe { core::slice::from_raw_parts(m as *const u8, len) }.to_vec();
    unsafe { ffi::free(m) };
    Ok(v)
}

/// Read a file from the engine's own (read-only) install folder (for a
/// plain game: its install folder).
pub fn data_load(path: &str) -> Result<Vec<u8>> {
    let mut p = c_path(path).ok_or(Error::NAMETOOLONG)?;
    let mut len = 0usize;
    take_malloced(unsafe { ffi::pin_engine_data_load(p.as_c_ptr(), &mut len) }, len)
}

/// Write an engine-wide settings file atomically (the engine's own save
/// folder; for a plain game: its save folder).
pub fn settings_write(path: &str, data: &[u8]) -> Result<()> {
    let mut p = c_path(path).ok_or(Error::NAMETOOLONG)?;
    let r = unsafe { ffi::pin_engine_settings_write(p.as_c_ptr(), data.as_ptr() as *const _, data.len()) };
    Error::check(r as i64).map(|_| ())
}

/// Read an engine-wide settings file (`Err(NOENT)` if absent).
pub fn settings_load(path: &str) -> Result<Vec<u8>> {
    let mut p = c_path(path).ok_or(Error::NAMETOOLONG)?;
    let mut len = 0usize;
    take_malloced(unsafe { ffi::pin_engine_settings_load(p.as_c_ptr(), &mut len) }, len)
}

/// Save states in the game's save folder (`states/<slot>.state` and
/// `states/<slot>.thumb`, written atomically). Show them in an overlay
/// [`Item::slots`](crate::overlay::Item::slots) item.
pub mod state {
    use super::take_malloced;
    use crate::error::{Error, Result};
    use alloc::vec::Vec;
    use pinstant_sys as ffi;

    /// A thumbnail: `width * height` tightly packed XRGB8888 pixels, at most
    /// 320x180 (the overlay's slot size).
    #[derive(Clone, Copy)]
    pub struct Thumb<'a> {
        pub pixels: &'a [u32],
        pub width: u32,
        pub height: u32,
    }

    /// Write slot `slot` (>= 0) with an optional thumbnail.
    pub fn write(slot: i32, data: &[u8], thumb: Option<Thumb<'_>>) -> Result<()> {
        let (tp, tw, th) = match thumb {
            Some(t) => {
                if (t.pixels.len() as u64) < t.width as u64 * t.height as u64 {
                    return Err(Error::INVAL);
                }
                (t.pixels.as_ptr() as *const core::ffi::c_void, t.width, t.height)
            }
            None => (core::ptr::null(), 0, 0),
        };
        let r = unsafe { ffi::pin_state_write(slot, data.as_ptr() as *const _, data.len(), tp, tw, th) };
        Error::check(r as i64).map(|_| ())
    }

    /// The slot's data (`Err(NOENT)` if empty).
    pub fn load(slot: i32) -> Result<Vec<u8>> {
        let mut len = 0usize;
        take_malloced(unsafe { ffi::pin_state_load(slot, &mut len) }, len)
    }

    pub fn exists(slot: i32) -> bool {
        unsafe { ffi::pin_state_exists(slot) > 0 }
    }

    /// Remove the slot's data and thumbnail.
    pub fn delete(slot: i32) -> Result<()> {
        Error::check(unsafe { ffi::pin_state_delete(slot) } as i64).map(|_| ())
    }

    /// Load the slot's thumbnail and show it in overlay item `item_id`
    /// (clears the image if the slot has none).
    pub fn show_thumb(item_id: u32, slot: i32) -> Result<()> {
        Error::check(unsafe { ffi::pin_state_show_thumb(item_id, slot) } as i64).map(|_| ())
    }
}
