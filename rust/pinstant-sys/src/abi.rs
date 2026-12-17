//! `pin_abi.h` - the Pinstant kernel ABI, transcribed by hand.
//!
//! Keep this file in step with `include/pinstant/pin_abi.h`: same struct
//! layouts (sizes are asserted at the bottom, like the C `_Static_assert`s),
//! same constants, and the function table in exactly the same order.
//!
//! SPDX-License-Identifier: MIT
//! Copyright (c) 2026 The Pinstant SDK authors

use core::ffi::{c_char, c_int, c_void};

pub const PIN_ABI_MAJOR: u32 = 1;
pub const PIN_ABI_MINOR: u32 = 0;

// ------------------------------------------------------------------ errors
pub const PIN_OK: i32 = 0;
pub const PIN_E_INVAL: i32 = -1;
pub const PIN_E_NOSYS: i32 = -2;
pub const PIN_E_NOMEM: i32 = -3;
pub const PIN_E_NOENT: i32 = -4;
pub const PIN_E_EXIST: i32 = -5;
pub const PIN_E_ACCES: i32 = -6;
pub const PIN_E_IO: i32 = -7;
pub const PIN_E_NOSPC: i32 = -8;
pub const PIN_E_BADF: i32 = -9;
pub const PIN_E_TIMEDOUT: i32 = -10;
pub const PIN_E_BUSY: i32 = -11;
pub const PIN_E_GPU_HUNG: i32 = -12;
pub const PIN_E_NOTDIR: i32 = -13;
pub const PIN_E_ISDIR: i32 = -14;
pub const PIN_E_NAMETOOLONG: i32 = -15;
pub const PIN_E_GONE: i32 = -16;
pub const PIN_E_AGAIN: i32 = -17;
pub const PIN_E_NOTCONN: i32 = -18;
pub const PIN_E_REFUSED: i32 = -19;
pub const PIN_E_RESET: i32 = -20;
pub const PIN_E_EOF: i32 = -21;
pub const PIN_E_NOTFOUND: i32 = -22;
/// rc9: not supported for this kind of program.
pub const PIN_E_NOTSUP: i32 = -23;
/// rc9: the game held in RAM can't be suspended (see PIN_LAUNCH_F_QUIT_OK).
pub const PIN_E_NOSUSPEND: i32 = -24;
/// Reserved (audio v2): another program owns the music stream.
pub const PIN_E_MUSIC_OWNED: i32 = -25;

// ------------------------------------------------------------------ ELF note
pub const PIN_NOTE_NAME: &[u8; 9] = b"Pinstant\0";
pub const PIN_NOTE_TYPE_ABI: u32 = 1;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_elf_note_desc {
    pub abi_major: u32,
    pub abi_min_size: u32,
    pub stack_size: u32,
    pub flags: u32,
    pub sdk_version: [c_char; 16],
}

// ------------------------------------------------------------------ boot
pub const PIN_BOOT_MAGIC: u32 = 0x544F_4F42;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_boot {
    pub magic: u32,
    pub size: u32,
    pub abi_major_min: u32,
    pub abi_major_max: u32,
    pub get_abi: Option<unsafe extern "C" fn(major: u32, min_size: u32) -> *const pin_abi>,
    pub argc: i32,
    pub _pad0: u32,
    pub argv: *mut *mut c_char,
    pub game_id: *const c_char,
    pub game_version: u32,
    pub app_type: u32,
    pub launch_reason: u32,
    pub last_exit_code: i32,
    pub last_app_id: *const c_char,
    pub permissions: u64,
    /// rc3: engines (PLATFORM_PLAN.md 6d). Non-NULL when `app_type ==
    /// PIN_APP_ENGINE` and the engine was started to run a game.
    pub engine: *const pin_engine_launch,
    pub _reserved: [u64; 5],
}
pub const PIN_APP_GAME: u32 = 0;
pub const PIN_APP_SHELL: u32 = 1;
pub const PIN_APP_ENGINE: u32 = 2;
/// rc7: manifest "type": "app" (not a game; may request "net").
pub const PIN_APP_APP: u32 = 3;
pub const PIN_LAUNCH_NORMAL: u32 = 0;
pub const PIN_LAUNCH_APP_EXITED: u32 = 1;
pub const PIN_LAUNCH_APP_CRASHED: u32 = 2;
pub const PIN_LAUNCH_RECOVERY: u32 = 3;
pub const PIN_LAUNCH_APP_SUSPENDED: u32 = 4;
/// rc7: started to continue a state-tier suspend (read it with suspend_read).
pub const PIN_LAUNCH_RESUME: u32 = 5;
/// rc7: a screensaver started over the idle dashboard (docs/screensavers.md).
pub const PIN_LAUNCH_SCREENSAVER: u32 = 6;
/// rc8: a modal app.
pub const PIN_LAUNCH_MODAL: u32 = 7;
/// rc8: a microapp opened from the mini-dash.
pub const PIN_LAUNCH_MICRO: u32 = 8;
/// rc8: the background instance of a microapp (micro_background).
pub const PIN_LAUNCH_BACKGROUND: u32 = 9;

/// rc3: what the kernel tells an engine about the game it was started for
/// (kernel memory, read-only, valid until exit). See pin_abi.h.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_engine_launch {
    pub size: u32,
    pub format_api: u32,
    pub format: *const c_char,
    pub game_id: *const c_char,
    pub game_version: u32,
    pub content_count: u32,
    pub content: *const *const c_char,
    pub manifest_json: *const c_char,
    pub manifest_len: u32,
    pub flags: u32,
    pub _reserved: [u64; 4],
}

// ------------------------------------------------------------------ sys
pub const PIN_LOG_DEBUG: c_int = 0;
pub const PIN_LOG_INFO: c_int = 1;
pub const PIN_LOG_WARN: c_int = 2;
pub const PIN_LOG_ERROR: c_int = 3;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_sys_info {
    pub size: u32,
    pub abi_major: u32,
    pub abi_minor: u32,
    pub cpu_count: u32,
    pub cpu_hz: u64,
    pub ram_bytes: u64,
    pub board: [c_char; 32],
    pub kernel_version: [c_char; 32],
    pub language: [c_char; 8],
    pub flags: u32,
    pub _pad: u32,
    pub _reserved: [u64; 4],
}
pub const PIN_SYS_ONLINE: u32 = 1 << 0;
pub const PIN_SYS_SIGNED_IN: u32 = 1 << 1;
pub const PIN_SYS_DEV: u32 = 1 << 2;

// ------------------------------------------------------------------ memory
pub const PIN_MEM_HEAP: u32 = 0;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_mem_region {
    pub base: u64,
    pub size: u64,
    pub flags: u32,
    pub _pad: u32,
}
pub const PIN_MEM_CACHED: u32 = 1 << 0;

// ------------------------------------------------------------------ GPU (V3D 4.2)
pub const PIN_V3D_PARAM_V3D_UIFCFG: u32 = 0;
pub const PIN_V3D_PARAM_V3D_HUB_IDENT1: u32 = 1;
pub const PIN_V3D_PARAM_V3D_HUB_IDENT2: u32 = 2;
pub const PIN_V3D_PARAM_V3D_HUB_IDENT3: u32 = 3;
pub const PIN_V3D_PARAM_V3D_CORE0_IDENT0: u32 = 4;
pub const PIN_V3D_PARAM_V3D_CORE0_IDENT1: u32 = 5;
pub const PIN_V3D_PARAM_V3D_CORE0_IDENT2: u32 = 6;
pub const PIN_V3D_PARAM_SUPPORTS_TFU: u32 = 7;
pub const PIN_V3D_PARAM_SUPPORTS_CSD: u32 = 8;
pub const PIN_V3D_PARAM_SUPPORTS_CACHE_FLUSH: u32 = 9;
pub const PIN_V3D_PARAM_SUPPORTS_PERFMON: u32 = 10;
pub const PIN_V3D_PARAM_SUPPORTS_MULTISYNC_EXT: u32 = 11;
pub const PIN_V3D_PARAM_SUPPORTS_CPU_QUEUE: u32 = 12;
pub const PIN_V3D_PARAM_MAX_PERF_COUNTERS: u32 = 13;
pub const PIN_V3D_PARAM_POOL_SIZE: u32 = 0x1000;
pub const PIN_V3D_PARAM_POOL_USED: u32 = 0x1001;
pub const PIN_V3D_PARAM_UP: u32 = 0x1002;

pub const PIN_BO_CACHED: u32 = 1 << 0;
pub const PIN_BO_SCANOUT: u32 = 1 << 1;
/// rc7: contents need not survive a suspend to disk (restored as zero).
pub const PIN_BO_VOLATILE: u32 = 1 << 2;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_bo {
    pub handle: u32,
    pub offset: u32,
    pub size: u64,
    pub map: *mut c_void,
    pub flags: u32,
    pub _pad: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_v3d_submit_cl {
    pub bcl_start: u32,
    pub bcl_end: u32,
    pub rcl_start: u32,
    pub rcl_end: u32,
    pub in_sync_bcl: u32,
    pub in_sync_rcl: u32,
    pub out_sync: u32,
    pub qma: u32,
    pub qms: u32,
    pub qts: u32,
    pub bo_handles: u64,
    pub bo_handle_count: u32,
    pub flags: u32,
    pub perfmon_id: u32,
    pub pad: u32,
    pub extensions: u64,
}
pub const PIN_V3D_SUBMIT_CL_USE_SYNCOBJ_FOR_OUT: u32 = 1 << 0;
pub const PIN_V3D_SUBMIT_EXTENSION: u32 = 1 << 1;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_v3d_submit_tfu {
    pub icfg: u32,
    pub iia: u32,
    pub iis: u32,
    pub ica: u32,
    pub iua: u32,
    pub ioa: u32,
    pub ios: u32,
    pub coef: [u32; 4],
    pub bo_handles: [u32; 4],
    pub in_sync: u32,
    pub out_sync: u32,
    pub flags: u32,
    pub extensions: u64,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_v3d_submit_csd {
    pub cfg: [u32; 7],
    pub coef: [u32; 4],
    pub _pad0: u32,
    pub bo_handles: u64,
    pub bo_handle_count: u32,
    pub in_sync: u32,
    pub out_sync: u32,
    pub perfmon_id: u32,
    pub extensions: u64,
    pub flags: u32,
    pub pad: u32,
}

// ------------------------------------------------------------------ display
pub const PIN_FMT_XRGB8888: u32 = 1;
pub const PIN_FMT_ARGB8888: u32 = 2;
pub const PIN_FMT_RGB565: u32 = 3;
pub const PIN_FMT_XBGR8888: u32 = 4;
pub const PIN_FMT_ABGR8888: u32 = 5;

pub const PIN_FILTER_DEFAULT: u32 = 0;
pub const PIN_FILTER_NEAREST: u32 = 1;
pub const PIN_FILTER_SMOOTH: u32 = 2;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_display_info {
    pub size: u32,
    pub width: u32,
    pub height: u32,
    pub refresh_mhz: u32,
    pub max_planes: u32,
    pub formats: u32,
    pub max_src_width: u32,
    pub max_src_height: u32,
    pub pitch_align: u32,
    pub addr_align: u32,
    pub _reserved: [u64; 4],
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_plane {
    pub bo_handle: u32,
    pub bo_offset: u32,
    pub format: u32,
    pub pitch: u32,
    pub src_w: u32,
    pub src_h: u32,
    pub dst_x: i32,
    pub dst_y: i32,
    pub dst_w: u32,
    pub dst_h: u32,
    pub alpha: u32,
    pub filter: u32,
    pub flags: u32,
    pub _pad: u32,
}
pub const PIN_COMMIT_WAIT: u32 = 1 << 0;

// ------------------------------------------------------------------ events/input
pub const PIN_EV_NONE: u16 = 0;
pub const PIN_EV_KEY_DOWN: u16 = 1;
pub const PIN_EV_KEY_UP: u16 = 2;
pub const PIN_EV_PAD_BUTTON: u16 = 3;
pub const PIN_EV_PAD_AXIS: u16 = 4;
pub const PIN_EV_MOUSE_MOVE: u16 = 5;
pub const PIN_EV_MOUSE_BUTTON: u16 = 6;
/// value = vertical clicks (+ = away from the player), value2 = horizontal.
pub const PIN_EV_MOUSE_WHEEL: u16 = 7;
/// OS 7.2, opt-in (input::text_next): code = HID usage, value = Unicode code
/// point under the keyboard's layout, value2 = repeat count.
pub const PIN_EV_TEXT: u16 = 8;
/// device = id (pads: slot + 1, code = PIN_PAD_KIND_*), value = PIN_DEV_SOURCE_*.
pub const PIN_EV_DEVICE_ADDED: u16 = 16;
pub const PIN_DEV_SOURCE_USB: u16 = 0;
/// Created by a program with "input.inject" (streaming, remote play).
pub const PIN_DEV_SOURCE_VIRTUAL: u16 = 1;
pub const PIN_DEV_SOURCE_BLUETOOTH: u16 = 2;
pub const PIN_EV_DEVICE_REMOVED: u16 = 17;
pub const PIN_EV_QUIT_REQUEST: u16 = 32;
pub const PIN_EV_CARD_REMOVED: u16 = 33;
pub const PIN_EV_PAUSED: u16 = 34;
pub const PIN_EV_RESUMED: u16 = 35;
pub const PIN_EV_SUSPENDING: u16 = 36;
pub const PIN_EV_OVERLAY_ACTIVATE: u16 = 37;
pub const PIN_EV_OVERLAY_CHANGE: u16 = 38;
// rc7: suspend to disk
pub const PIN_EV_SUSPEND_SAVE: u16 = 39;
pub const PIN_EV_RESTORED: u16 = 40;
/// rc8, shells: the player followed a toast's link; call route_take.
pub const PIN_EV_OPEN_ROUTE: u16 = 41;
pub const PIN_RESTORE_OTHER_CONSOLE: u32 = 1 << 0;
pub const PIN_RESTORE_DEVICES_CHANGED: u32 = 1 << 1;
pub const PIN_RESTORE_HANDLES_RESET: u32 = 1 << 2;
pub const PIN_RESTORE_SAVES_CHANGED: u32 = 1 << 3;
pub const PIN_EV_SESSION_FIRST: u16 = 64;
pub const PIN_EV_SESSION_LAST: u16 = 79;
pub const PIN_EV_CARD_CHANGED: u16 = 48;
pub const PIN_EV_NET_CHANGED: u16 = 49;
pub const PIN_EV_JOB_DONE: u16 = 50;

pub const PIN_MOD_CTRL: u16 = 1 << 0;
pub const PIN_MOD_SHIFT: u16 = 1 << 1;
pub const PIN_MOD_ALT: u16 = 1 << 2;
pub const PIN_MOD_GUI: u16 = 1 << 3;

// ------------------------------------------------------------------ overlay tab (rc3)
pub const PIN_OVI_BUTTON: u16 = 1;
pub const PIN_OVI_TOGGLE: u16 = 2;
pub const PIN_OVI_CHOICE: u16 = 3;
pub const PIN_OVI_SLIDER: u16 = 4;
pub const PIN_OVI_INFO: u16 = 5;
pub const PIN_OVI_SLOTS: u16 = 6;
pub const PIN_OVI_HEADER: u16 = 7;

pub const PIN_OVF_DISABLED: u16 = 1 << 0;
pub const PIN_OVF_HIDDEN: u16 = 1 << 1;
pub const PIN_OVF_RESUMES: u16 = 1 << 2;
pub const PIN_OVF_CONFIRM: u16 = 1 << 3;

pub const PIN_OVSLOT_SAVE: i32 = 1;
pub const PIN_OVSLOT_LOAD: i32 = 2;
pub const PIN_OVSLOT_DELETE: i32 = 3;

pub const PIN_OVERLAY_MAX_ITEMS: usize = 32;

// Gamepads (rc4): PIN_EV_PAD_* code values, pin_event.device = slot + 1.
pub const PIN_PAD_A: u16 = 0;
pub const PIN_PAD_B: u16 = 1;
pub const PIN_PAD_X: u16 = 2;
pub const PIN_PAD_Y: u16 = 3;
pub const PIN_PAD_LB: u16 = 4;
pub const PIN_PAD_RB: u16 = 5;
pub const PIN_PAD_BACK: u16 = 6;
pub const PIN_PAD_START: u16 = 7;
pub const PIN_PAD_LS: u16 = 8;
pub const PIN_PAD_RS: u16 = 9;
pub const PIN_PAD_UP: u16 = 10;
pub const PIN_PAD_DOWN: u16 = 11;
pub const PIN_PAD_LEFT: u16 = 12;
pub const PIN_PAD_RIGHT: u16 = 13;
pub const PIN_PAD_LT: u16 = 14;
pub const PIN_PAD_RT: u16 = 15;
pub const PIN_PAD_MISC: u16 = 16;
pub const PIN_PAD_GUIDE: u16 = 17;
pub const PIN_PAD_AXIS_LX: u16 = 0;
pub const PIN_PAD_AXIS_LY: u16 = 1;
pub const PIN_PAD_AXIS_RX: u16 = 2;
pub const PIN_PAD_AXIS_RY: u16 = 3;
pub const PIN_PAD_AXIS_LT: u16 = 4;
pub const PIN_PAD_AXIS_RT: u16 = 5;
pub const PIN_PAD_AXES: usize = 6;
pub const PIN_PAD_KIND_NONE: u16 = 0;
pub const PIN_PAD_KIND_GENERIC: u16 = 1;
/// rc7: input_last_device() results.
pub const PIN_INPUT_KEYBOARD: c_int = 0;
pub const PIN_INPUT_PAD: c_int = 1;
pub const PIN_PAD_KIND_XBOX360: u16 = 2;
pub const PIN_PAD_KIND_XBOXONE: u16 = 3;
pub const PIN_PAD_KIND_PS4: u16 = 4;
pub const PIN_PAD_KIND_PS5: u16 = 5;
pub const PIN_PAD_KIND_SWITCH: u16 = 6;
pub const PIN_PAD_SLOTS: u32 = 4;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_pad_state {
    pub buttons: u32,
    pub axis: [i16; PIN_PAD_AXES],
    pub kind: u16,
    pub vid: u16,
    pub pid: u16,
    /// PIN_DEV_SOURCE_* (0 for an empty slot).
    pub source: u16,
    pub _pad: [u16; 4],
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_overlay_item {
    pub id: u32,
    pub kind: u16,
    pub flags: u16,
    pub value: i32,
    pub min: i32,
    pub max: i32,
    pub step: i32,
    pub label: *const c_char,
    pub text: *const c_char,
    pub _reserved: [u64; 2],
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct pin_event {
    pub type_: u16,
    pub device: u16,
    pub code: u16,
    pub mods: u16,
    pub value: i32,
    pub value2: i32,
    pub time_us: u64,
}

// ------------------------------------------------------------------ files
pub const PIN_ROOT_GAME: u32 = 0;
pub const PIN_ROOT_SAVE: u32 = 1;
pub const PIN_ROOT_CARD: u32 = 2;
pub const PIN_ROOT_APPS: u32 = 3;
pub const PIN_ROOT_SAVES: u32 = 4;
pub const PIN_ROOT_ENGINE: u32 = 5;
pub const PIN_ROOT_ENGINE_SAVE: u32 = 6;
/// rc5: the system drive's /system/ folder ("system"; "net"/"saves.all": only stores.json).
pub const PIN_ROOT_SYSTEM: u32 = 7;
/// rc7: the program's own folder on the system drive, never synced.
pub const PIN_ROOT_LOCAL: u32 = 8;

pub const PIN_O_READ: u32 = 1 << 0;
pub const PIN_O_WRITE: u32 = 1 << 1;
pub const PIN_O_CREATE: u32 = 1 << 2;
pub const PIN_O_TRUNC: u32 = 1 << 3;
pub const PIN_O_EXCL: u32 = 1 << 4;
pub const PIN_O_APPEND: u32 = 1 << 5;
pub const PIN_O_DIRECTORY: u32 = 1 << 6;

pub const PIN_SEEK_SET: c_int = 0;
pub const PIN_SEEK_CUR: c_int = 1;
pub const PIN_SEEK_END: c_int = 2;

pub const PIN_FT_FILE: u32 = 1;
pub const PIN_FT_DIR: u32 = 2;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_stat {
    pub size: u64,
    pub mtime_us: i64,
    pub type_: u32,
    pub _pad: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_dirent {
    pub name: [c_char; 256],
    pub size: u64,
    pub mtime_us: i64,
    pub type_: u32,
    pub _pad: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_fs_info {
    pub total_bytes: u64,
    pub free_bytes: u64,
    pub flags: u32,
    pub _pad: u32,
}
pub const PIN_FS_READONLY: u32 = 1 << 0;

// ------------------------------------------------------------------ time
pub const PIN_TIME_UNKNOWN: c_int = 0;
pub const PIN_TIME_ESTIMATED: c_int = 1;
pub const PIN_TIME_SYNCED: c_int = 2;

// ------------------------------------------------------------------ audio
pub const PIN_AUDIO_S16: u32 = 1;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_audio_config {
    pub rate: u32,
    pub channels: u32,
    pub format: u32,
    pub buffer_frames: u32,
}

// ------------------------------------------------------------------ shell / privileged
pub const PIN_PERM_STORAGE_ALL: u64 = 1 << 0;
pub const PIN_PERM_APPS_MANAGE: u64 = 1 << 1;
pub const PIN_PERM_NET: u64 = 1 << 2;
pub const PIN_PERM_SAVES_ALL: u64 = 1 << 3;
pub const PIN_PERM_SYSTEM: u64 = 1 << 4;
/// "input.inject": vinput_* (store admin approval only; never for games).
pub const PIN_PERM_INPUT_INJECT: u64 = 1 << 5;

pub const PIN_CARD_NONE: u32 = 0;
pub const PIN_CARD_BUSY: u32 = 1;
pub const PIN_CARD_UNREADABLE: u32 = 2;
pub const PIN_CARD_FOREIGN: u32 = 3;
pub const PIN_CARD_READY: u32 = 4;
pub const PIN_CARD_NEWER: u32 = 5;
pub const PIN_CARD_ERROR: u32 = 6;

pub const PIN_CARDFS_NONE: u32 = 0;
pub const PIN_CARDFS_FAT32: u32 = 3;
pub const PIN_CARDFS_EXFAT: u32 = 4;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_card_info {
    pub size: u32,
    pub state: u32,
    pub fs: u32,
    pub read_only: u32,
    pub size_bytes: u64,
    pub free_bytes: u64,
    pub generation: u32,
    pub progress: i32,
    pub format: i32,
    pub _pad: u32,
    pub label: [c_char; 24],
    pub volume_id: [c_char; 40],
    pub error: [c_char; 64],
    pub busy_text: [c_char; 48],
    pub _reserved: [u64; 4],
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_app_entry {
    pub id: [c_char; 65],
    pub type_: u8,
    pub playable: u8,
    pub _pad: [u8; 5],
    pub version: u32,
    pub sdk_api: u32,
    pub permissions: u64,
    pub _reserved: [u64; 2],
}
pub const PIN_LAUNCH_F_NONE: u32 = 0;
/// rc9: the player agreed to quit the game that can't be suspended.
pub const PIN_LAUNCH_F_QUIT_OK: u32 = 1;
/// rc9 sys_request_quit / sys_request_suspend flags: only say whether it would be accepted now.
pub const PIN_REQUEST_CHECK: u32 = 1 << 0;

// ------------------------------------------------------------------ theme and toasts (rc8)
pub const PIN_THEME_DARK: u32 = 0;
pub const PIN_THEME_LIGHT: u32 = 1;
pub const PIN_TC_BG: usize = 0;
pub const PIN_TC_SURFACE: usize = 1;
pub const PIN_TC_RAISED: usize = 2;
pub const PIN_TC_LINE: usize = 3;
pub const PIN_TC_TEXT: usize = 4;
pub const PIN_TC_TEXT_DIM: usize = 5;
pub const PIN_TC_ACCENT: usize = 6;
pub const PIN_TC_ACCENT_HI: usize = 7;
pub const PIN_TC_ACCENT_LO: usize = 8;
pub const PIN_TC_ON_ACCENT: usize = 9;
pub const PIN_TC_SUCCESS: usize = 10;
pub const PIN_TC_WARNING: usize = 11;
pub const PIN_TC_ERROR: usize = 12;
pub const PIN_TC_INFO: usize = 13;
pub const PIN_TC_SCRIM: usize = 14;
pub const PIN_TC_FOCUS_GAP: usize = 15;
pub const PIN_TC_COUNT: usize = 16;
pub const PIN_THEME_REDUCE_MOTION: u32 = 1 << 0;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_theme {
    pub size: u32,
    pub mode: u32,
    pub color: [u32; PIN_TC_COUNT],
    pub radius: u32,
    pub focus_ring: u32,
    pub text_scale: u32,
    pub flags: u32,
    pub font: [c_char; 32],
    pub _reserved: [u32; 2],
}

pub const PIN_TOAST_HIGH: u32 = 1 << 0;
pub const PIN_TOAST_NO_OPEN: u32 = 1 << 1;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_toast {
    pub size: u32,
    pub flags: u32,
    pub title: *const c_char,
    pub body: *const c_char,
    pub icon: *const u32,
    pub icon_w: u32,
    pub icon_h: u32,
    pub action_target: *const c_char,
    pub action_arg: *const c_char,
}

// ------------------------------------------------------------------ virtual input (entries 104..107)
pub const PIN_VDEV_KEYBOARD: u32 = 1;
pub const PIN_VDEV_MOUSE: u32 = 2;
pub const PIN_VDEV_PAD: u32 = 3;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_vdev_desc {
    pub size: u32,
    pub type_: u32,
    /// Pads: PIN_PAD_KIND_* (button hints follow it); 0 = Xbox One.
    pub pad_kind: u32,
    /// Pads: slot 0..3 wanted, -1 = first free.
    pub player: i32,
    /// Shown in the indicator, up to 31 bytes.
    pub name: *const c_char,
}

pub const PIN_VEV_KEY: u16 = 1;
pub const PIN_VEV_MOUSE_MOVE: u16 = 2;
pub const PIN_VEV_MOUSE_BUTTON: u16 = 3;
pub const PIN_VEV_MOUSE_WHEEL: u16 = 4;
pub const PIN_VEV_PAD_BUTTON: u16 = 5;
pub const PIN_VEV_PAD_AXIS: u16 = 6;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_vev {
    pub type_: u16,
    pub code: u16,
    pub value: i32,
    pub value2: i32,
}

// ------------------------------------------------------------------ the OS pointer (rc9, entries 112..115)
pub const PIN_POINTER_OFF: u32 = 0;
pub const PIN_POINTER_ON: u32 = 1;
pub const PIN_POINTER_HIDE_ON_PAD: u32 = 1 << 0;
pub const PIN_POINTER_HIDE_ON_KEY: u32 = 1 << 1;
pub const PIN_POINTER_NO_JELLY: u32 = 1 << 2;
pub const PIN_POINTER_PLAIN: u32 = 1 << 3;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_pointer_state {
    pub x: i32,
    pub y: i32,
    pub buttons: u32,
    pub visible: u32,
    pub _pad: [u32; 4],
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_pointer_config {
    pub size: u32,
    pub flags: u32,
    pub idle_hide_ms: u32,
    pub speed_pct: u32,
    pub height_px: u32,
    pub _pad: [u32; 3],
}

// ------------------------------------------------------------------ the HEVC decoder (rc9, entries 116..119)
pub const PIN_VDEC_HEVC: u32 = 1;
/// value = byte offset in bo_handle (the kernel adds the base).
pub const PIN_VDEC_REG_ADDR: u32 = 1 << 0;
/// value = a stride in bytes (written as (len + 63) >> 6); the kernel uses it
/// to bound the address register it pairs with.
pub const PIN_VDEC_REG_LEN: u32 = 1 << 1;
pub const PIN_FMT_NV12_SAND128: u32 = 6;
pub const PIN_PLANE_BT709: u32 = 1 << 0;
pub const PIN_PLANE_FULL_RANGE: u32 = 1 << 1;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_vdec_reloc {
    pub cmd_index: u32,
    pub bo_handle: u32,
    pub bo_offset: u32,
    pub _pad: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_vdec_reg {
    pub offset: u32,
    pub flags: u32,
    pub bo_handle: u32,
    pub _pad: u32,
    pub value: u64,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_vdec_job {
    pub size: u32,
    pub n_cmds: u32,
    pub cmds: u64,
    pub relocs: u64,
    pub n_relocs: u32,
    pub n_regs: u32,
    pub regs: u64,
    pub pic_height_ctbs: u32,
    pub timeout_us: u32,
}

// ------------------------------------------------------------------ UDP deep queues (rc9, entries 120..122)
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_udp_msg {
    pub buf: *mut c_void,
    pub cap: u32,
    pub len: u32,
    pub ip_be: u32,
    pub port: u16,
    pub flags: u16,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_udp_stats {
    pub rx_datagrams: u64,
    pub rx_bytes: u64,
    pub rx_dropped: u64,
    pub queued: u32,
    pub depth: u32,
    pub nic_rx_discards: u32,
    pub _pad: u32,
}

// ------------------------------------------------------------------ the AAC decoder (rc10, entries 123..126)
pub const PIN_AAC_FMT_F32: u32 = 0;
pub const PIN_AAC_FMT_S16: u32 = 1;
pub const PIN_AAC_MAX_ASC: u32 = 64;
pub const PIN_AAC_MAX_PACKET: u32 = 8192;
pub const PIN_AAC_MAX_SAMPLES: u32 = 2048;
pub const PIN_AAC_MAX_PCM_BYTES: u32 = PIN_AAC_MAX_SAMPLES * 2 * 4;
pub const PIN_AAC_MAX_DECODERS: i32 = 4;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_aac_info {
    pub sample_rate: u32,
    pub channels: u8,
    pub object_type: u8,
    pub sbr: u8,
    pub ps: u8,
    pub frame_samples: u32,
    pub _reserved: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_aac_frame {
    pub samples: u32,
    pub sample_rate: u32,
    pub channels: u8,
    pub error: u8,
    pub sbr: u8,
    pub ps: u8,
    pub _reserved: u32,
}

// ------------------------------------------------------------------ audio streams (rc11, entries 127..140)
pub const PIN_AUDIO_F32: u32 = 2;
pub const PIN_AUDIO_U8: u32 = 3;
/// rc11 stage 5: encoded streams (rate and channels 0; ring_bytes counts compressed bytes).
pub const PIN_AUDIO_ENC_MP3: u32 = 16;
pub const PIN_AUDIO_ENC_FLAC: u32 = 17;
pub const PIN_AUDIO_ENC_AAC: u32 = 18;
pub const PIN_AUDIO_ENC_VORBIS: u32 = 19;
pub const PIN_AUDIO_ENC_OPUS: u32 = 20;
pub const PIN_MARK_TRACK: u32 = 1;
pub const PIN_MARK_EVENT: u32 = 2;
pub type pin_sound_t = i32;
pub type pin_voice_t = i32;
pub const PIN_VOICE_PAUSED: u32 = 1 << 0;
pub const PIN_VOICE_LOOP: u32 = 1 << 1;
pub const PIN_VOICE_HQ: u32 = 1 << 2;
pub const PIN_VOICE_EVENTS: u32 = 1 << 3;
pub const PIN_VOICE_GROUP_SHIFT: u32 = 8;
pub const PIN_VOICE_GROUP_MASK: u32 = 3 << 8;
pub const PIN_VOICE_GROUP_SFX: u32 = 0 << 8;
pub const PIN_VOICE_GROUP_MUSIC: u32 = 1 << 8;
pub const PIN_VOICE_GROUP_VOICE: u32 = 2 << 8;
pub const PIN_VOICE_GROUP_UI: u32 = 3 << 8;
pub const PIN_STREAM_RESUME: u32 = 0x100000;
pub const PIN_STREAM_FOLLOW: u32 = 0x200000;
pub const PIN_VSTATE_STOPPED: u32 = 0;
pub const PIN_VSTATE_STARTING: u32 = 1;
pub const PIN_VSTATE_PLAYING: u32 = 2;
pub const PIN_VSTATE_PAUSED: u32 = 3;
pub const PIN_VSTATE_DRAINED: u32 = 4;
pub const PIN_VOICE_OP_PLAY: u32 = 1;
pub const PIN_VOICE_OP_PAUSE: u32 = 2;
pub const PIN_VOICE_OP_RESUME: u32 = 3;
pub const PIN_VOICE_OP_STOP: u32 = 4;
pub const PIN_VOICE_OP_VOLUME: u32 = 5;
pub const PIN_VOICE_OP_PAN: u32 = 6;
pub const PIN_VOICE_OP_PITCH: u32 = 7;
pub const PIN_VOICE_OP_LOOP: u32 = 8;
pub const PIN_VOICE_OP_EFFECT_PARAM: u32 = 9;
pub const PIN_EV_AUDIO_NEED: u32 = 51;
pub const PIN_EV_AUDIO_DRAINED: u32 = 52;
pub const PIN_EV_AUDIO_MARK: u32 = 53;

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_audio_fmt {
    pub rate: u32,
    pub channels: u16,
    pub format: u16,
    pub _pad: [u32; 2],
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_voice_cfg {
    pub size: u32,
    pub flags: u32,
    pub volume: i32,
    pub pan: i32,
    pub pitch: u32,
    pub loop_start: u32,
    pub loop_end: u32,
    pub fade_in_ms: u32,
    pub effect: u32,
    pub _pad: [u32; 3],
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_stream_cfg {
    pub size: u32,
    pub fmt: pin_audio_fmt,
    pub ring_bytes: u32,
    pub low_water_ms: u32,
    pub start_ms: u32,
    pub flags: u32,
    pub _pad0: u32,
    pub ring: u64,
    pub voice: pin_voice_cfg,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_voice_state {
    pub state: u32,
    pub queued_bytes: u32,
    pub frames_played: u64,
    pub underruns: u32,
    pub low_water_ms: u32,
    pub marks_played: u32, // rc12 (was _pad)
    pub last_mark: u32,    // rc12 (was _pad)
}

// rc12: the media session ("Now Playing"; console docs/media-session.md)
pub const PIN_EV_MEDIA_COMMAND: u32 = 54;
pub const PIN_EV_MEDIA_CHANGED: u32 = 55;
pub const PIN_MEDIA_STOPPED: u32 = 0;
pub const PIN_MEDIA_PLAYING: u32 = 1;
pub const PIN_MEDIA_PAUSED: u32 = 2;
pub const PIN_MEDIA_BUFFERING: u32 = 3;
pub const PIN_MEDIA_CAN_PAUSE: u32 = 1 << 0;
pub const PIN_MEDIA_CAN_NEXT: u32 = 1 << 1;
pub const PIN_MEDIA_CAN_PREV: u32 = 1 << 2;
pub const PIN_MEDIA_CAN_SEEK: u32 = 1 << 3;
pub const PIN_MEDIA_CAN_VOLUME: u32 = 1 << 4;
pub const PIN_MEDIA_F_ART_CLEAR: u32 = 1 << 0;
pub const PIN_MEDIA_ACTIVE: u32 = 0;
pub const PIN_MEDIA_OWN_APP: u32 = 1;
pub const PIN_MEDIA_CMD_PLAY: u32 = 1;
pub const PIN_MEDIA_CMD_PAUSE: u32 = 2;
pub const PIN_MEDIA_CMD_TOGGLE: u32 = 3;
pub const PIN_MEDIA_CMD_NEXT: u32 = 4;
pub const PIN_MEDIA_CMD_PREV: u32 = 5;
pub const PIN_MEDIA_CMD_SEEK: u32 = 6;
pub const PIN_MEDIA_CMD_STOP: u32 = 7;
pub const PIN_MEDIA_CMD_VOLUME: u32 = 8;
pub const PIN_MEDIA_CMD_CUSTOM: u32 = 16;
pub const PIN_MEDIA_CUSTOM_MAX: u32 = 1024;
pub const PIN_MEDIA_SRC_OS: u32 = 0;
pub const PIN_MEDIA_SRC_APP: u32 = 1;
pub const PIN_MEDIA_SRC_KEY: u32 = 2;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_media_info {
    pub size: u32,
    pub state: u32,
    pub caps: u32,
    pub flags: u32,
    pub title: [c_char; 128],
    pub artist: [c_char; 64],
    pub album: [c_char; 64],
    pub duration_ms: u64,
    pub position_ms: u64,
    pub volume: i32,
    pub queue_pos: u32,
    pub queue_len: u32,
    pub art_w: u32,
    pub art_h: u32,
    pub _pad: u32,
    pub art: *const u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_media_status {
    pub size: u32,
    pub state: u32,
    pub caps: u32,
    pub serial: u32,
    pub app_id: [c_char; 72],
    pub title: [c_char; 128],
    pub artist: [c_char; 64],
    pub album: [c_char; 64],
    pub duration_ms: u64,
    pub position_ms: u64,
    pub volume: i32,
    pub queue_pos: u32,
    pub queue_len: u32,
    pub art_serial: u32,
    pub art_out: *mut u32,
    pub art_cap: u32,
    pub art_w: u32,
    pub art_h: u32,
    pub _pad: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_media_cmd {
    pub cmd: u32,
    pub len: u32,
    pub source: u32,
    pub _pad: u32,
    pub arg: i64,
}

// rc7: storage management (apps.manage)
pub const PIN_DEV_CARD: u32 = 0;
pub const PIN_DEV_SYSTEM: u32 = 1;
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_storage_device {
    pub size: u32,
    pub kind: u32,
    pub present: u32,
    pub read_only: u32,
    pub can_install: u32,
    pub _pad: u32,
    pub size_bytes: u64,
    pub free_bytes: u64,
    pub label: [c_char; 24],
    pub _reserved: [u64; 4],
}
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_app_usage {
    pub size: u32,
    pub device: u32,
    pub app_bytes: u64,
    pub save_bytes: u64,
    pub suspend_bytes: u64,
    pub _reserved: [u64; 3],
}
pub const PIN_JOB_IDLE: u32 = 0;
pub const PIN_JOB_RUNNING: u32 = 1;
pub const PIN_JOB_DONE: u32 = 2;
pub const PIN_JOB_FAILED: u32 = 3;
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_job_status {
    pub size: u32,
    pub state: u32,
    pub progress: i32,
    pub result: i32,
    pub text: [c_char; 48],
    pub error: [c_char; 64],
    pub _reserved: [u64; 2],
}
pub const PIN_UNINSTALL_KEEP_SAVES: u32 = 1 << 0;

// rc7: suspend to disk
pub const PIN_SUSPEND_IMAGE: u32 = 0;
pub const PIN_SUSPEND_STATE: u32 = 1;
pub const PIN_SUSPEND_NONE: u32 = 2;
pub const PIN_SUSPEND_BAD_KERNEL: u32 = 1;
pub const PIN_SUSPEND_BAD_GAME: u32 = 2;
pub const PIN_SUSPEND_BAD_DAMAGED: u32 = 3;
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_suspend_info {
    pub size: u32,
    pub flags: u32,
    pub blob_bytes: u64,
    pub writer_version: u32,
    pub writer_abi_minor: u32,
    pub created_unix_us: i64,
    pub _reserved: [u64; 2],
}
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_suspend_entry {
    pub id: [c_char; 72],
    pub kind: u32,
    pub valid: u32,
    pub reason: u32,
    pub in_ram: u32,
    pub bytes: u64,
    pub created_unix_us: i64,
    pub _reserved: [u64; 3],
}

pub const PIN_NET_S_CONNECTING: c_int = 1;
pub const PIN_NET_S_OPEN: c_int = 2;
pub const PIN_NET_S_PEER_CLOSED: c_int = 3;

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_net_info {
    pub size: u32,
    pub flags: u32,
    pub ipv4: [u8; 4],
    pub netmask: [u8; 4],
    pub gateway: [u8; 4],
    pub dns: [u8; 4],
    pub mac: [u8; 6],
    pub _pad: u16,
    pub _reserved: [u64; 4],
    // rc6: filled only when `size` covers them
    pub iface: u32,
    pub wifi_state: u32,
    pub ssid: [c_char; 33],
    pub rssi_dbm: i8,
    pub wifi_channel: u8,
    pub _pad2: [u8; 5],
}
impl Default for pin_net_info {
    fn default() -> Self {
        // SAFETY: plain integers and byte arrays; all-zero is valid.
        unsafe { core::mem::zeroed() }
    }
}
pub const PIN_NET_INFO_SIZE_RC5: u32 = 64;
pub const PIN_NET_IFACE_ETH: u32 = 0;
pub const PIN_NET_IFACE_WIFI: u32 = 1;
pub const PIN_WIFI_NONE: u32 = 0;
pub const PIN_WIFI_OFF: u32 = 1;
pub const PIN_WIFI_IDLE: u32 = 2;
pub const PIN_WIFI_SCANNING: u32 = 3;
pub const PIN_WIFI_JOINING: u32 = 4;
pub const PIN_WIFI_CONNECTED: u32 = 5;
pub const PIN_WIFI_FAILED: u32 = 6;
pub const PIN_SYSPAGE_HOME: u32 = 0;
pub const PIN_SYSPAGE_WIFI: u32 = 1;
pub const PIN_NET_LINK: u32 = 1 << 0;
pub const PIN_NET_CONFIGURED: u32 = 1 << 1;

pub const PIN_REBOOT_NORMAL: u32 = 0;
pub const PIN_REBOOT_POWEROFF: u32 = 1;

// Remote tools (rc5; system).
pub const PIN_REMOTE_ENABLED: u32 = 1 << 0;
pub const PIN_REMOTE_LISTENING: u32 = 1 << 1;
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct pin_remote_status {
    pub size: u32,
    pub flags: u32,
    pub port: u16,
    pub n_paired: u16,
    pub code_expires_s: i32,
    pub pairing_code: [c_char; 8],
    pub ipv4: [u8; 4],
    pub _pad: u32,
    pub _reserved: [u64; 4],
}
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct pin_remote_client {
    pub id: [c_char; 24],
    pub name: [c_char; 64],
    pub paired_unix_s: i64,
    pub last_seen_unix_s: i64,
    pub _reserved: [u64; 2],
}

// ------------------------------------------------------------------ the table
// v1 (minor 0, 1.0-rc5). APPEND ONLY, same order as pin_abi.h. Every pointer is
// non-NULL (an unimplemented call returns PIN_E_NOSYS), so plain fn pointers.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct pin_abi {
    pub abi_major: u32,
    pub abi_minor: u32,
    pub size: u32,
    pub _pad: u32,

    // --- sys ---
    pub sys_log: unsafe extern "C" fn(level: c_int, msg: *const c_char, len: usize),
    pub sys_exit: unsafe extern "C" fn(code: c_int) -> !,
    pub sys_info: unsafe extern "C" fn(out: *mut pin_sys_info) -> c_int,
    pub sys_yield: unsafe extern "C" fn(),

    // --- memory ---
    pub mem_region: unsafe extern "C" fn(which: u32, out: *mut pin_mem_region) -> c_int,
    pub mem_cache_clean: unsafe extern "C" fn(addr: *const c_void, len: usize),
    pub mem_cache_invalidate: unsafe extern "C" fn(addr: *mut c_void, len: usize),
    pub mem_icache_sync: unsafe extern "C" fn(addr: *const c_void, len: usize),

    // --- GPU ---
    pub gpu_get_param: unsafe extern "C" fn(param: u32, value: *mut u64) -> c_int,
    pub gpu_bo_create: unsafe extern "C" fn(size: u64, flags: u32, out: *mut pin_bo) -> c_int,
    pub gpu_bo_free: unsafe extern "C" fn(handle: u32) -> c_int,
    pub gpu_bo_info: unsafe extern "C" fn(handle: u32, out: *mut pin_bo) -> c_int,
    pub gpu_submit_cl: unsafe extern "C" fn(s: *const pin_v3d_submit_cl) -> i64,
    pub gpu_submit_tfu: unsafe extern "C" fn(s: *const pin_v3d_submit_tfu) -> i64,
    pub gpu_submit_csd: unsafe extern "C" fn(s: *const pin_v3d_submit_csd) -> i64,
    pub gpu_wait: unsafe extern "C" fn(fence: i64, timeout_us: u64) -> c_int,
    pub gpu_wait_bo: unsafe extern "C" fn(handle: u32, timeout_us: u64) -> c_int,

    // --- display ---
    pub display_info: unsafe extern "C" fn(out: *mut pin_display_info) -> c_int,
    pub display_commit: unsafe extern "C" fn(planes: *const pin_plane, count: u32, flags: u32) -> c_int,
    pub display_wait_vsync: unsafe extern "C" fn(vblank_count: *mut u64) -> c_int,

    // --- events / input ---
    pub event_poll: unsafe extern "C" fn(out: *mut pin_event, max: u32) -> c_int,
    pub input_keys: unsafe extern "C" fn(state: *mut u8) -> c_int, // u8[32]

    // --- files ---
    pub fs_open: unsafe extern "C" fn(root: u32, path: *const c_char, flags: u32) -> c_int,
    pub fs_read: unsafe extern "C" fn(fd: c_int, buf: *mut c_void, len: u64) -> i64,
    pub fs_write: unsafe extern "C" fn(fd: c_int, buf: *const c_void, len: u64) -> i64,
    pub fs_seek: unsafe extern "C" fn(fd: c_int, off: i64, whence: c_int) -> i64,
    pub fs_sync: unsafe extern "C" fn(fd: c_int) -> c_int,
    pub fs_close: unsafe extern "C" fn(fd: c_int) -> c_int,
    pub fs_readdir: unsafe extern "C" fn(fd: c_int, out: *mut pin_dirent) -> c_int,
    pub fs_stat: unsafe extern "C" fn(root: u32, path: *const c_char, out: *mut pin_stat) -> c_int,
    pub fs_rename: unsafe extern "C" fn(root: u32, from: *const c_char, to: *const c_char) -> c_int,
    pub fs_remove: unsafe extern "C" fn(root: u32, path: *const c_char) -> c_int,
    pub fs_mkdir: unsafe extern "C" fn(root: u32, path: *const c_char) -> c_int,
    pub fs_info: unsafe extern "C" fn(root: u32, out: *mut pin_fs_info) -> c_int,

    // --- time ---
    pub time_us: unsafe extern "C" fn() -> u64,
    pub time_utc: unsafe extern "C" fn(unix_us: *mut i64) -> c_int,
    pub time_sleep_us: unsafe extern "C" fn(us: u64),

    // --- audio ---
    pub audio_open: unsafe extern "C" fn(cfg: *mut pin_audio_config) -> c_int,
    pub audio_write: unsafe extern "C" fn(frames: *const c_void, count: u32) -> c_int,
    pub audio_queued: unsafe extern "C" fn() -> c_int,
    pub audio_close: unsafe extern "C" fn() -> c_int,

    // --- permissions ---
    pub sys_permissions: unsafe extern "C" fn() -> u64,

    // --- card (storage.all) ---
    pub card_info: unsafe extern "C" fn(out: *mut pin_card_info) -> c_int,
    pub card_format: unsafe extern "C" fn(flags: u32) -> c_int,
    pub card_adopt: unsafe extern "C" fn(flags: u32) -> c_int,

    // --- apps (apps.manage) ---
    pub app_scan: unsafe extern "C" fn(out: *mut pin_app_entry, max: u32, first: u32) -> c_int,
    pub app_launch: unsafe extern "C" fn(id: *const c_char, args: *const c_char, flags: u32) -> c_int,
    pub app_suspended: unsafe extern "C" fn(id: *mut c_char) -> c_int, // char[65]
    pub app_resume: unsafe extern "C" fn() -> c_int,
    pub app_quit_suspended: unsafe extern "C" fn(grace_ms: u32) -> c_int,

    // --- net (net) ---
    pub net_info: unsafe extern "C" fn(out: *mut pin_net_info) -> c_int,
    pub net_resolve_start: unsafe extern "C" fn(name: *const c_char) -> c_int,
    pub net_resolve_result: unsafe extern "C" fn(h: c_int, ip_be: *mut u32) -> c_int,
    pub net_resolve_cancel: unsafe extern "C" fn(h: c_int),
    pub net_tcp_connect: unsafe extern "C" fn(ip_be: u32, port: u16) -> c_int,
    pub net_state: unsafe extern "C" fn(h: c_int) -> c_int,
    pub net_send: unsafe extern "C" fn(h: c_int, p: *const c_void, n: u64) -> i64,
    pub net_send_space: unsafe extern "C" fn(h: c_int) -> i64,
    pub net_recv: unsafe extern "C" fn(h: c_int, p: *mut c_void, n: u64) -> i64,
    pub net_recv_avail: unsafe extern "C" fn(h: c_int) -> i64,
    pub net_close: unsafe extern "C" fn(h: c_int) -> c_int,
    pub net_abort: unsafe extern "C" fn(h: c_int) -> c_int,
    pub net_udp_open: unsafe extern "C" fn(local_port: u16) -> c_int,
    pub net_udp_sendto:
        unsafe extern "C" fn(h: c_int, ip_be: u32, port: u16, p: *const c_void, n: u64) -> i64,
    pub net_udp_recvfrom:
        unsafe extern "C" fn(h: c_int, p: *mut c_void, n: u64, ip_be: *mut u32, port: *mut u16) -> i64,

    // --- system (system) ---
    pub sys_setting_get: unsafe extern "C" fn(key: *const c_char, value: *mut c_char, cap: u32) -> c_int,
    pub sys_setting_set: unsafe extern "C" fn(key: *const c_char, value: *const c_char) -> c_int,
    pub sys_reboot: unsafe extern "C" fn(how: u32) -> !,
    pub time_set_utc: unsafe extern "C" fn(unix_us: i64, quality: c_int) -> c_int,

    // --- overlay tab (rc3; any app) ---
    pub overlay_set:
        unsafe extern "C" fn(title: *const c_char, items: *const pin_overlay_item, count: u32) -> c_int,
    pub overlay_update: unsafe extern "C" fn(item: *const pin_overlay_item) -> c_int,
    pub overlay_slot_image: unsafe extern "C" fn(
        item_id: u32,
        slot: u32,
        xrgb8888: *const c_void,
        w: u32,
        h: u32,
        stride_bytes: u32,
    ) -> c_int,
    // --- gamepads (rc4; any app) ---
    pub input_pad: unsafe extern "C" fn(slot: u32, out: *mut pin_pad_state) -> c_int,
    // --- remote tools (rc5; system) ---
    pub remote_status: unsafe extern "C" fn(out: *mut pin_remote_status) -> c_int,
    pub remote_set_enabled: unsafe extern "C" fn(on: u32) -> c_int,
    pub remote_client: unsafe extern "C" fn(i: u32, out: *mut pin_remote_client) -> c_int,
    pub remote_revoke: unsafe extern "C" fn(id: *const c_char) -> c_int,
    // system mini-dash (rc6; any app)
    pub sys_open_page: unsafe extern "C" fn(page: u32) -> c_int,
    // --- suspend to disk (rc7) ---
    pub suspend_mode: unsafe extern "C" fn(mode: u32, flags: u32) -> c_int,
    pub suspend_write: unsafe extern "C" fn(p: *const c_void, n: u64) -> i64,
    pub suspend_thumb: unsafe extern "C" fn(xrgb: *const c_void, w: u32, h: u32, stride: u32) -> c_int,
    pub suspend_done: unsafe extern "C" fn(status: c_int) -> c_int,
    pub suspend_read: unsafe extern "C" fn(p: *mut c_void, n: u64, off: u64) -> i64,
    pub suspend_info: unsafe extern "C" fn(out: *mut pin_suspend_info) -> c_int,
    pub app_suspend_list: unsafe extern "C" fn(out: *mut pin_suspend_entry, max: u32, first: u32) -> c_int,
    pub app_resume_id: unsafe extern "C" fn(id: *const c_char) -> c_int,
    pub app_suspend_delete: unsafe extern "C" fn(id: *const c_char) -> c_int,
    pub app_suspend_import: unsafe extern "C" fn(id: *const c_char) -> c_int,
    // --- random numbers (rc7; any app) ---
    pub sys_random: unsafe extern "C" fn(buf: *mut c_void, n: u32) -> c_int,
    // --- storage management (rc7; apps.manage) ---
    pub storage_device: unsafe extern "C" fn(i: u32, out: *mut pin_storage_device) -> c_int,
    pub app_usage: unsafe extern "C" fn(id: *const c_char, out: *mut pin_app_usage) -> c_int,
    pub app_uninstall: unsafe extern "C" fn(id: *const c_char, flags: u32) -> c_int,
    pub app_move: unsafe extern "C" fn(id: *const c_char, device: u32) -> c_int,
    pub app_clear_saves: unsafe extern "C" fn(id: *const c_char) -> c_int,
    pub job_status: unsafe extern "C" fn(out: *mut pin_job_status) -> c_int,
    // --- input hints (rc7; any app) ---
    pub input_last_device: unsafe extern "C" fn(pad_kind: *mut i32) -> c_int,
    // --- screensavers (rc7; shells) ---
    pub screensaver_run: unsafe extern "C" fn(id: *const c_char) -> c_int,
    pub screensaver_inhibit: unsafe extern "C" fn(on: u32) -> c_int,
    // --- modal apps, microapps, theme, toasts (entries 98..103) ---
    pub theme_get: unsafe extern "C" fn(t: *mut pin_theme) -> c_int,
    pub micro_badge: unsafe extern "C" fn(count: u32, text: *const c_char) -> c_int,
    pub micro_notify_at: unsafe extern "C" fn(when_us: u64, text: *const c_char) -> c_int,
    pub micro_background:
        unsafe extern "C" fn(tick: Option<unsafe extern "C" fn(budget_us: u32) -> c_int>) -> c_int,
    pub toast: unsafe extern "C" fn(t: *const pin_toast) -> c_int,
    pub route_take:
        unsafe extern "C" fn(route: *mut c_char, route_n: u32, arg: *mut c_char, arg_n: u32) -> c_int,
    // --- virtual input (entries 104..107; "input.inject") ---
    pub vinput_create: unsafe extern "C" fn(d: *const pin_vdev_desc) -> c_int,
    pub vinput_push: unsafe extern "C" fn(h: c_int, ev: *const pin_vev, n: u32) -> c_int,
    pub vinput_release: unsafe extern "C" fn(h: c_int) -> c_int,
    pub vinput_destroy: unsafe extern "C" fn(h: c_int) -> c_int,
    // --- app lifecycle requests and the app watcher (entries 108..111) ---
    pub sys_request_quit: unsafe extern "C" fn(flags: u32) -> c_int,
    pub sys_request_suspend: unsafe extern "C" fn(flags: u32) -> c_int,
    pub sys_loading: unsafe extern "C" fn(ms: u32) -> c_int,
    pub app_suspend_to_card: unsafe extern "C" fn() -> c_int,
    // --- the OS pointer (entries 112..115, rc9) ---
    pub pointer_show: unsafe extern "C" fn(on: u32) -> c_int,
    pub pointer_set_pos: unsafe extern "C" fn(x: i32, y: i32) -> c_int,
    pub pointer_get: unsafe extern "C" fn(out: *mut pin_pointer_state) -> c_int,
    pub pointer_config: unsafe extern "C" fn(c: *const pin_pointer_config) -> c_int,
    // --- the HEVC decoder (entries 116..119, rc9) ---
    pub vdec_open: unsafe extern "C" fn(codec: u32, max_w: u32, max_h: u32) -> c_int,
    pub vdec_close: unsafe extern "C" fn() -> c_int,
    pub vdec_submit: unsafe extern "C" fn(job: *const pin_vdec_job) -> c_int,
    pub vdec_poll: unsafe extern "C" fn(p1_us: *mut u32, p2_us: *mut u32) -> c_int,
    // --- UDP deep queues (entries 120..122, rc9; net) ---
    pub net_udp_set_queue: unsafe extern "C" fn(h: c_int, datagrams: u32) -> i64,
    pub net_udp_recv_batch: unsafe extern "C" fn(h: c_int, m: *mut pin_udp_msg, n: u32) -> i64,
    pub net_udp_stats: unsafe extern "C" fn(h: c_int, out: *mut pin_udp_stats) -> c_int,
    // --- the AAC decoder (entries 123..126, rc10; OS-side faad2) ---
    pub aac_open: unsafe extern "C" fn(asc: *const c_void, asc_len: u32, flags: u32, info: *mut pin_aac_info) -> c_int,
    pub aac_decode: unsafe extern "C" fn(h: c_int, pkt: *const c_void, len: u32, pcm: *mut c_void, pcm_cap: u32,
                                         out: *mut pin_aac_frame) -> i64,
    pub aac_reset: unsafe extern "C" fn(h: c_int) -> c_int,
    pub aac_close: unsafe extern "C" fn(h: c_int) -> c_int,
    // --- audio streams (entries 127..140, rc11) ---
    pub audio_sound_load: unsafe extern "C" fn(pcm: *const c_void, bytes: u32, f: *const pin_audio_fmt) -> pin_sound_t,
    pub audio_sound_load_file: unsafe extern "C" fn(path: *const c_char, flags: u32) -> pin_sound_t,
    pub audio_sound_free: unsafe extern "C" fn(s: pin_sound_t) -> c_int,
    pub audio_play: unsafe extern "C" fn(s: pin_sound_t, c: *const pin_voice_cfg) -> pin_voice_t,
    pub audio_stream_create: unsafe extern "C" fn(c: *const pin_stream_cfg) -> pin_voice_t,
    pub audio_stream_write: unsafe extern "C" fn(v: pin_voice_t, data: *const c_void, bytes: u32) -> i64,
    pub audio_stream_queued: unsafe extern "C" fn(v: pin_voice_t) -> i64,
    pub audio_stream_end: unsafe extern "C" fn(v: pin_voice_t) -> c_int,
    pub audio_stream_flush: unsafe extern "C" fn(v: pin_voice_t) -> c_int,
    pub audio_stream_play_buffer: unsafe extern "C" fn(data: *const c_void, bytes: u32, f: *const pin_audio_fmt,
                                                       c: *const pin_voice_cfg) -> pin_voice_t,
    pub audio_voice_ctl: unsafe extern "C" fn(v: pin_voice_t, op: u32, value: i32, ramp_ms: u32) -> c_int,
    pub audio_voice_state: unsafe extern "C" fn(v: pin_voice_t, out: *mut pin_voice_state) -> c_int,
    pub audio_voice_destroy: unsafe extern "C" fn(v: pin_voice_t) -> c_int,
    pub audio_stream_mark: unsafe extern "C" fn(v: pin_voice_t, kind: u32, id: u32) -> c_int,
    // --- media session (entries 141..145, rc12) ---
    pub media_session_update: unsafe extern "C" fn(info: *const pin_media_info) -> c_int,
    pub media_session_end: unsafe extern "C" fn() -> c_int,
    pub media_session_get: unsafe extern "C" fn(which: u32, out: *mut pin_media_status) -> c_int,
    pub media_command: unsafe extern "C" fn(cmd: u32, arg: i64, data: *const c_void, len: u32) -> c_int,
    pub media_command_take: unsafe extern "C" fn(out: *mut pin_media_cmd, data: *mut c_void, cap: u32) -> c_int,
    // --- end of v1.0. Append new entries below this line only. ---
}

/// Is entry `$field` present in the kernel's table `$api` (a `&pin_abi`)?
/// The Rust form of `PIN_ABI_HAS(api, fn)`.
#[macro_export]
macro_rules! pin_abi_has {
    ($api:expr, $field:ident) => {
        ($api).size as usize
            >= ::core::mem::offset_of!($crate::pin_abi, $field) + ::core::mem::size_of::<usize>()
    };
}

// ------------------------------------------------------------------ frozen sizes (LP64)
macro_rules! assert_size {
    ($t:ty, $n:expr) => {
        const _: () = assert!(core::mem::size_of::<$t>() == $n, "ABI struct size mismatch");
    };
}
assert_size!(pin_elf_note_desc, 32);
assert_size!(pin_boot, 128);
assert_size!(pin_sys_info, 144);
assert_size!(pin_mem_region, 24);
assert_size!(pin_bo, 32);
assert_size!(pin_v3d_submit_cl, 72);
assert_size!(pin_v3d_submit_tfu, 80);
assert_size!(pin_v3d_submit_csd, 88);
assert_size!(pin_display_info, 72);
assert_size!(pin_plane, 56);
assert_size!(pin_event, 24);
assert_size!(pin_stat, 24);
assert_size!(pin_dirent, 280);
assert_size!(pin_fs_info, 24);
assert_size!(pin_audio_config, 16);
assert_size!(pin_card_info, 256);
assert_size!(pin_app_entry, 104);
assert_size!(pin_net_info, 112);
assert_size!(pin_engine_launch, 88);
assert_size!(pin_overlay_item, 56);
assert_size!(pin_pad_state, 32);
assert_size!(pin_remote_status, 64);
assert_size!(pin_remote_client, 120);
assert_size!(pin_suspend_info, 48);
assert_size!(pin_suspend_entry, 128);
assert_size!(pin_storage_device, 96);
assert_size!(pin_app_usage, 56);
assert_size!(pin_job_status, 144);
assert_size!(pin_theme, 128);
assert_size!(pin_toast, 56);
assert_size!(pin_vdev_desc, 24);
assert_size!(pin_vev, 12);
assert_size!(pin_pointer_state, 32);
assert_size!(pin_pointer_config, 32);
assert_size!(pin_vdec_reloc, 16);
assert_size!(pin_vdec_reg, 24);
assert_size!(pin_vdec_job, 48);
assert_size!(pin_udp_msg, 24);
assert_size!(pin_udp_stats, 40);
assert_size!(pin_aac_info, 16);
assert_size!(pin_aac_frame, 16);
assert_size!(pin_audio_fmt, 16);
assert_size!(pin_voice_cfg, 48);
assert_size!(pin_stream_cfg, 96);
assert_size!(pin_voice_state, 32);
const _: () = assert!(core::mem::offset_of!(pin_stream_cfg, ring) == 40);
const _: () = assert!(core::mem::offset_of!(pin_stream_cfg, voice) == 48);
assert_size!(pin_media_info, 320);
assert_size!(pin_media_status, 400);
assert_size!(pin_media_cmd, 24);
const _: () = assert!(core::mem::offset_of!(pin_media_info, art) == 312);
const _: () = assert!(core::mem::offset_of!(pin_media_status, art_out) == 376);
const _: () = assert!(core::mem::offset_of!(pin_voice_state, last_mark) == 28);
assert_size!(pin_abi, 16 + 8 * 146);
const _: () = assert!(core::mem::offset_of!(pin_abi, media_session_update) == 16 + 8 * 141);
const _: () = assert!(core::mem::offset_of!(pin_abi, media_command_take) == 16 + 8 * 145);
const _: () = assert!(core::mem::offset_of!(pin_abi, audio_sound_load) == 16 + 8 * 127);
const _: () = assert!(core::mem::offset_of!(pin_abi, audio_stream_mark) == 16 + 8 * 140);
const _: () = assert!(core::mem::offset_of!(pin_abi, aac_open) == 16 + 8 * 123);
const _: () = assert!(core::mem::offset_of!(pin_abi, aac_close) == 16 + 8 * 126);
const _: () = assert!(core::mem::offset_of!(pin_abi, pointer_show) == 16 + 8 * 112);
const _: () = assert!(core::mem::offset_of!(pin_abi, vdec_open) == 16 + 8 * 116);
const _: () = assert!(core::mem::offset_of!(pin_abi, net_udp_set_queue) == 16 + 8 * 120);
const _: () = assert!(core::mem::offset_of!(pin_abi, net_udp_stats) == 16 + 8 * 122);
const _: () = assert!(core::mem::offset_of!(pin_abi, theme_get) == 16 + 8 * 98);
const _: () = assert!(core::mem::offset_of!(pin_abi, route_take) == 16 + 8 * 103);
const _: () = assert!(core::mem::offset_of!(pin_abi, vinput_create) == 16 + 8 * 104);
const _: () = assert!(core::mem::offset_of!(pin_abi, sys_request_quit) == 16 + 8 * 108);
const _: () = assert!(core::mem::offset_of!(pin_abi, app_suspend_to_card) == 16 + 8 * 111);
const _: () = assert!(core::mem::offset_of!(pin_pad_state, source) == 22);
const _: () = assert!(core::mem::offset_of!(pin_abi, screensaver_inhibit) == 16 + 8 * 97);
const _: () = assert!(core::mem::offset_of!(pin_abi, input_last_device) == 16 + 8 * 95);
const _: () = assert!(core::mem::offset_of!(pin_abi, suspend_mode) == 16 + 8 * 78);
const _: () = assert!(core::mem::offset_of!(pin_abi, sys_random) == 16 + 8 * 88);
const _: () = assert!(core::mem::offset_of!(pin_abi, job_status) == 16 + 8 * 94);

// A few field offsets that are easy to get wrong.
const _: () = assert!(core::mem::offset_of!(pin_boot, get_abi) == 16);
const _: () = assert!(core::mem::offset_of!(pin_boot, permissions) == 72);
const _: () = assert!(core::mem::offset_of!(pin_boot, engine) == 80);
const _: () = assert!(core::mem::offset_of!(pin_engine_launch, content) == 32);
const _: () = assert!(core::mem::offset_of!(pin_engine_launch, manifest_len) == 48);
const _: () = assert!(core::mem::offset_of!(pin_overlay_item, label) == 24);
const _: () = assert!(core::mem::offset_of!(pin_abi, overlay_set) == 16 + 8 * 69);
const _: () = assert!(core::mem::offset_of!(pin_abi, overlay_slot_image) == 16 + 8 * 71);
const _: () = assert!(core::mem::offset_of!(pin_abi, input_pad) == 16 + 8 * 72);
const _: () = assert!(core::mem::offset_of!(pin_abi, remote_status) == 16 + 8 * 73);
const _: () = assert!(core::mem::offset_of!(pin_abi, remote_revoke) == 16 + 8 * 76);
const _: () = assert!(core::mem::offset_of!(pin_abi, sys_open_page) == 16 + 8 * 77);
const _: () = assert!(core::mem::offset_of!(pin_net_info, iface) == 64);
const _: () = assert!(core::mem::offset_of!(pin_net_info, rssi_dbm) == 105);
const _: () = assert!(core::mem::offset_of!(pin_remote_status, pairing_code) == 16);
const _: () = assert!(core::mem::offset_of!(pin_remote_client, paired_unix_s) == 88);
const _: () = assert!(core::mem::offset_of!(pin_abi, sys_log) == 16);
const _: () = assert!(core::mem::offset_of!(pin_abi, time_set_utc) == 16 + 8 * 68);
const _: () = assert!(core::mem::offset_of!(pin_app_entry, version) == 72);
