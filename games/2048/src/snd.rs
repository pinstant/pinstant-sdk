//! Tiny sound effects: a few synthesised voices (sine/triangle with a pitch
//! sweep and a decay) mixed to mono S16. The platform pushes the samples
//! through the ABI audio group (lib.rs); without audio nothing is played.
//!
//! SPDX-License-Identifier: MIT

use crate::m;

pub const RATE: u32 = 48000;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Sound {
    Slide,
    /// A merge that made a tile of 2^n.
    Merge(u8),
    Win,
    Lose,
    Select,
    Undo,
    Bump,
}

#[derive(Clone, Copy, Default)]
struct Voice {
    f0: f32,
    f1: f32,
    t: f32,
    len: f32,
    vol: f32,
    phase: f32,
    delay: f32,
    tri: bool,
}

pub struct Synth {
    v: [Voice; 12],
}

impl Synth {
    pub const fn new() -> Synth {
        Synth { v: [Voice { f0: 0.0, f1: 0.0, t: 0.0, len: 0.0, vol: 0.0, phase: 0.0, delay: 0.0, tri: false }; 12] }
    }
    fn voice(&mut self, f0: f32, f1: f32, len: f32, vol: f32, tri: bool, delay: f32) {
        if let Some(v) = self.v.iter_mut().find(|v| v.t >= v.len) {
            *v = Voice { f0, f1, t: 0.0, len, vol, phase: 0.0, delay, tri };
        }
    }
    pub fn play(&mut self, s: Sound) {
        match s {
            Sound::Slide => self.voice(180.0, 120.0, 0.06, 0.10, true, 0.0),
            Sound::Bump => self.voice(110.0, 90.0, 0.05, 0.08, true, 0.0),
            Sound::Merge(n) => {
                // higher tiles ring higher: a pentatonic step per doubling
                const STEPS: [f32; 5] = [1.0, 1.125, 1.25, 1.5, 1.6875];
                let n = n.max(2) as usize - 2;
                let f = 392.0 * STEPS[n % 5] * (1 << (n / 5)) as f32;
                self.voice(f, f * 1.02, 0.16, 0.16, false, 0.03);
                self.voice(f * 2.0, f * 2.0, 0.10, 0.05, false, 0.03);
            }
            Sound::Win => {
                for (i, f) in [523.0, 659.0, 784.0, 1046.0].iter().enumerate() {
                    self.voice(*f, *f, 0.35, 0.14, false, i as f32 * 0.09);
                }
            }
            Sound::Lose => {
                self.voice(392.0, 330.0, 0.3, 0.14, true, 0.0);
                self.voice(330.0, 262.0, 0.45, 0.14, true, 0.22);
            }
            Sound::Select => self.voice(880.0, 880.0, 0.05, 0.08, true, 0.0),
            Sound::Undo => self.voice(500.0, 300.0, 0.10, 0.10, true, 0.0),
        }
    }
    pub fn render(&mut self, out: &mut [i16]) {
        let dt = 1.0 / RATE as f32;
        for o in out.iter_mut() {
            let mut s = 0.0;
            for v in self.v.iter_mut() {
                if v.t >= v.len {
                    continue;
                }
                if v.delay > 0.0 {
                    v.delay -= dt;
                    continue;
                }
                let u = v.t / v.len;
                let f = v.f0 + (v.f1 - v.f0) * u;
                v.phase += f * dt;
                v.phase -= m::floor(v.phase);
                let x = if v.tri {
                    4.0 * (v.phase - 0.5).abs() - 1.0
                } else {
                    m::sin(v.phase * core::f32::consts::TAU)
                };
                let env = (1.0 - u) * (1.0 - u) * if u < 0.03 { u / 0.03 } else { 1.0 };
                s += x * env * v.vol;
                v.t += dt;
            }
            *o = (s.clamp(-1.0, 1.0) * 30000.0) as i16;
        }
    }
}
