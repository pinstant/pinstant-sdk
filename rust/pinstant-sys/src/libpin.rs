//! libpin (the SDK's C runtime, `include/pinstant/pin*.h`) and the SDK libc
//! heap. These are linked into every game by `pin build`.
//!
//! SPDX-License-Identifier: MIT
//! Copyright (c) 2026 The Pinstant SDK authors

use crate::abi::*;
use core::ffi::{c_char, c_int, c_void};

/// `struct pin_fb` from pin_gfx.h: a double-buffered XRGB8888 framebuffer.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_fb {
    pub pixels: *mut u32,
    pub width: c_int,
    pub height: c_int,
    pub pitch: c_int, // in pixels
    pub filter: c_int,
    pub bo: [pin_bo; 2],
    pub cur: c_int,
}
const _: () = assert!(core::mem::size_of::<pin_fb>() == 96);

/// `PIN_RGB(r, g, b)`: opaque XRGB8888 colour.
#[inline]
pub const fn pin_rgb(r: u8, g: u8, b: u8) -> u32 {
    0xFF00_0000 | (r as u32) << 16 | (g as u32) << 8 | b as u32
}

pub type pin_save_list_fn =
    unsafe extern "C" fn(name: *const c_char, size: u64, is_dir: c_int, ctx: *mut c_void);

unsafe extern "C" {
    // ---- the raw kernel table (set by crt0 before pin_main) ----
    pub static mut __pin_abi: *const pin_abi;

    // ---- pin.h ----
    pub fn pin_boot_info() -> *const pin_boot;
    pub fn pin_game_id() -> *const c_char;
    pub fn pin_log_str(level: c_int, s: *const c_char);
    pub fn pin_exit(code: c_int) -> !;
    pub fn pin_time_us() -> u64;
    pub fn pin_time() -> f64;
    pub fn pin_sleep_us(us: u64);
    pub fn pin_utc(unix_us: *mut i64) -> c_int;
    pub fn pin_yield();
    pub fn pin_cache_clean(addr: *const c_void, len: usize);
    pub fn pin_cache_invalidate(addr: *mut c_void, len: usize);

    // ---- pin_input.h ----
    pub fn pin_input_update();
    pub fn pin_key_down(hid: c_int) -> c_int;
    pub fn pin_key_pressed(hid: c_int) -> c_int;
    pub fn pin_key_released(hid: c_int) -> c_int;
    pub fn pin_pad_connected(slot: c_int) -> c_int;
    pub fn pin_pad_down(slot: c_int, button: c_int) -> c_int;
    pub fn pin_pad_pressed(slot: c_int, button: c_int) -> c_int;
    pub fn pin_pad_released(slot: c_int, button: c_int) -> c_int;
    pub fn pin_pad_axis(slot: c_int, axis: c_int) -> c_int;
    // OS 7.2 (pin_input.h): text under the keyboard's layout, pad deadzone, resync
    pub fn pin_text_next() -> c_int;
    pub fn pin_text_enable(on: c_int) -> c_int;
    pub fn pin_pad_deadzone(stick: c_int, trigger: c_int) -> c_int;
    pub fn pin_input_resync() -> c_int;
    pub fn pin_input_keys_held(state: *mut u8) -> c_int;
    pub fn pin_pad_get(slot: c_int, out: *mut crate::abi::pin_pad_state) -> c_int;
    pub fn pin_quit_requested() -> c_int;
    pub fn pin_paused() -> c_int;

    // ---- pin_lifecycle.h ----
    pub fn pin_request_quit() -> c_int;
    pub fn pin_request_suspend() -> c_int;
    pub fn pin_can_request_quit() -> c_int;
    pub fn pin_can_request_suspend() -> c_int;
    pub fn pin_save_requested() -> c_int;
    pub fn pin_suspending() -> c_int;
    pub fn pin_loading(ms: u32) -> c_int;
    pub fn pin_input_poll(ev: *mut pin_event) -> c_int;
    pub fn pin_key_to_ascii(hid: c_int, shift: c_int) -> c_int;
    pub static mut pin_input_event_hook: Option<unsafe extern "C" fn(ev: *const pin_event)>;

    // ---- pin_save.h ----
    pub fn pin_save_write(path: *const c_char, data: *const c_void, len: usize) -> c_int;
    pub fn pin_save_read(path: *const c_char, buf: *mut c_void, cap: usize) -> i64;
    pub fn pin_save_load(path: *const c_char, len: *mut usize) -> *mut c_void;
    pub fn pin_save_exists(path: *const c_char) -> c_int;
    pub fn pin_save_delete(path: *const c_char) -> c_int;
    pub fn pin_save_list(dir: *const c_char, f: Option<pin_save_list_fn>, ctx: *mut c_void) -> c_int;
    pub fn pin_save_free_bytes() -> i64;
    pub fn pin_game_load(path: *const c_char, len: *mut usize) -> *mut c_void;

    // ---- pin_engine.h (engines, overlay tab, save states) ----
    pub fn pin_engine_launch() -> *const pin_engine_launch;
    pub fn pin_is_engine() -> c_int;
    pub fn pin_engine_format() -> *const c_char;
    pub fn pin_engine_game_id() -> *const c_char;
    pub fn pin_engine_content_count() -> c_int;
    pub fn pin_engine_content(i: c_int) -> *const c_char;
    pub fn pin_engine_manifest() -> *const c_char;
    pub fn pin_engine_manifest_str(key: *const c_char, out: *mut c_char, cap: usize) -> c_int;
    pub fn pin_engine_data_load(path: *const c_char, len: *mut usize) -> *mut c_void;
    pub fn pin_engine_settings_write(path: *const c_char, data: *const c_void, len: usize) -> c_int;
    pub fn pin_engine_settings_load(path: *const c_char, len: *mut usize) -> *mut c_void;
    pub fn pin_overlay_set(title: *const c_char, items: *const pin_overlay_item, count: u32) -> c_int;
    pub fn pin_overlay_update(item: *const pin_overlay_item) -> c_int;
    pub fn pin_overlay_slot_image(
        item_id: u32,
        slot: u32,
        xrgb8888: *const c_void,
        w: u32,
        h: u32,
        stride_bytes: u32,
    ) -> c_int;
    pub fn pin_overlay_clear() -> c_int;
    pub fn pin_overlay_next(ev: *mut pin_event) -> c_int;
    pub fn pin_state_write(
        slot: c_int,
        data: *const c_void,
        len: usize,
        thumb_xrgb: *const c_void,
        tw: u32,
        th: u32,
    ) -> c_int;
    pub fn pin_state_load(slot: c_int, len: *mut usize) -> *mut c_void;
    pub fn pin_state_exists(slot: c_int) -> c_int;
    pub fn pin_state_delete(slot: c_int) -> c_int;
    pub fn pin_state_show_thumb(item_id: u32, slot: c_int) -> c_int;

    // ---- pin_gfx.h ----
    pub fn pin_fb_init(fb: *mut pin_fb, width: c_int, height: c_int) -> c_int;
    pub fn pin_fb_free(fb: *mut pin_fb);
    pub fn pin_fb_present(fb: *mut pin_fb);
    pub fn pin_fb_clear(fb: *mut pin_fb, color: u32);
    pub fn pin_fb_rect(fb: *mut pin_fb, x: c_int, y: c_int, w: c_int, h: c_int, color: u32);
    pub fn pin_fb_pixel(fb: *mut pin_fb, x: c_int, y: c_int, color: u32);
    pub fn pin_fb_text(fb: *mut pin_fb, x: c_int, y: c_int, scale: c_int, color: u32, s: *const c_char) -> c_int;
    pub fn pin_screen_size(w: *mut c_int, h: *mut c_int);

    // ---- SDK libc heap (malloc returns 16-byte aligned blocks) ----
    pub fn malloc(n: usize) -> *mut c_void;
    pub fn calloc(n: usize, m: usize) -> *mut c_void;
    pub fn realloc(p: *mut c_void, n: usize) -> *mut c_void;
    pub fn free(p: *mut c_void);
    pub fn libc_heap_used() -> usize;
    pub fn libc_heap_size() -> usize;
}

/// Alignment every `malloc` block has.
pub const MALLOC_ALIGN: usize = 16;

// HID keyboard usages (pin_input.h).
pub const PIN_KEY_A: c_int = 0x04;
pub const PIN_KEY_B: c_int = 0x05;
pub const PIN_KEY_C: c_int = 0x06;
pub const PIN_KEY_D: c_int = 0x07;
pub const PIN_KEY_E: c_int = 0x08;
pub const PIN_KEY_F: c_int = 0x09;
pub const PIN_KEY_G: c_int = 0x0A;
pub const PIN_KEY_H: c_int = 0x0B;
pub const PIN_KEY_I: c_int = 0x0C;
pub const PIN_KEY_J: c_int = 0x0D;
pub const PIN_KEY_K: c_int = 0x0E;
pub const PIN_KEY_L: c_int = 0x0F;
pub const PIN_KEY_M: c_int = 0x10;
pub const PIN_KEY_N: c_int = 0x11;
pub const PIN_KEY_O: c_int = 0x12;
pub const PIN_KEY_P: c_int = 0x13;
pub const PIN_KEY_Q: c_int = 0x14;
pub const PIN_KEY_R: c_int = 0x15;
pub const PIN_KEY_S: c_int = 0x16;
pub const PIN_KEY_T: c_int = 0x17;
pub const PIN_KEY_U: c_int = 0x18;
pub const PIN_KEY_V: c_int = 0x19;
pub const PIN_KEY_W: c_int = 0x1A;
pub const PIN_KEY_X: c_int = 0x1B;
pub const PIN_KEY_Y: c_int = 0x1C;
pub const PIN_KEY_Z: c_int = 0x1D;
pub const PIN_KEY_1: c_int = 0x1E;
pub const PIN_KEY_2: c_int = 0x1F;
pub const PIN_KEY_3: c_int = 0x20;
pub const PIN_KEY_4: c_int = 0x21;
pub const PIN_KEY_5: c_int = 0x22;
pub const PIN_KEY_6: c_int = 0x23;
pub const PIN_KEY_7: c_int = 0x24;
pub const PIN_KEY_8: c_int = 0x25;
pub const PIN_KEY_9: c_int = 0x26;
pub const PIN_KEY_0: c_int = 0x27;
pub const PIN_KEY_ENTER: c_int = 0x28;
pub const PIN_KEY_ESCAPE: c_int = 0x29;
pub const PIN_KEY_BACKSPACE: c_int = 0x2A;
pub const PIN_KEY_TAB: c_int = 0x2B;
pub const PIN_KEY_SPACE: c_int = 0x2C;
pub const PIN_KEY_MINUS: c_int = 0x2D;
pub const PIN_KEY_EQUAL: c_int = 0x2E;
pub const PIN_KEY_LEFTBRACE: c_int = 0x2F;
pub const PIN_KEY_RIGHTBRACE: c_int = 0x30;
pub const PIN_KEY_BACKSLASH: c_int = 0x31;
pub const PIN_KEY_SEMICOLON: c_int = 0x33;
pub const PIN_KEY_APOSTROPHE: c_int = 0x34;
pub const PIN_KEY_GRAVE: c_int = 0x35;
pub const PIN_KEY_COMMA: c_int = 0x36;
pub const PIN_KEY_DOT: c_int = 0x37;
pub const PIN_KEY_SLASH: c_int = 0x38;
pub const PIN_KEY_CAPSLOCK: c_int = 0x39;
pub const PIN_KEY_F1: c_int = 0x3A;
pub const PIN_KEY_F2: c_int = 0x3B;
pub const PIN_KEY_F3: c_int = 0x3C;
pub const PIN_KEY_F4: c_int = 0x3D;
pub const PIN_KEY_F5: c_int = 0x3E;
pub const PIN_KEY_F6: c_int = 0x3F;
pub const PIN_KEY_F7: c_int = 0x40;
pub const PIN_KEY_F8: c_int = 0x41;
pub const PIN_KEY_F9: c_int = 0x42;
pub const PIN_KEY_F10: c_int = 0x43;
pub const PIN_KEY_F11: c_int = 0x44;
pub const PIN_KEY_F12: c_int = 0x45;
pub const PIN_KEY_PRINTSCREEN: c_int = 0x46;
pub const PIN_KEY_SCROLLLOCK: c_int = 0x47;
pub const PIN_KEY_PAUSE: c_int = 0x48;
pub const PIN_KEY_INSERT: c_int = 0x49;
pub const PIN_KEY_HOME: c_int = 0x4A;
pub const PIN_KEY_PAGEUP: c_int = 0x4B;
pub const PIN_KEY_DELETE: c_int = 0x4C;
pub const PIN_KEY_END: c_int = 0x4D;
pub const PIN_KEY_PAGEDOWN: c_int = 0x4E;
pub const PIN_KEY_RIGHT: c_int = 0x4F;
pub const PIN_KEY_LEFT: c_int = 0x50;
pub const PIN_KEY_DOWN: c_int = 0x51;
pub const PIN_KEY_UP: c_int = 0x52;
pub const PIN_KEY_KP_ENTER: c_int = 0x58;
pub const PIN_KEY_LEFTCTRL: c_int = 0xE0;
pub const PIN_KEY_LEFTSHIFT: c_int = 0xE1;
pub const PIN_KEY_LEFTALT: c_int = 0xE2;
pub const PIN_KEY_LEFTGUI: c_int = 0xE3;
pub const PIN_KEY_RIGHTCTRL: c_int = 0xE4;
pub const PIN_KEY_RIGHTSHIFT: c_int = 0xE5;
pub const PIN_KEY_RIGHTALT: c_int = 0xE6;
pub const PIN_KEY_RIGHTGUI: c_int = 0xE7;
