//! Keyboard state, edges, lifecycle events.
//!
//! Call [`update`] once per frame: it drains the kernel's event queue
//! (libpin `pin_input_update`), updates key state and edges, and records the
//! frame's events so [`events`] can iterate them afterwards.
//!
//! ```ignore
//! input::update();
//! if input::pressed(Key::SPACE) { jump(); }
//! for ev in input::events() {
//!     match ev {
//!         Event::Suspending => save_now(),
//!         Event::KeyDown { key, .. } => { /* typed key */ }
//!         _ => {}
//!     }
//! }
//! ```
//!
//! SPDX-License-Identifier: MIT

use core::cell::UnsafeCell;
use pinstant_sys as ffi;

/// A key: its USB HID usage (keyboard page 0x07), the same number the kernel
/// reports. Home (0x4A) is reserved by the OS and never delivered.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub struct Key(pub u8);

macro_rules! keys {
    ($($name:ident = $v:expr),* $(,)?) => {
        impl Key { $(pub const $name: Key = Key($v as u8);)* }
    };
}
keys! {
    A = ffi::PIN_KEY_A, B = ffi::PIN_KEY_B, C = ffi::PIN_KEY_C, D = ffi::PIN_KEY_D,
    E = ffi::PIN_KEY_E, F = ffi::PIN_KEY_F, G = ffi::PIN_KEY_G, H = ffi::PIN_KEY_H,
    I = ffi::PIN_KEY_I, J = ffi::PIN_KEY_J, K = ffi::PIN_KEY_K, L = ffi::PIN_KEY_L,
    M = ffi::PIN_KEY_M, N = ffi::PIN_KEY_N, O = ffi::PIN_KEY_O, P = ffi::PIN_KEY_P,
    Q = ffi::PIN_KEY_Q, R = ffi::PIN_KEY_R, S = ffi::PIN_KEY_S, T = ffi::PIN_KEY_T,
    U = ffi::PIN_KEY_U, V = ffi::PIN_KEY_V, W = ffi::PIN_KEY_W, X = ffi::PIN_KEY_X,
    Y = ffi::PIN_KEY_Y, Z = ffi::PIN_KEY_Z,
    N1 = ffi::PIN_KEY_1, N2 = ffi::PIN_KEY_2, N3 = ffi::PIN_KEY_3, N4 = ffi::PIN_KEY_4,
    N5 = ffi::PIN_KEY_5, N6 = ffi::PIN_KEY_6, N7 = ffi::PIN_KEY_7, N8 = ffi::PIN_KEY_8,
    N9 = ffi::PIN_KEY_9, N0 = ffi::PIN_KEY_0,
    ENTER = ffi::PIN_KEY_ENTER, ESCAPE = ffi::PIN_KEY_ESCAPE, BACKSPACE = ffi::PIN_KEY_BACKSPACE,
    TAB = ffi::PIN_KEY_TAB, SPACE = ffi::PIN_KEY_SPACE, MINUS = ffi::PIN_KEY_MINUS,
    EQUAL = ffi::PIN_KEY_EQUAL, LEFTBRACE = ffi::PIN_KEY_LEFTBRACE, RIGHTBRACE = ffi::PIN_KEY_RIGHTBRACE,
    BACKSLASH = ffi::PIN_KEY_BACKSLASH, SEMICOLON = ffi::PIN_KEY_SEMICOLON,
    APOSTROPHE = ffi::PIN_KEY_APOSTROPHE, GRAVE = ffi::PIN_KEY_GRAVE, COMMA = ffi::PIN_KEY_COMMA,
    DOT = ffi::PIN_KEY_DOT, SLASH = ffi::PIN_KEY_SLASH, CAPSLOCK = ffi::PIN_KEY_CAPSLOCK,
    F1 = ffi::PIN_KEY_F1, F2 = ffi::PIN_KEY_F2, F3 = ffi::PIN_KEY_F3, F4 = ffi::PIN_KEY_F4,
    F5 = ffi::PIN_KEY_F5, F6 = ffi::PIN_KEY_F6, F7 = ffi::PIN_KEY_F7, F8 = ffi::PIN_KEY_F8,
    F9 = ffi::PIN_KEY_F9, F10 = ffi::PIN_KEY_F10, F11 = ffi::PIN_KEY_F11, F12 = ffi::PIN_KEY_F12,
    PRINTSCREEN = ffi::PIN_KEY_PRINTSCREEN, SCROLLLOCK = ffi::PIN_KEY_SCROLLLOCK,
    PAUSE = ffi::PIN_KEY_PAUSE, INSERT = ffi::PIN_KEY_INSERT, HOME = ffi::PIN_KEY_HOME,
    PAGEUP = ffi::PIN_KEY_PAGEUP, DELETE = ffi::PIN_KEY_DELETE, END = ffi::PIN_KEY_END,
    PAGEDOWN = ffi::PIN_KEY_PAGEDOWN, RIGHT = ffi::PIN_KEY_RIGHT, LEFT = ffi::PIN_KEY_LEFT,
    DOWN = ffi::PIN_KEY_DOWN, UP = ffi::PIN_KEY_UP, KP_ENTER = ffi::PIN_KEY_KP_ENTER,
    LEFTCTRL = ffi::PIN_KEY_LEFTCTRL, LEFTSHIFT = ffi::PIN_KEY_LEFTSHIFT,
    LEFTALT = ffi::PIN_KEY_LEFTALT, LEFTGUI = ffi::PIN_KEY_LEFTGUI,
    RIGHTCTRL = ffi::PIN_KEY_RIGHTCTRL, RIGHTSHIFT = ffi::PIN_KEY_RIGHTSHIFT,
    RIGHTALT = ffi::PIN_KEY_RIGHTALT, RIGHTGUI = ffi::PIN_KEY_RIGHTGUI,
}

impl Key {
    /// Letters A..=Z in order (handy for text entry).
    pub fn letters() -> impl Iterator<Item = Key> {
        (Key::A.0..=Key::Z.0).map(Key)
    }
    /// ASCII for this key (US layout), if it has one.
    pub fn to_ascii(self, shift: bool) -> Option<char> {
        let c = unsafe { ffi::pin_key_to_ascii(self.0 as i32, shift as i32) };
        if c > 0 && c < 128 {
            Some(c as u8 as char)
        } else {
            None
        }
    }
}

/// Modifier bits (`PIN_MOD_*`, left/right merged).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Mods(pub u16);
impl Mods {
    pub fn ctrl(self) -> bool {
        self.0 & ffi::PIN_MOD_CTRL != 0
    }
    pub fn shift(self) -> bool {
        self.0 & ffi::PIN_MOD_SHIFT != 0
    }
    pub fn alt(self) -> bool {
        self.0 & ffi::PIN_MOD_ALT != 0
    }
    pub fn gui(self) -> bool {
        self.0 & ffi::PIN_MOD_GUI != 0
    }
}

/// One input or lifecycle event.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// `repeat` is 0 for the first press, then counts auto-repeats.
    KeyDown { key: Key, repeat: i32, mods: Mods },
    KeyUp { key: Key, mods: Mods },
    /// Quit chosen in the system overlay: save and return from main within
    /// `grace_ms`, else the game is force-quit.
    QuitRequest { grace_ms: i32 },
    /// The SD card was removed: files are gone; exit.
    CardRemoved,
    /// Overlay opened: stop game time; the next present blocks until Resumed.
    Paused,
    /// Overlay closed / resumed from suspend after `paused_us` microseconds.
    Resumed { paused_us: i64 },
    /// About to be frozen in RAM: flush saves now (it may never resume).
    Suspending,
    /// Anything else (pads, mouse, devices, shell events), raw.
    Other(ffi::pin_event),
}

impl Event {
    pub fn from_raw(e: &ffi::pin_event) -> Event {
        let mods = Mods(e.mods);
        match e.type_ {
            ffi::PIN_EV_KEY_DOWN => Event::KeyDown { key: Key(e.code as u8), repeat: e.value, mods },
            ffi::PIN_EV_KEY_UP => Event::KeyUp { key: Key(e.code as u8), mods },
            ffi::PIN_EV_QUIT_REQUEST => Event::QuitRequest { grace_ms: e.value },
            ffi::PIN_EV_CARD_REMOVED => Event::CardRemoved,
            ffi::PIN_EV_PAUSED => Event::Paused,
            ffi::PIN_EV_RESUMED => Event::Resumed { paused_us: e.value as u32 as i64 },
            ffi::PIN_EV_SUSPENDING => Event::Suspending,
            _ => Event::Other(*e),
        }
    }
}

// ---- events of the current frame, captured through pin_input_event_hook ----
const MAX_EVENTS: usize = 128;

struct Frame {
    evs: [ffi::pin_event; MAX_EVENTS],
    n: usize,
    dropped: usize,
}
struct FrameCell(UnsafeCell<Frame>);
// One game thread; the hook only runs inside update().
unsafe impl Sync for FrameCell {}

static FRAME: FrameCell = FrameCell(UnsafeCell::new(Frame {
    evs: [ffi::pin_event { type_: 0, device: 0, code: 0, mods: 0, value: 0, value2: 0, time_us: 0 };
        MAX_EVENTS],
    n: 0,
    dropped: 0,
}));

unsafe extern "C" fn hook(ev: *const ffi::pin_event) {
    let f = unsafe { &mut *FRAME.0.get() };
    if f.n < MAX_EVENTS {
        f.evs[f.n] = unsafe { *ev };
        f.n += 1;
    } else {
        f.dropped += 1;
    }
}

/// Drain the kernel's events for this frame (also lets the kernel do
/// housekeeping). Call once per frame, before reading input.
pub fn update() {
    unsafe {
        let f = &mut *FRAME.0.get();
        f.n = 0;
        f.dropped = 0;
        *core::ptr::addr_of_mut!(ffi::pin_input_event_hook) = Some(hook);
        ffi::pin_input_update();
    }
}

/// The events [`update`] drained this frame (up to 128; see [`dropped`]).
pub fn events() -> impl Iterator<Item = Event> {
    let f = unsafe { &*FRAME.0.get() };
    let n = f.n;
    (0..n).map(|i| Event::from_raw(unsafe { &(*FRAME.0.get()).evs[i] }))
}

/// Events [`update`] could not keep this frame (key state is still right).
pub fn dropped() -> usize {
    unsafe { (*FRAME.0.get()).dropped }
}

/// Raw alternative to [`update`]: take one queued event (also applied to the
/// key state). Don't mix with `update` in the same frame.
pub fn poll() -> Option<Event> {
    let mut e = ffi::pin_event::default();
    if unsafe { ffi::pin_input_poll(&mut e) } != 0 {
        Some(Event::from_raw(&e))
    } else {
        None
    }
}

/// Held now.
pub fn down(k: Key) -> bool {
    unsafe { ffi::pin_key_down(k.0 as i32) != 0 }
}
/// Went down since the previous [`update`].
pub fn pressed(k: Key) -> bool {
    unsafe { ffi::pin_key_pressed(k.0 as i32) != 0 }
}
/// Went up since the previous [`update`].
pub fn released(k: Key) -> bool {
    unsafe { ffi::pin_key_released(k.0 as i32) != 0 }
}
/// Either shift key held.
pub fn shift() -> bool {
    down(Key::LEFTSHIFT) || down(Key::RIGHTSHIFT)
}
/// Quit chosen in the overlay / card removed: save and return from main.
pub fn quit_requested() -> bool {
    unsafe { ffi::pin_quit_requested() != 0 }
}
/// Between Paused and Resumed (overlay open).
/// The next character typed, under the keyboard's layout (OS 7.2): the first
/// call turns text events on; `None` when none is queued or the kernel is
/// older (fall back to `Key::to_ascii` there). Not for Ctrl / Alt / GUI
/// chords nor control keys (read Enter, Backspace, arrows as keys).
pub fn text_next() -> Option<char> {
    let c = unsafe { ffi::pin_text_next() };
    if c > 0 { char::from_u32(c as u32) } else { None }
}

/// Re-read the held keys from the kernel; a key whose release was lost stops
/// being held. False on kernels without `input_keys`.
pub fn resync() -> bool { unsafe { ffi::pin_input_resync() == 0 } }

pub fn paused() -> bool {
    unsafe { ffi::pin_paused() != 0 }
}

/// Gamepads (slots 0..3). Buttons are `pinstant_sys::abi::PIN_PAD_*`, axes
/// `PIN_PAD_AXIS_*`. State comes from the events [`update`] drains.
pub mod pad {
    use pinstant_sys::libpin as ffi;
    /// A pad is in `slot`.
    pub fn connected(slot: i32) -> bool { unsafe { ffi::pin_pad_connected(slot) != 0 } }
    /// `button` held now.
    pub fn down(slot: i32, button: u16) -> bool { unsafe { ffi::pin_pad_down(slot, button as i32) != 0 } }
    /// `button` went down since the previous update.
    pub fn pressed(slot: i32, button: u16) -> bool { unsafe { ffi::pin_pad_pressed(slot, button as i32) != 0 } }
    /// `button` went up since the previous update.
    pub fn released(slot: i32, button: u16) -> bool { unsafe { ffi::pin_pad_released(slot, button as i32) != 0 } }
    /// Axis value (-32768..32767; triggers 0..32767): raw unless `deadzone` was set.
    pub fn axis(slot: i32, axis: u16) -> i32 { unsafe { ffi::pin_pad_axis(slot, axis as i32) } }
    /// OS 7.2: the OS applies a deadzone (rescaled to the full range) to this
    /// program's axes: `Some((stick, trigger))` 1..30000, 0 = defaults
    /// (8000 / 2000); `None` = raw. False on older kernels (axes stay raw).
    pub fn deadzone(dz: Option<(u16, u16)>) -> bool {
        let r = match dz { Some((s, t)) => unsafe { ffi::pin_pad_deadzone(s as i32, t as i32) }, None => unsafe { ffi::pin_pad_deadzone(-1, 0) } };
        r == 0
    }
    /// Kernel snapshot of a slot (None on kernels without `input_pad`).
    pub fn state(slot: i32) -> Option<pinstant_sys::abi::pin_pad_state> {
        let mut s = pinstant_sys::abi::pin_pad_state::default();
        if unsafe { ffi::pin_pad_get(slot, &mut s) } == 0 { Some(s) } else { None }
    }
}
