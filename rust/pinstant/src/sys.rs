//! Game identity, arguments, exit, and the raw kernel table.
//!
//! SPDX-License-Identifier: MIT

use crate::util::c_str;
use core::cell::Cell;
use core::ffi::c_char;
use pinstant_sys as ffi;

struct Args {
    argc: Cell<i32>,
    argv: Cell<*mut *mut c_char>,
}
// One game thread: nothing else touches these.
unsafe impl Sync for Args {}
static ARGS: Args = Args { argc: Cell::new(0), argv: Cell::new(core::ptr::null_mut()) };

#[doc(hidden)]
pub fn __set_args(argc: i32, argv: *mut *mut c_char) {
    ARGS.argc.set(argc);
    ARGS.argv.set(argv);
}

/// The manifest id, e.g. "com.example.game".
pub fn game_id() -> &'static str {
    unsafe { c_str(ffi::pin_game_id()) }
}

/// Command-line arguments: `args().next()` is the game id, the rest come
/// from the launcher.
pub fn args() -> impl Iterator<Item = &'static str> {
    let argc = ARGS.argc.get().max(0) as usize;
    let argv = ARGS.argv.get();
    (0..if argv.is_null() { 0 } else { argc }).map(move |i| unsafe { c_str(*argv.add(i)) })
}

/// Back to the dashboard with `code` (flushes libc stdout first).
pub fn exit(code: i32) -> ! {
    unsafe { ffi::pin_exit(code) }
}

/// The boot block the kernel passed to the game.
pub fn boot() -> &'static ffi::pin_boot {
    unsafe { &*ffi::pin_boot_info() }
}

/// The raw kernel function table (see pin_abi.h). Calling through it is
/// `unsafe`; check newer entries with `pinstant_sys::pin_abi_has!`.
pub fn abi() -> &'static ffi::pin_abi {
    unsafe { ffi::abi_table() }
}

/// Let the kernel do housekeeping (`input::update` already does this).
pub fn yield_now() {
    unsafe { ffi::pin_yield() }
}

/// Heap bytes in use / total (the SDK heap behind `alloc`).
pub fn heap_used() -> usize {
    unsafe { ffi::libc_heap_used() }
}
pub fn heap_size() -> usize {
    unsafe { ffi::libc_heap_size() }
}

/// Clean the D-cache for a range the GPU/HVS will read.
pub fn cache_clean<T>(data: &[T]) {
    unsafe { ffi::pin_cache_clean(data.as_ptr() as *const _, core::mem::size_of_val(data)) }
}
