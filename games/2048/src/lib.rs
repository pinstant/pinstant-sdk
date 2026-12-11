//! 2048 - a native Pinstant game in Rust, drawn on the GPU with pgl.
//!
//! A reference game for the SDK: 1080p at 60 fps, sliding/merging tile
//! animations, the pinstant design system, keyboard + gamepad input, sound
//! effects through the ABI audio group, the in-progress board and best
//! score in the save folder, and the system events (pause overlay, quit,
//! suspend).
//!
//!   lib.rs   console glue: input, saves, audio, pgl backend, main loop
//!   game.rs  the game: rules, animation, drawing (platform-free)
//!   gfx.rs   2D layer: quads, rounded rects, glows, text
//!   snd.rs   synthesised sound effects
//!   m.rs     f32 maths for no_std
//!   font_atlas.rs/.bin  Plus Jakarta Sans baked by games/tools/make_font.py
//!
//! Based on 2048 by Gabriele Cirulli (MIT); this is our own implementation.
//!
//! SPDX-License-Identifier: MIT
#![no_std]

extern crate alloc;

mod font_atlas;
mod game;
mod gfx;
mod m;
mod snd;
mod pcm;

use pinstant::ffi;
use pinstant::input::{self, Event, Key};
use pinstant_gl::{self as pgl, gl::*};

use game::*;
use gfx::{Gfx, Rgba};
use snd::Synth;

const SAVE_FILE: &str = "2048.sav";

// Gamepad codes from the pads ABI (pin_abi.h v1.7), defined here so the
// game builds against older SDKs; without pads these events never come.
const PAD_A: u16 = 0;
const PAD_B: u16 = 1;
const PAD_X: u16 = 2;
const PAD_BACK: u16 = 6;
const PAD_START: u16 = 7;
const PAD_UP: u16 = 10;
const PAD_DOWN: u16 = 11;
const PAD_LEFT: u16 = 12;
const PAD_RIGHT: u16 = 13;
const PAD_AXIS_LX: u16 = 0;
const PAD_AXIS_LY: u16 = 1;

// ------------------------------------------------------------------ pgl backend
struct Gpu {
    tex: GLuint,
}

impl Gpu {
    fn new() -> Gpu {
        pgl::init(1920, 1080);
        let t = gfx::build_texture();
        let mut tex = 0;
        unsafe {
            glGenTextures(1, &mut tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR as GLint);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR as GLint);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP as GLint);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP as GLint);
            glTexImage2D(
                GL_TEXTURE_2D,
                0,
                GL_RGBA as GLint,
                gfx::TEX_W as GLsizei,
                gfx::TEX_H as GLsizei,
                0,
                GL_RGBA,
                GL_UNSIGNED_BYTE,
                t.as_ptr() as *const _,
            );
        }
        Gpu { tex }
    }

    /// Draw the frame's quads in one batch (one texture, one blend state)
    /// and present at the next vblank.
    fn present(&self, g: &Gfx) {
        fn col(c: Rgba) {
            unsafe { glColor4ub((c >> 16) as u8, (c >> 8) as u8, c as u8, (c >> 24) as u8) }
        }
        let c = g.clear;
        unsafe {
            glViewport(0, 0, 1920, 1080);
            glClearColor(((c >> 16) & 255) as f32 / 255.0, ((c >> 8) & 255) as f32 / 255.0, (c & 255) as f32 / 255.0, 1.0);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glMatrixMode(GL_PROJECTION);
            glLoadIdentity();
            glOrtho(0.0, 1920.0, 1080.0, 0.0, -1.0, 1.0); // pixels, origin top-left
            glMatrixMode(GL_MODELVIEW);
            glLoadIdentity();
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, self.tex);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glBegin(GL_QUADS);
            for q in &g.quads {
                col(q.top);
                glTexCoord2f(q.u0, q.v0);
                glVertex2f(q.x0, q.y0);
                glTexCoord2f(q.u1, q.v0);
                glVertex2f(q.x1, q.y0);
                col(q.bottom);
                glTexCoord2f(q.u1, q.v1);
                glVertex2f(q.x1, q.y1);
                glTexCoord2f(q.u0, q.v1);
                glVertex2f(q.x0, q.y1);
            }
            glEnd();
        }
        pgl::swap();
    }
}

// ------------------------------------------------------------------ audio
struct Audio {
    on: bool,
    voice: i32,
    _ring: alloc::vec::Vec<u128>,
    synth: Synth,
    pending: pcm::Pending<2400>,
}

impl Audio {
    fn open() -> Audio {
        let api = pinstant::sys::abi();
        if ffi::pin_abi_has!(api, audio_stream_create) {
            // u128 gives the ring the ABI's required 16-byte alignment.
            let ring = alloc::vec![0u128; 9600 / 16];
            let mut stream = ffi::pin_stream_cfg::default();
            stream.size = core::mem::size_of_val(&stream) as u32;
            stream.fmt = ffi::pin_audio_fmt { rate: snd::RATE, channels: 1, format: ffi::PIN_AUDIO_S16 as u16, _pad: [0; 2] };
            stream.ring_bytes = 9600; // 100 ms mono, with a 40 ms priming cushion
            stream.low_water_ms = 30;
            stream.start_ms = 40;
            stream.flags = ffi::PIN_STREAM_RESUME;
            stream.ring = ring.as_ptr() as u64;
            let voice = unsafe { (api.audio_stream_create)(&stream) };
            if voice >= 0 {
                pinstant::pin_log!("2048: audio on (rc11 handle {})", voice);
                return Audio { on: true, voice, _ring: ring, synth: Synth::new(), pending: pcm::Pending::new() };
            }
        }
        let mut cfg = ffi::pin_audio_config { rate: snd::RATE, channels: 1, format: ffi::PIN_AUDIO_S16, buffer_frames: 4096 };
        let r = unsafe { (pinstant::sys::abi().audio_open)(&mut cfg) };
        let on = r >= 0 && cfg.rate == snd::RATE && cfg.channels == 1;
        pinstant::pin_log!("2048: audio {} ({})", if on { "on" } else { "off" }, r);
        Audio { on, voice: -1, _ring: alloc::vec::Vec::new(), synth: Synth::new(), pending: pcm::Pending::new() }
    }
    fn flush(&mut self) {
        let voice = self.voice;
        self.pending.flush(|samples| {
            let api = pinstant::sys::abi();
            let n = unsafe {
                if voice >= 0 { (api.audio_stream_write)(voice, samples.as_ptr() as *const _, (samples.len() * 2) as u32) / 2 }
                else { (api.audio_write)(samples.as_ptr() as *const _, samples.len() as u32) as i64 }
            };
            n.max(0) as usize
        });
    }
    /// Keep ~50 ms queued.
    fn pump(&mut self) {
        if !self.on {
            return;
        }
        self.flush();
        if !self.pending.is_empty() { return; }
        let api = pinstant::sys::abi();
        let mut q = unsafe { if self.voice >= 0 { (api.audio_stream_queued)(self.voice) } else { (api.audio_queued)() as i64 } };
        if q < 0 { return; }
        if self.voice >= 0 { q /= 2; }
        if q as usize >= 2400 {
            return;
        }
        let n = 2400 - q as usize;
        let synth = &mut self.synth;
        self.pending.fill(n, |samples| synth.render(samples));
        self.flush();
    }
    fn close(&mut self) {
        if self.on {
            unsafe {
                let api = pinstant::sys::abi();
                if self.voice >= 0 { (api.audio_voice_destroy)(self.voice); self.voice = -1; }
                else { (api.audio_close)(); }
            }
            self.on = false;
        }
    }
}

// ------------------------------------------------------------------ input
struct Pad {
    lx: i32,
    ly: i32,
    dir: u32,
}

fn read_input(pad: &mut Pad, sys_paused: &mut bool, resumed: &mut bool, suspend: &mut bool) -> u32 {
    input::update();
    let mut b = 0;
    for e in input::events() {
        match e {
            Event::Paused => *sys_paused = true,
            Event::Resumed { .. } => {
                *sys_paused = false;
                *resumed = true;
            }
            Event::Suspending => *suspend = true,
            Event::Other(r) if r.type_ == ffi::PIN_EV_PAD_BUTTON && r.value != 0 => {
                b |= match r.code {
                    PAD_UP => IN_UP,
                    PAD_DOWN => IN_DOWN,
                    PAD_LEFT => IN_LEFT,
                    PAD_RIGHT => IN_RIGHT,
                    PAD_A => IN_OK,
                    PAD_B | PAD_X | PAD_BACK => IN_UNDO,
                    PAD_START => IN_PAUSE,
                    _ => 0,
                }
            }
            Event::Other(r) if r.type_ == ffi::PIN_EV_PAD_AXIS && (r.code == PAD_AXIS_LX || r.code == PAD_AXIS_LY) => {
                if r.code == PAD_AXIS_LX {
                    pad.lx = r.value;
                } else {
                    pad.ly = r.value;
                }
                let (x, y) = (pad.lx as i64, pad.ly as i64);
                let d = if x * x + y * y < 16000 * 16000 {
                    0
                } else if x.abs() > y.abs() {
                    if x > 0 { IN_RIGHT } else { IN_LEFT }
                } else if y > 0 {
                    IN_DOWN
                } else {
                    IN_UP
                };
                if d != pad.dir {
                    b |= d; // flick the stick: one move per push
                }
                pad.dir = d;
            }
            _ => {}
        }
    }
    let keys: [(Key, u32); 12] = [
        (Key::UP, IN_UP),
        (Key::W, IN_UP),
        (Key::DOWN, IN_DOWN),
        (Key::S, IN_DOWN),
        (Key::LEFT, IN_LEFT),
        (Key::A, IN_LEFT),
        (Key::RIGHT, IN_RIGHT),
        (Key::D, IN_RIGHT),
        (Key::ENTER, IN_OK),
        (Key::SPACE, IN_OK),
        (Key::BACKSPACE, IN_UNDO),
        (Key::ESCAPE, IN_PAUSE),
    ];
    for (k, bit) in keys {
        if input::pressed(k) {
            b |= bit;
        }
    }
    if input::pressed(Key::Z) && (input::down(Key::LEFTCTRL) || input::down(Key::RIGHTCTRL)) {
        b |= IN_UNDO;
    }
    b
}

fn write_save(data: &[u8]) {
    if let Err(e) = pinstant::save::write(SAVE_FILE, data) {
        pinstant::pin_log!("2048: save failed: {:?}", e);
    }
}

// ------------------------------------------------------------------ main
fn main() -> i32 {
    let save = pinstant::save::load(SAVE_FILE).ok();
    let seed = pinstant::time::now_us() as u32 ^ 0x2048_2048;
    let mut app = App::new(seed, save.as_deref());
    let gpu = Gpu::new();
    let mut audio = Audio::open();
    let mut g = Gfx::new();
    let mut pad = Pad { lx: 0, ly: 0, dir: 0 };
    let (mut sys_paused, mut resumed, mut suspend) = (false, false, false);
    let mut last = pinstant::time::now_us();
    while !input::quit_requested() {
        let pressed = read_input(&mut pad, &mut sys_paused, &mut resumed, &mut suspend);
        let now = pinstant::time::now_us();
        let mut dt = (now - last) as f32 / 1e6;
        last = now;
        if resumed {
            dt = 0.0; // don't count the time the overlay was open
            resumed = false;
        }
        app.update(dt.min(0.1), pressed, sys_paused);
        for s in app.sounds.drain(..) {
            audio.synth.play(s);
        }
        if let Some(s) = app.take_save(sys_paused || suspend) {
            write_save(&s);
        }
        suspend = false;
        app.draw(&mut g);
        gpu.present(&g);
        audio.pump();
    }
    if let Some(s) = app.take_save(true) {
        write_save(&s); // quit from the overlay: keep the board
    }
    audio.close();
    pgl::shutdown();
    0
}

pinstant::main!(main);
