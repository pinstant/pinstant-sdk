// hello-rust - Pinstant SDK sample in Rust: 2D framebuffer, text, keyboard.
//   Arrows move the box, Space changes its colour, type letters, Esc exits.
// SPDX-License-Identifier: MIT
#![no_std]

extern crate alloc;

use alloc::string::String;
use pinstant::fb::{Filter, Framebuffer};
use pinstant::input::{self, Key};
use pinstant::{fb_print, pin_log, rgb, sys, time};

const W: i32 = 640;
const H: i32 = 360;

fn game() -> i32 {
    let mut fb = Framebuffer::new(W, H).expect("hello-rust: no framebuffer"); // scaled up by the HVS
    fb.set_filter(Filter::Nearest); // crisp pixels

    let colors = [rgb(255, 200, 40), rgb(80, 220, 120), rgb(90, 160, 255)];
    let (mut x, mut y, mut ci, mut frames) = (304, 164, 0usize, 0u32);
    let mut typed = String::new();
    let t0 = time::seconds();
    pin_log!("hello-rust: started ({})", sys::game_id());

    while !input::quit_requested() {
        input::update();
        if input::pressed(Key::ESCAPE) {
            break;
        }
        if input::down(Key::LEFT) { x -= 4; }
        if input::down(Key::RIGHT) { x += 4; }
        if input::down(Key::UP) { y -= 4; }
        if input::down(Key::DOWN) { y += 4; }
        if input::pressed(Key::SPACE) {
            ci = (ci + 1) % colors.len();
        }
        let shift = input::shift();
        for k in Key::letters() {
            if input::pressed(k) && typed.len() < 39 {
                if let Some(c) = k.to_ascii(shift) {
                    typed.push(c);
                }
            }
        }
        if input::pressed(Key::BACKSPACE) {
            typed.pop();
        }
        x = x.clamp(0, W - 32);
        y = y.clamp(0, H - 32);

        frames += 1;
        let t = time::seconds() - t0;
        let fps = if t > 0.0 { frames as f64 / t } else { 0.0 };
        fb.clear(rgb(16, 24, 48));
        fb.text(16, 16, 3, rgb(255, 255, 255), "Hello, Rust!");
        fb.text(16, 56, 1, rgb(180, 190, 220), "Arrows: move   Space: colour   type letters   Esc: exit");
        fb_print!(fb, 16, 72, 1, rgb(180, 190, 220), "frame {}   {:.1} s   {:.1} fps", frames, t, fps);
        fb_print!(fb, 16, 320, 2, rgb(255, 255, 160), "> {}_", typed);
        fb.rect(x, y, 32, 32, colors[ci]);
        fb.present(); // waits for vsync (blocks while the overlay is open)
    }
    0
}

pinstant::main!(game);
