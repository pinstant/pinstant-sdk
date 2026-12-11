//! The game asks to quit or to be suspended (`pin_lifecycle.h`).
//!
//! What the player could choose in the mini-dash, from your own menu
//! ("Save & quit", "Save & return to dashboard"). The answer is the same
//! event the mini-dash sends, so one save path handles both:
//!
//! ```no_run
//! use pinstant::{input, lifecycle};
//! # fn save_game() {}
//! # let save_and_return_chosen = false;
//! while !input::quit_requested() {
//!     input::update();
//!     if lifecycle::save_requested() {
//!         save_game(); // Quit or Suspend, ours or the player's
//!     }
//!     if save_and_return_chosen && lifecycle::request_suspend().is_err() {
//!         let _ = lifecycle::request_quit(); // can't suspend here: quit instead
//!     }
//! }
//! ```
//!
//! The console may refuse: `Error::NOTSUP` (modal apps, microapps and
//! screensavers can't suspend), `Error::ACCES` (the game opted out with
//! `"suspend": "none"`), `Error::NOSPC` (no card / no room), `Error::BUSY` (a
//! quit or suspend is under way, or the mini-dash is open), `Error::AGAIN`
//! (a suspend must follow a key or button press from the last 30 s),
//! `Error::NOSYS` (suspend on a kernel before ABI rc9; quit still works there).
//!
//! SPDX-License-Identifier: MIT

use crate::error::{Error, Result};
use crate::ffi;

fn res(r: i32) -> Result<()> {
    if r >= 0 { Ok(()) } else { Err(Error(r)) }
}

/// Ask to end: `Event::QuitRequest` follows (and [`input::quit_requested`](crate::input::quit_requested)
/// turns true): save, then return from main.
pub fn request_quit() -> Result<()> {
    res(unsafe { ffi::pin_request_quit() })
}

/// Ask to be suspended as if the player chose Suspend in the mini-dash:
/// `Event::Suspending` follows; save, then the console freezes the game,
/// writes it to the card and shows the dashboard. `Event::Resumed` when the
/// player comes back (maybe after a reboot).
pub fn request_suspend() -> Result<()> {
    res(unsafe { ffi::pin_request_suspend() })
}

/// Would [`request_quit`] be accepted now? (Nothing happens.)
pub fn can_request_quit() -> Result<()> {
    res(unsafe { ffi::pin_can_request_quit() })
}

/// Would [`request_suspend`] be accepted now? E.g. to grey out a menu item.
pub fn can_request_suspend() -> Result<()> {
    res(unsafe { ffi::pin_can_request_suspend() })
}

/// The app watcher closes a program that makes no progress (no present,
/// vsync, event poll, yield or sleep) for 5 s, after asking the player.
/// Before long work without frames (loading a level), say how long: up to
/// `ms` (capped at 30000) is fine; call again for more, `loading(0)` when
/// done. Returns the ms granted.
pub fn loading(ms: u32) -> Result<u32> {
    let r = unsafe { ffi::pin_loading(ms) };
    if r >= 0 { Ok(r as u32) } else { Err(Error(r)) }
}

/// True on the frame a quit request or SUSPENDING arrived: write your save.
pub fn save_requested() -> bool {
    unsafe { ffi::pin_save_requested() != 0 }
}

/// True between SUSPENDING and the next RESUMED.
pub fn suspending() -> bool {
    unsafe { ffi::pin_suspending() != 0 }
}
