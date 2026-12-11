//! Virtual input devices (`pin_vinput.h`, ABI entries 104..107).
//!
//! A program with the `"input.inject"` permission (store admin approval
//! only; never games) creates a keyboard, mouse or gamepad and pushes
//! events into it. The console treats it like a USB device; the player sees
//! an indicator and can revoke it. Dropping a [`VirtualDevice`] releases
//! everything it holds and removes it.
//!
//! ```no_run
//! use pinstant::vinput::{VirtualDevice, VirtualKind};
//! let pad = VirtualDevice::new(VirtualKind::Pad { kind: 0, player: None }, c"Remote play")?;
//! pad.pad(1 << pinstant_sys::PIN_PAD_A, [0; 6])?;
//! # Ok::<(), pinstant::error::Error>(())
//! ```
//!
//! SPDX-License-Identifier: MIT

use crate::error::{Error, Result};
use core::ffi::CStr;
use pinstant_sys as ffi;
pub use ffi::pin_vev as Event;

/// What to create.
#[derive(Clone, Copy, Debug)]
pub enum VirtualKind {
    Keyboard,
    Mouse,
    /// `kind` = PIN_PAD_KIND_* (button hints follow it; 0 = Xbox One);
    /// `player` = slot 0..3 wanted, `None` = the first free one.
    Pad { kind: u16, player: Option<u8> },
}

/// A virtual device; destroyed on drop.
pub struct VirtualDevice {
    h: i32,
    pad_buttons: core::cell::Cell<u32>,
}

fn abi() -> Result<&'static ffi::pin_abi> {
    let a = crate::sys::abi();
    if ffi::pin_abi_has!(a, vinput_destroy) { Ok(a) } else { Err(Error::NOSYS) }
}

fn res(r: i32) -> Result<()> {
    if r >= 0 { Ok(()) } else { Err(Error(r)) }
}

impl VirtualDevice {
    /// `Error::ACCES` without "input.inject" (or revoked by the player),
    /// `Error::BUSY` when no device or pad slot is free.
    pub fn new(kind: VirtualKind, name: &CStr) -> Result<Self> {
        let (type_, pad_kind, player) = match kind {
            VirtualKind::Keyboard => (ffi::PIN_VDEV_KEYBOARD, 0, -1),
            VirtualKind::Mouse => (ffi::PIN_VDEV_MOUSE, 0, -1),
            VirtualKind::Pad { kind, player } => {
                (ffi::PIN_VDEV_PAD, kind as u32, player.map_or(-1, |p| p as i32))
            }
        };
        let d = ffi::pin_vdev_desc {
            size: core::mem::size_of::<ffi::pin_vdev_desc>() as u32,
            type_,
            pad_kind,
            player,
            name: name.as_ptr(),
        };
        let h = unsafe { (abi()?.vinput_create)(&d) };
        if h > 0 { Ok(VirtualDevice { h, pad_buttons: core::cell::Cell::new(0) }) } else { Err(Error(h)) }
    }

    /// Push events in order (applied together). Returns how many were
    /// applied; the rest were dropped by the rate limit.
    pub fn push(&self, ev: &[Event]) -> Result<usize> {
        let r = unsafe { (abi()?.vinput_push)(self.h, ev.as_ptr(), ev.len() as u32) };
        if r >= 0 { Ok(r as usize) } else { Err(Error(r)) }
    }

    /// A key by HID usage (modifiers 0xE0..0xE7 too).
    pub fn key(&self, usage: u16, down: bool) -> Result<()> {
        self.push(&[Event { type_: ffi::PIN_VEV_KEY, code: usage, value: down as i32, value2: 0 }]).map(|_| ())
    }

    /// Relative mouse movement.
    pub fn mouse_move(&self, dx: i32, dy: i32) -> Result<()> {
        self.push(&[Event { type_: ffi::PIN_VEV_MOUSE_MOVE, code: 0, value: dx, value2: dy }]).map(|_| ())
    }

    /// Mouse button 0 left, 1 right, 2 middle.
    pub fn mouse_button(&self, button: u16, down: bool) -> Result<()> {
        self.push(&[Event { type_: ffi::PIN_VEV_MOUSE_BUTTON, code: button, value: down as i32, value2: 0 }])
            .map(|_| ())
    }

    /// Wheel clicks (vertical, horizontal).
    pub fn wheel(&self, v: i32, h: i32) -> Result<()> {
        self.push(&[Event { type_: ffi::PIN_VEV_MOUSE_WHEEL, code: 0, value: v, value2: h }]).map(|_| ())
    }

    /// The whole pad state in one push: buttons as `1 << PIN_PAD_*`
    /// (GUIDE works as Home), axes as PIN_PAD_AXIS_* order.
    pub fn pad(&self, buttons: u32, axes: [i16; 6]) -> Result<()> {
        let mut ev = [Event::default(); 32 + 6];
        let mut n = 0;
        let old = self.pad_buttons.get();
        for b in 0..32u16 {
            let bit = 1u32 << b;
            if (old ^ buttons) & bit != 0 {
                ev[n] = Event { type_: ffi::PIN_VEV_PAD_BUTTON, code: b, value: (buttons & bit != 0) as i32, value2: 0 };
                n += 1;
            }
        }
        for (i, a) in axes.iter().enumerate() {
            ev[n] = Event { type_: ffi::PIN_VEV_PAD_AXIS, code: i as u16, value: *a as i32, value2: 0 };
            n += 1;
        }
        self.push(&ev[..n])?;
        self.pad_buttons.set(buttons);
        Ok(())
    }

    /// Everything held goes up.
    pub fn release(&self) -> Result<()> {
        self.pad_buttons.set(0);
        res(unsafe { (abi()?.vinput_release)(self.h) })
    }

    /// The kernel handle.
    pub fn handle(&self) -> i32 {
        self.h
    }
}

impl Drop for VirtualDevice {
    fn drop(&mut self) {
        if let Ok(a) = abi() {
            unsafe { (a.vinput_destroy)(self.h) };
        }
    }
}
