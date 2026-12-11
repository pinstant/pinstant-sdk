//! The app's own tab in the system overlay (Home). Declarative: hand the
//! kernel a list of [`Item`]s with [`set`]; it copies them, draws them in
//! the system style and sends events, read with [`next_event`] after
//! [`input::update`](crate::input::update). Apps never draw into the
//! overlay. The tab goes away when the app exits.
//!
//! ```ignore
//! use pinstant::overlay::{self, Item, Event};
//! const SPEED: u32 = 1;
//! const RESET: u32 = 2;
//! let mut items = [
//!     Item::choice(SPEED, "Speed", &["Normal", "Fast"], 0),
//!     Item::button(RESET, "Reset").confirm().resumes(),
//! ];
//! overlay::set("My engine", &items)?;
//! loop {
//!     input::update();
//!     while let Some(ev) = overlay::next_event() {
//!         match ev {
//!             Event::Change { id: SPEED, value } => { items[0].value = value; }
//!             Event::Activate { id: RESET, .. } => reset(),
//!             _ => {}
//!         }
//!     }
//!     /* ... */
//! }
//! ```
//!
//! While the overlay is open, a present/vsync returns early when an event
//! arrives: handle it (e.g. write a save state), update the items, present
//! again (it blocks again until resumed).
//!
//! SPDX-License-Identifier: MIT

use crate::error::{Error, Result};
use alloc::ffi::CString;
use alloc::vec::Vec;
use core::ffi::c_char;
use pinstant_sys as ffi;

/// Most items in one tab.
pub const MAX_ITEMS: usize = ffi::PIN_OVERLAY_MAX_ITEMS;
/// Most slots in a [`Kind::Slots`] item.
pub const MAX_SLOTS: i32 = 16;

/// Item kinds (`PIN_OVI_*`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u16)]
pub enum Kind {
    /// label; text = optional hint line. Sends [`Event::Activate`].
    Button = ffi::PIN_OVI_BUTTON,
    /// value 0/1. Sends [`Event::Change`].
    Toggle = ffi::PIN_OVI_TOGGLE,
    /// text = options separated by '\n'; value = index. Sends [`Event::Change`].
    Choice = ffi::PIN_OVI_CHOICE,
    /// value in [min, max] by step. Sends [`Event::Change`].
    Slider = ffi::PIN_OVI_SLIDER,
    /// label + text, read-only.
    Info = ffi::PIN_OVI_INFO,
    /// Save-state slots: max = slot count (<= 16); text = one line per slot.
    /// Sends [`Event::Activate`] with `slot` and `action`.
    Slots = ffi::PIN_OVI_SLOTS,
    /// Section heading (label).
    Header = ffi::PIN_OVI_HEADER,
}

/// Item flags (`PIN_OVF_*`), combine with `|`.
pub mod flags {
    use pinstant_sys as ffi;
    /// Shown greyed out.
    pub const DISABLED: u16 = ffi::PIN_OVF_DISABLED;
    /// Not shown.
    pub const HIDDEN: u16 = ffi::PIN_OVF_HIDDEN;
    /// Activating it also closes the overlay (e.g. "Load state").
    pub const RESUMES: u16 = ffi::PIN_OVF_RESUMES;
    /// The kernel asks "Are you sure?" before sending the event.
    pub const CONFIRM: u16 = ffi::PIN_OVF_CONFIRM;
}

/// Copy `s` into a C string, cut at the first NUL.
fn cstring(s: &str) -> CString {
    let b = s.as_bytes();
    let n = b.iter().position(|&c| c == 0).unwrap_or(b.len());
    // no interior NUL by construction
    CString::new(&b[..n]).unwrap_or_default()
}

/// One overlay item. Owns its strings, so it can be kept and re-sent with
/// [`update`] after changing `value`, `flags` or the text.
#[derive(Clone, Debug)]
pub struct Item {
    /// App-chosen, 1..=65535, unique in the tab (the events' `id`).
    pub id: u32,
    pub kind: Kind,
    /// [`flags`] bits.
    pub flags: u16,
    /// Toggle / choice / slider value; slots: highlighted slot.
    pub value: i32,
    pub min: i32,
    /// Slider maximum; slots: slot count.
    pub max: i32,
    pub step: i32,
    label: CString,
    text: Option<CString>,
}

impl Item {
    /// A bare item of `kind`; prefer the constructors below.
    pub fn new(id: u32, kind: Kind, label: &str) -> Item {
        Item { id, kind, flags: 0, value: 0, min: 0, max: 0, step: 0, label: cstring(label), text: None }
    }
    pub fn button(id: u32, label: &str) -> Item {
        Item::new(id, Kind::Button, label)
    }
    pub fn toggle(id: u32, label: &str, on: bool) -> Item {
        Item { value: on as i32, ..Item::new(id, Kind::Toggle, label) }
    }
    /// `options` are shown in order; `index` is the selected one.
    pub fn choice(id: u32, label: &str, options: &[&str], index: i32) -> Item {
        let mut it = Item { value: index, ..Item::new(id, Kind::Choice, label) };
        it.set_lines(options);
        it
    }
    pub fn slider(id: u32, label: &str, min: i32, max: i32, step: i32, value: i32) -> Item {
        Item { min, max, step, value, ..Item::new(id, Kind::Slider, label) }
    }
    pub fn info(id: u32, label: &str, text: &str) -> Item {
        Item::new(id, Kind::Info, label).with_text(text)
    }
    /// `count` save-state slots (<= 16), all empty; describe them with
    /// [`set_lines`](Self::set_lines) and show thumbnails with
    /// [`slot_image`] / [`engine::state::show_thumb`](crate::engine::state::show_thumb).
    pub fn slots(id: u32, label: &str, count: i32) -> Item {
        Item { max: count.clamp(0, MAX_SLOTS), ..Item::new(id, Kind::Slots, label) }
    }
    pub fn header(id: u32, label: &str) -> Item {
        Item::new(id, Kind::Header, label)
    }

    /// Set the text (hint line, info text, '\n'-separated options / slot lines).
    pub fn with_text(mut self, text: &str) -> Item {
        self.set_text(text);
        self
    }
    pub fn with_flags(mut self, f: u16) -> Item {
        self.flags |= f;
        self
    }
    pub fn disabled(self) -> Item {
        self.with_flags(flags::DISABLED)
    }
    pub fn hidden(self) -> Item {
        self.with_flags(flags::HIDDEN)
    }
    pub fn resumes(self) -> Item {
        self.with_flags(flags::RESUMES)
    }
    pub fn confirm(self) -> Item {
        self.with_flags(flags::CONFIRM)
    }

    pub fn set_label(&mut self, label: &str) {
        self.label = cstring(label);
    }
    pub fn set_text(&mut self, text: &str) {
        self.text = Some(cstring(text));
    }
    /// Text from lines joined with '\n' (choice options, slot lines; "" = empty slot).
    pub fn set_lines(&mut self, lines: &[&str]) {
        let mut t = alloc::string::String::new();
        for (i, l) in lines.iter().enumerate() {
            if i > 0 {
                t.push('\n');
            }
            t.push_str(l);
        }
        self.set_text(&t);
    }
    pub fn set_flag(&mut self, f: u16, on: bool) {
        if on {
            self.flags |= f;
        } else {
            self.flags &= !f;
        }
    }
    pub fn label(&self) -> &str {
        self.label.to_str().unwrap_or("")
    }
    pub fn text(&self) -> &str {
        self.text.as_deref().and_then(|t| t.to_str().ok()).unwrap_or("")
    }

    /// The kernel struct; its pointers borrow `self`'s strings.
    pub fn raw(&self) -> ffi::pin_overlay_item {
        ffi::pin_overlay_item {
            id: self.id,
            kind: self.kind as u16,
            flags: self.flags,
            value: self.value,
            min: self.min,
            max: self.max,
            step: self.step,
            label: self.label.as_ptr(),
            text: self.text.as_ref().map_or(core::ptr::null(), |t| t.as_ptr()),
            _reserved: [0; 2],
        }
    }
}

/// Replace the whole tab (at most [`MAX_ITEMS`] items; none removes it).
/// `Err(NOSYS)` on kernels without the overlay tab.
pub fn set(title: &str, items: &[Item]) -> Result<()> {
    if items.len() > MAX_ITEMS {
        return Err(Error::INVAL);
    }
    let t = cstring(title);
    let raw: Vec<ffi::pin_overlay_item> = items.iter().map(Item::raw).collect();
    let tp: *const c_char = if items.is_empty() { core::ptr::null() } else { t.as_ptr() };
    let r = unsafe { ffi::pin_overlay_set(tp, raw.as_ptr(), raw.len() as u32) };
    Error::check(r as i64).map(|_| ())
}

/// Change one item (matched by `id`).
pub fn update(item: &Item) -> Result<()> {
    let raw = item.raw();
    Error::check(unsafe { ffi::pin_overlay_update(&raw) } as i64).map(|_| ())
}

/// Remove the tab.
pub fn clear() -> Result<()> {
    Error::check(unsafe { ffi::pin_overlay_clear() } as i64).map(|_| ())
}

/// Set slot `slot`'s thumbnail in slots item `item_id`: `width x height`
/// XRGB8888 pixels, `stride` pixels per row (copied, scaled to fit 320x180).
pub fn slot_image(item_id: u32, slot: u32, pixels: &[u32], width: u32, height: u32, stride: u32) -> Result<()> {
    if stride < width || (pixels.len() as u64) < stride as u64 * height.saturating_sub(1) as u64 + width as u64 {
        return Err(Error::INVAL);
    }
    let r = unsafe {
        ffi::pin_overlay_slot_image(item_id, slot, pixels.as_ptr() as *const _, width, height, stride * 4)
    };
    Error::check(r as i64).map(|_| ())
}

/// Remove slot `slot`'s thumbnail.
pub fn clear_slot_image(item_id: u32, slot: u32) -> Result<()> {
    let r = unsafe { ffi::pin_overlay_slot_image(item_id, slot, core::ptr::null(), 0, 0, 0) };
    Error::check(r as i64).map(|_| ())
}

/// What a slots item asks for.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SlotAction {
    Save,
    Load,
    Delete,
}

/// An overlay event.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// A button was pressed (`slot` 0, `action` None), or a slot action was
    /// chosen in a slots item.
    Activate { id: u32, slot: u32, action: Option<SlotAction> },
    /// A toggle / choice / slider changed to `value`. The kernel already
    /// shows the new value; keep your [`Item`] in step if you re-send it.
    Change { id: u32, value: i32 },
}

impl Event {
    /// `None` for non-overlay events.
    pub fn from_raw(e: &ffi::pin_event) -> Option<Event> {
        match e.type_ {
            ffi::PIN_EV_OVERLAY_ACTIVATE => Some(Event::Activate {
                id: e.code as u32,
                slot: e.value.max(0) as u32,
                action: match e.value2 {
                    ffi::PIN_OVSLOT_SAVE => Some(SlotAction::Save),
                    ffi::PIN_OVSLOT_LOAD => Some(SlotAction::Load),
                    ffi::PIN_OVSLOT_DELETE => Some(SlotAction::Delete),
                    _ => None,
                },
            }),
            ffi::PIN_EV_OVERLAY_CHANGE => Some(Event::Change { id: e.code as u32, value: e.value }),
            _ => None,
        }
    }
}

/// The next overlay event collected by [`input::update`](crate::input::update)
/// (up to 16 are kept), or `None`. Call in a loop each frame.
pub fn next_event() -> Option<Event> {
    let mut e = ffi::pin_event::default();
    while unsafe { ffi::pin_overlay_next(&mut e) } != 0 {
        if let Some(ev) = Event::from_raw(&e) {
            return Some(ev);
        }
    }
    None
}
