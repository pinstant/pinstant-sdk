//! f32 maths for `no_std`: `core` has no sin/exp, so on the console these
//! call the SDK's libm (linked by `pin build`); the PC harness uses std.
//!
//! SPDX-License-Identifier: MIT

#![allow(dead_code)]

#[cfg(target_os = "none")]
mod imp {
    unsafe extern "C" {
        fn sinf(x: f32) -> f32;
        fn sqrtf(x: f32) -> f32;
        fn powf(x: f32, y: f32) -> f32;
        fn floorf(x: f32) -> f32;
    }
    pub fn sin(x: f32) -> f32 {
        unsafe { sinf(x) }
    }
    pub fn sqrt(x: f32) -> f32 {
        unsafe { sqrtf(x) }
    }
    pub fn pow(x: f32, y: f32) -> f32 {
        unsafe { powf(x, y) }
    }
    pub fn floor(x: f32) -> f32 {
        unsafe { floorf(x) }
    }
}

#[cfg(not(target_os = "none"))]
mod imp {
    extern crate std;
    pub fn sin(x: f32) -> f32 {
        x.sin()
    }
    pub fn sqrt(x: f32) -> f32 {
        x.sqrt()
    }
    pub fn pow(x: f32, y: f32) -> f32 {
        x.powf(y)
    }
    pub fn floor(x: f32) -> f32 {
        x.floor()
    }
}

pub use imp::*;

/// e^x (libm has powf; e^x = 2^(x*log2 e)).
pub fn exp(x: f32) -> f32 {
    pow(2.0, x * core::f32::consts::LOG2_E)
}
pub fn cos(x: f32) -> f32 {
    sin(x + core::f32::consts::FRAC_PI_2)
}

/// Easing curves for animations (t in 0..1).
pub fn ease_out_cubic(t: f32) -> f32 {
    let t = t.clamp(0.0, 1.0);
    let u = 1.0 - t;
    1.0 - u * u * u
}
pub fn ease_out_back(t: f32) -> f32 {
    let t = t.clamp(0.0, 1.0);
    let c1 = 1.70158;
    let c3 = c1 + 1.0;
    let u = t - 1.0;
    1.0 + c3 * u * u * u + c1 * u * u
}
