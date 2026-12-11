//! A tiny 2D layer: the frame is a list of axis-aligned textured quads in
//! 1920x1080 screen pixels (origin top-left) over one RGBA texture (font
//! atlas + anti-aliased discs + a soft glow + a white texel), drawn with
//! alpha blending. The console backend (lib.rs) sends the list to pgl in
//! one batch; the PC harness (host/) rasterises it in software.
//!
//! SPDX-License-Identifier: MIT

#![allow(dead_code)] // a small library: not every helper is used by this game

use alloc::vec;
use alloc::vec::Vec;

use crate::font_atlas as fa;
use crate::m;

pub const SCREEN_W: f32 = 1920.0;
pub const SCREEN_H: f32 = 1080.0;
pub const SAFE_X: f32 = 96.0; // pinstant design system safe margins
pub const SAFE_Y: f32 = 54.0;

pub const TEX_W: usize = fa::ATLAS_W;
pub const TEX_H: usize = fa::ATLAS_H;

/// 0xAARRGGBB
pub type Rgba = u32;
pub const fn hex(c: u32) -> Rgba {
    0xFF00_0000 | c
}
pub fn alpha(c: Rgba, a: f32) -> Rgba {
    let al = ((c >> 24) as f32 * a).clamp(0.0, 255.0);
    (c & 0xFF_FFFF) | (((al + 0.5) as u32) << 24)
}
pub fn mix(a: Rgba, b: Rgba, t: f32) -> Rgba {
    if t <= 0.0 {
        return a;
    }
    if t >= 1.0 {
        return b;
    }
    let mut o = 0;
    for s in [0, 8, 16, 24] {
        let x = ((a >> s) & 255) as f32;
        let y = ((b >> s) & 255) as f32;
        o |= ((x + (y - x) * t + 0.5) as u32) << s;
    }
    o
}

#[derive(Clone, Copy, Debug)]
pub struct Quad {
    pub x0: f32,
    pub y0: f32,
    pub x1: f32,
    pub y1: f32,
    pub u0: f32,
    pub v0: f32,
    pub u1: f32,
    pub v1: f32,
    pub top: Rgba,
    pub bottom: Rgba,
}

#[derive(Clone, Copy)]
pub struct Glyph {
    pub x: i16,
    pub y: i16,
    pub w: i16,
    pub h: i16,
    pub ox: i16,
    pub oy: i16,
    pub adv: f32,
}
pub struct Face {
    pub px: i32,
    pub ascent: i32,
    pub glyphs: [Glyph; 96],
}

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Font {
    Hero,
    Big,
    Ui,
}
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Align {
    Left,
    Center,
    Right,
}

// Shapes live below the glyphs (the font uses rows < 640).
const SHAPES_Y: usize = 640;
const DISC_R: [usize; 5] = [8, 16, 32, 64, 128];
const DISC_X: [usize; 5] = [776, 728, 648, 512, 0];
const GLOW_X: usize = 264;
const GLOW_S: usize = 240;
const WHITE_X: usize = 800;

/// The RGBA texture: upload once.
pub fn build_texture() -> Vec<u8> {
    let mut t = vec![255u8; TEX_W * TEX_H * 4];
    for i in 0..TEX_W * TEX_H {
        t[i * 4 + 3] = fa::ATLAS[i];
    }
    for i in SHAPES_Y * TEX_W..TEX_W * TEX_H {
        t[i * 4 + 3] = 0;
    }
    for d in 0..5 {
        let r = DISC_R[d] as f32;
        let s = DISC_R[d] * 2 + 4;
        for y in 0..s {
            for x in 0..s {
                let dx = x as f32 + 0.5 - (r + 2.0);
                let dy = y as f32 + 0.5 - (r + 2.0);
                let a = (r - m::sqrt(dx * dx + dy * dy) + 0.5).clamp(0.0, 1.0);
                t[((SHAPES_Y + y) * TEX_W + DISC_X[d] + x) * 4 + 3] = (a * 255.0) as u8;
            }
        }
    }
    for y in 0..GLOW_S {
        for x in 0..GLOW_S {
            let dx = (x as f32 + 0.5) / GLOW_S as f32 * 2.0 - 1.0;
            let dy = (y as f32 + 0.5) / GLOW_S as f32 * 2.0 - 1.0;
            let r2 = dx * dx + dy * dy;
            let a = if r2 >= 1.0 { 0.0 } else { m::exp(-r2 * 4.0) * (1.0 - r2) };
            t[((SHAPES_Y + y) * TEX_W + GLOW_X + x) * 4 + 3] = (a * 255.0) as u8;
        }
    }
    for y in 0..16 {
        for x in 0..16 {
            t[((SHAPES_Y + y) * TEX_W + WHITE_X + x) * 4 + 3] = 255;
        }
    }
    t
}

const WU: f32 = (WHITE_X + 8) as f32 / TEX_W as f32;
const WV: f32 = (SHAPES_Y + 8) as f32 / TEX_H as f32;

/// One frame's draw list.
pub struct Gfx {
    pub quads: Vec<Quad>,
    pub clear: Rgba,
}

impl Gfx {
    pub fn new() -> Gfx {
        Gfx { quads: Vec::with_capacity(4096), clear: hex(0) }
    }
    pub fn begin(&mut self, clear: Rgba) {
        self.quads.clear();
        self.clear = clear;
    }
    #[allow(clippy::too_many_arguments)]
    fn q(&mut self, x0: f32, y0: f32, x1: f32, y1: f32, u0: f32, v0: f32, u1: f32, v1: f32, top: Rgba, bottom: Rgba) {
        if (top | bottom) >> 24 == 0 {
            return;
        }
        self.quads.push(Quad { x0, y0, x1, y1, u0, v0, u1, v1, top, bottom });
    }
    pub fn rect(&mut self, x: f32, y: f32, w: f32, h: f32, c: Rgba) {
        if w > 0.0 && h > 0.0 {
            self.q(x, y, x + w, y + h, WU, WV, WU, WV, c, c);
        }
    }
    pub fn vgrad(&mut self, x: f32, y: f32, w: f32, h: f32, top: Rgba, bottom: Rgba) {
        if w > 0.0 && h > 0.0 {
            self.q(x, y, x + w, y + h, WU, WV, WU, WV, top, bottom);
        }
    }
    /// Rounded rectangle (anti-aliased corners), with a vertical gradient.
    pub fn rrect_grad(&mut self, x: f32, y: f32, w: f32, h: f32, r: f32, top: Rgba, bottom: Rgba) {
        if w <= 0.0 || h <= 0.0 {
            return;
        }
        let r = r.min(w / 2.0).min(h / 2.0);
        if r < 1.0 {
            self.vgrad(x, y, w, h, top, bottom);
            return;
        }
        let mut d = 0;
        while d < 4 && (DISC_R[d] as f32) < r * 0.75 {
            d += 1;
        }
        let px = DISC_X[d] as f32;
        let py = SHAPES_Y as f32;
        let s = (DISC_R[d] * 2 + 4) as f32;
        let (tw, th) = (TEX_W as f32, TEX_H as f32);
        let us = [(px + 2.0) / tw, (px + s / 2.0) / tw, (px + s / 2.0) / tw, (px + s - 2.0) / tw];
        let vs = [(py + 2.0) / th, (py + s / 2.0) / th, (py + s / 2.0) / th, (py + s - 2.0) / th];
        let xs = [x, x + r, x + w - r, x + w];
        let ys = [y, y + r, y + h - r, y + h];
        for j in 0..3 {
            if ys[j + 1] <= ys[j] {
                continue;
            }
            let ct = mix(top, bottom, (ys[j] - y) / h);
            let cb = mix(top, bottom, (ys[j + 1] - y) / h);
            for i in 0..3 {
                if xs[i + 1] > xs[i] {
                    self.q(xs[i], ys[j], xs[i + 1], ys[j + 1], us[i], vs[j], us[i + 1], vs[j + 1], ct, cb);
                }
            }
        }
    }
    pub fn rrect(&mut self, x: f32, y: f32, w: f32, h: f32, r: f32, c: Rgba) {
        self.rrect_grad(x, y, w, h, r, c, c);
    }
    pub fn disc(&mut self, cx: f32, cy: f32, r: f32, c: Rgba) {
        self.rrect(cx - r, cy - r, r * 2.0, r * 2.0, r, c);
    }
    pub fn glow(&mut self, cx: f32, cy: f32, r: f32, c: Rgba) {
        let (tw, th) = (TEX_W as f32, TEX_H as f32);
        self.q(
            cx - r,
            cy - r,
            cx + r,
            cy + r,
            GLOW_X as f32 / tw,
            SHAPES_Y as f32 / th,
            (GLOW_X + GLOW_S) as f32 / tw,
            (SHAPES_Y + GLOW_S) as f32 / th,
            c,
            c,
        );
    }

    fn face(f: Font) -> &'static Face {
        match f {
            Font::Hero => &fa::HERO,
            Font::Big => &fa::BIG,
            Font::Ui => &fa::UI,
        }
    }
    pub fn text_width(&self, f: Font, size: f32, s: &str) -> f32 {
        let face = Self::face(f);
        let k = size / face.px as f32;
        s.bytes().filter(|&c| (32..128).contains(&c)).map(|c| face.glyphs[(c - 32) as usize].adv * k).sum()
    }
    /// Text with its baseline at `y`. Returns the x after it.
    pub fn text(&mut self, f: Font, x: f32, y: f32, size: f32, c: Rgba, align: Align, s: &str) -> f32 {
        let face = Self::face(f);
        let k = size / face.px as f32;
        let mut x = match align {
            Align::Left => x,
            Align::Center => x - self.text_width(f, size, s) / 2.0,
            Align::Right => x - self.text_width(f, size, s),
        };
        let (tw, th) = (TEX_W as f32, TEX_H as f32);
        for ch in s.bytes() {
            if !(32..128).contains(&ch) {
                continue;
            }
            let g = &face.glyphs[(ch - 32) as usize];
            if g.w > 4 && g.h > 4 {
                let gx = x + g.ox as f32 * k;
                let gy = y + g.oy as f32 * k;
                self.q(
                    gx,
                    gy,
                    gx + g.w as f32 * k,
                    gy + g.h as f32 * k,
                    g.x as f32 / tw,
                    g.y as f32 / th,
                    (g.x + g.w) as f32 / tw,
                    (g.y + g.h) as f32 / th,
                    c,
                    c,
                );
            }
            x += g.adv * k;
        }
        x
    }
    /// Cap height of a face at `size` (to centre digits vertically).
    pub fn cap_height(&self, f: Font, size: f32) -> f32 {
        let face = Self::face(f);
        let g = &face.glyphs[(b'0' - 32) as usize];
        (g.h - 4) as f32 * size / face.px as f32
    }
}
