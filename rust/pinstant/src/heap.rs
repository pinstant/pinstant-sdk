//! `#[global_allocator]` over the SDK heap (libc `malloc`, 16-byte aligned).
//! Larger alignments over-allocate and keep the original pointer in the 8
//! bytes just below the aligned block.
//!
//! SPDX-License-Identifier: MIT

use core::alloc::{GlobalAlloc, Layout};
use core::ffi::c_void;
use pinstant_sys as ffi;

pub struct PinHeap;

const BASE: usize = ffi::MALLOC_ALIGN;

unsafe fn alloc_over(layout: Layout, zero: bool) -> *mut u8 {
    let align = layout.align();
    let total = match layout.size().checked_add(align) {
        Some(t) => t,
        None => return core::ptr::null_mut(),
    };
    let raw = unsafe {
        if zero {
            ffi::calloc(1, total)
        } else {
            ffi::malloc(total)
        }
    } as usize;
    if raw == 0 {
        return core::ptr::null_mut();
    }
    // raw is 16-aligned and align >= 32, so there are >= 16 spare bytes below.
    let aligned = (raw + align) & !(align - 1);
    unsafe { *((aligned - 8) as *mut usize) = raw };
    aligned as *mut u8
}

unsafe impl GlobalAlloc for PinHeap {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        if layout.align() <= BASE {
            unsafe { ffi::malloc(layout.size()) as *mut u8 }
        } else {
            unsafe { alloc_over(layout, false) }
        }
    }

    unsafe fn alloc_zeroed(&self, layout: Layout) -> *mut u8 {
        if layout.align() <= BASE {
            unsafe { ffi::calloc(1, layout.size()) as *mut u8 }
        } else {
            unsafe { alloc_over(layout, true) }
        }
    }

    unsafe fn dealloc(&self, ptr: *mut u8, layout: Layout) {
        if layout.align() <= BASE {
            unsafe { ffi::free(ptr as *mut c_void) }
        } else {
            unsafe { ffi::free(*((ptr as usize - 8) as *const usize) as *mut c_void) }
        }
    }

    unsafe fn realloc(&self, ptr: *mut u8, layout: Layout, new_size: usize) -> *mut u8 {
        if layout.align() <= BASE {
            return unsafe { ffi::realloc(ptr as *mut c_void, new_size) as *mut u8 };
        }
        let new_layout = unsafe { Layout::from_size_align_unchecked(new_size, layout.align()) };
        let p = unsafe { self.alloc(new_layout) };
        if !p.is_null() {
            unsafe {
                core::ptr::copy_nonoverlapping(ptr, p, layout.size().min(new_size));
                self.dealloc(ptr, layout);
            }
        }
        p
    }
}

#[global_allocator]
static HEAP: PinHeap = PinHeap;
