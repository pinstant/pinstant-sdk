//! 2048: the rules, the animations and the drawing. Platform-free: lib.rs
//! (console) and host/ (PC harness) feed it input bits and a frame time,
//! and draw the quads it produces.
//!
//! Our own implementation of the game; the original 2048 is by Gabriele
//! Cirulli (https://github.com/gabrielecirulli/2048, MIT), itself based on
//! 1024 by Veewo Studio and similar in concept to Threes.
//!
//! SPDX-License-Identifier: MIT

use alloc::string::String;
use alloc::vec::Vec;
use core::fmt::Write;

use crate::gfx::*;
use crate::m;
use crate::snd::Sound;

// ------------------------------------------------------------------ input
pub const IN_UP: u32 = 1;
pub const IN_DOWN: u32 = 2;
pub const IN_LEFT: u32 = 4;
pub const IN_RIGHT: u32 = 8;
pub const IN_OK: u32 = 16;
pub const IN_UNDO: u32 = 32;
pub const IN_PAUSE: u32 = 64;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Dir {
    Up,
    Down,
    Left,
    Right,
}

// ------------------------------------------------------------------ look
const VOID: Rgba = hex(0x0d0b10);
const CARBON: Rgba = hex(0x17141c);
const GRAPHITE: Rgba = hex(0x25212b);
const SLATE: Rgba = hex(0x39333f);
const MIST: Rgba = hex(0xb8b2c0);
const WHITE: Rgba = hex(0xffffff);
const RASP_L: Rgba = hex(0xc55a81);
const RASP: Rgba = hex(0xa32258);
const RASP_D: Rgba = hex(0x691536);
const GOLD: Rgba = hex(0xf2b84b);

/// Tile colours by exponent: graphite -> raspberry -> warm gold, then the
/// info blue and success green past 2048 (2048's own accent palette).
fn tile_colors(e: u8) -> (Rgba, Rgba) {
    match e {
        1 => (hex(0x342e3c), hex(0xe9e5ef)),
        2 => (hex(0x433a4d), WHITE),
        3 => (hex(0x5e2f4b), WHITE),
        4 => (hex(0x7d2953), WHITE),
        5 => (RASP, WHITE),
        6 => (RASP_L, WHITE),
        7 => (hex(0xe8807f), VOID),
        8 => (hex(0xf09b66), VOID),
        9 => (GOLD, VOID),
        10 => (hex(0xf7d36d), VOID),
        11 => (hex(0xffe596), VOID),
        12 => (hex(0x65a9ef), VOID),
        13 => (hex(0x48c78e), VOID),
        _ => (WHITE, VOID),
    }
}

// ------------------------------------------------------------------ layout
const N: usize = 4;
const BOARD: f32 = 880.0;
const GAP: f32 = 24.0;
const TILE: f32 = (BOARD - GAP * 5.0) / 4.0; // 190
const BX: f32 = SCREEN_W - 160.0 - BOARD; // 880
const BY: f32 = (SCREEN_H - BOARD) / 2.0; // 100
const LX: f32 = SAFE_X + 40.0; // left column

fn cell_xy(x: f32, y: f32) -> (f32, f32) {
    (BX + GAP + x * (TILE + GAP), BY + GAP + y * (TILE + GAP))
}

// ------------------------------------------------------------------ timing
const T_SLIDE: f32 = 0.10;
const T_POP: f32 = 0.18;
const SAVE_IDLE: f32 = 1.5;

#[derive(Clone, Copy)]
struct Slide {
    e: u8,
    fx: u8,
    fy: u8,
    tx: u8,
    ty: u8,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum State {
    Play,
    Menu,
    Won,
    Over,
}

#[derive(Clone, Copy)]
struct Popup {
    t: f32,
    v: u32,
}

pub const SAVE_LEN: usize = 40;
const SAVE_MAGIC: &[u8; 4] = b"2048";
const SAVE_VERSION: u8 = 1;

#[derive(Clone, Copy)]
struct Snapshot {
    b: [[u8; N]; N],
    score: u32,
    moves: u32,
}

pub struct App {
    b: [[u8; N]; N],
    score: u32,
    best: u32,
    moves: u32,
    won: bool,        // reached 2048 this game
    undo: Option<Snapshot>,
    // animation
    slides: Vec<Slide>,
    anim: f32,        // time since the last move
    pop: [[f32; N]; N], // >0: merged here (pop), <0: spawned here (grow)
    shake: f32,
    shown_score: f32,
    popups: [Popup; 6],
    // ui
    state: State,
    state_t: f32,
    sel: usize,
    t: f32,
    rng: u32,
    dirty: bool,
    idle: f32,
    queued: Option<Dir>,
    pub sounds: Vec<Sound>,
}

impl App {
    pub fn new(seed: u32, save: Option<&[u8]>) -> App {
        let mut a = App {
            b: [[0; N]; N],
            score: 0,
            best: 0,
            moves: 0,
            won: false,
            undo: None,
            slides: Vec::new(),
            anim: 10.0,
            pop: [[0.0; N]; N],
            shake: 0.0,
            shown_score: 0.0,
            popups: [Popup { t: 0.0, v: 0 }; 6],
            state: State::Play,
            state_t: 0.0,
            sel: 0,
            t: 0.0,
            rng: seed | 1,
            dirty: false,
            idle: 0.0,
            queued: None,
            sounds: Vec::new(),
        };
        if !save.map(|s| a.load(s)).unwrap_or(false) {
            a.new_game();
        }
        a.shown_score = a.score as f32;
        if !a.can_move_any() {
            a.state = State::Over;
        }
        a
    }

    // -------------------------------------------------------------- save
    fn load(&mut self, s: &[u8]) -> bool {
        if s.len() < SAVE_LEN || &s[0..4] != SAVE_MAGIC || s[4] != SAVE_VERSION {
            return false;
        }
        let u = |i: usize| u32::from_le_bytes([s[i], s[i + 1], s[i + 2], s[i + 3]]);
        self.best = u(8);
        self.score = u(12);
        self.moves = u(16);
        self.won = s[5] != 0;
        let mut tiles = 0;
        for i in 0..16 {
            let e = s[20 + i];
            if e > 17 {
                return false;
            }
            self.b[i / 4][i % 4] = e;
            tiles += (e != 0) as u32;
        }
        if tiles == 0 {
            self.new_game();
        }
        true
    }
    pub fn save_bytes(&self) -> [u8; SAVE_LEN] {
        let mut s = [0u8; SAVE_LEN];
        s[0..4].copy_from_slice(SAVE_MAGIC);
        s[4] = SAVE_VERSION;
        s[5] = self.won as u8;
        s[8..12].copy_from_slice(&self.best.to_le_bytes());
        s[12..16].copy_from_slice(&self.score.to_le_bytes());
        s[16..20].copy_from_slice(&self.moves.to_le_bytes());
        for i in 0..16 {
            s[20 + i] = self.b[i / 4][i % 4];
        }
        s
    }
    /// The save to write now, if any: after a short idle period following a
    /// change, or at once when `force` (pause, quit, suspend).
    pub fn take_save(&mut self, force: bool) -> Option<[u8; SAVE_LEN]> {
        if self.dirty && (force || self.idle >= SAVE_IDLE) {
            self.dirty = false;
            Some(self.save_bytes())
        } else {
            None
        }
    }

    // -------------------------------------------------------------- rules
    fn rnd(&mut self) -> u32 {
        let mut x = self.rng;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        self.rng = x;
        x
    }
    fn spawn(&mut self) {
        let mut free = [(0u8, 0u8); 16];
        let mut n = 0;
        for y in 0..N {
            for x in 0..N {
                if self.b[y][x] == 0 {
                    free[n] = (x as u8, y as u8);
                    n += 1;
                }
            }
        }
        if n == 0 {
            return;
        }
        let (x, y) = free[(self.rnd() % n as u32) as usize];
        self.b[y as usize][x as usize] = if self.rnd() % 10 == 0 { 2 } else { 1 };
        self.pop[y as usize][x as usize] = -1.0;
    }
    pub fn new_game(&mut self) {
        self.b = [[0; N]; N];
        self.score = 0;
        self.moves = 0;
        self.won = false;
        self.undo = None;
        self.slides.clear();
        self.pop = [[0.0; N]; N];
        self.spawn();
        self.spawn();
        self.anim = T_SLIDE; // spawns grow in at once
        self.state = State::Play;
        self.dirty = true;
    }

    /// Cells of line `i` from the leading edge for a move towards `d`.
    fn line(d: Dir, i: usize, k: usize) -> (usize, usize) {
        match d {
            Dir::Left => (k, i),
            Dir::Right => (N - 1 - k, i),
            Dir::Up => (i, k),
            Dir::Down => (i, N - 1 - k),
        }
    }

    /// Apply a move to `b`; returns (moved, points, slides, merged cells).
    fn slide(b: &mut [[u8; N]; N], d: Dir, slides: Option<&mut Vec<Slide>>, merged: &mut [[bool; N]; N]) -> (bool, u32) {
        let mut out = [[0u8; N]; N];
        let mut moved = false;
        let mut pts = 0;
        let mut list = slides;
        for i in 0..N {
            let mut t = 0usize; // next free slot
            let mut last: Option<(usize, u8, bool)> = None; // slot, exp, merged
            for k in 0..N {
                let (x, y) = Self::line(d, i, k);
                let e = b[y][x];
                if e == 0 {
                    continue;
                }
                let target;
                match last {
                    Some((slot, le, false)) if le == e => {
                        let (tx, ty) = Self::line(d, i, slot);
                        out[ty][tx] = e + 1;
                        merged[ty][tx] = true;
                        pts += 1u32 << (e + 1);
                        last = Some((slot, e + 1, true));
                        target = slot;
                    }
                    _ => {
                        let (tx, ty) = Self::line(d, i, t);
                        out[ty][tx] = e;
                        last = Some((t, e, false));
                        target = t;
                        t += 1;
                    }
                }
                let (tx, ty) = Self::line(d, i, target);
                if (tx, ty) != (x, y) {
                    moved = true;
                }
                if let Some(l) = list.as_deref_mut() {
                    l.push(Slide { e, fx: x as u8, fy: y as u8, tx: tx as u8, ty: ty as u8 });
                }
            }
        }
        *b = out;
        (moved, pts)
    }

    /// The board after a move (before the new tile), if the move changes it.
    #[allow(dead_code)] // the PC harness's bot
    pub fn preview(b: &[[u8; N]; N], d: Dir) -> Option<[[u8; N]; N]> {
        let mut b2 = *b;
        let mut m = [[false; N]; N];
        if Self::slide(&mut b2, d, None, &mut m).0 { Some(b2) } else { None }
    }
    #[allow(dead_code)]
    pub fn board(&self) -> [[u8; N]; N] {
        self.b
    }
    pub fn can_move(&self, d: Dir) -> bool {
        let mut b = self.b;
        let mut m = [[false; N]; N];
        Self::slide(&mut b, d, None, &mut m).0
    }
    fn can_move_any(&self) -> bool {
        [Dir::Up, Dir::Down, Dir::Left, Dir::Right].iter().any(|&d| self.can_move(d))
    }
    /// For tests and the PC harness.
    #[allow(dead_code)]
    pub fn status(&self) -> (&'static str, u32, u32) {
        let st = match self.state {
            State::Play => "play",
            State::Menu => "menu",
            State::Won => "won",
            State::Over => "over",
        };
        (st, self.score, self.moves)
    }
    pub fn max_tile(&self) -> u8 {
        self.b.iter().flatten().copied().max().unwrap_or(0)
    }

    fn do_move(&mut self, d: Dir) {
        let before = Snapshot { b: self.b, score: self.score, moves: self.moves };
        let mut b = self.b;
        let mut merged = [[false; N]; N];
        let mut slides = core::mem::take(&mut self.slides);
        slides.clear();
        let (moved, pts) = Self::slide(&mut b, d, Some(&mut slides), &mut merged);
        self.slides = slides;
        if !moved {
            self.slides.clear();
            self.shake = 1.0;
            self.sounds.push(Sound::Bump);
            return;
        }
        self.undo = Some(before);
        self.b = b;
        self.moves += 1;
        self.score += pts;
        self.best = self.best.max(self.score);
        self.anim = 0.0;
        self.pop = [[0.0; N]; N];
        let mut top = 0;
        for y in 0..N {
            for x in 0..N {
                if merged[y][x] {
                    self.pop[y][x] = 1.0;
                    top = top.max(self.b[y][x]);
                }
            }
        }
        if pts > 0 {
            // newest on top: older ones fade out faster
            for p in self.popups.iter_mut() {
                p.t = p.t.min(0.3);
            }
            if let Some(p) = self.popups.iter_mut().find(|p| p.t <= 0.0) {
                *p = Popup { t: 1.0, v: pts };
            }
            self.sounds.push(Sound::Merge(top));
        } else {
            self.sounds.push(Sound::Slide);
        }
        self.spawn();
        self.dirty = true;
        self.idle = 0.0;
        if !self.won && self.max_tile() >= 11 {
            self.won = true;
            self.enter(State::Won);
            self.sounds.push(Sound::Win);
        } else if !self.can_move_any() {
            self.enter(State::Over);
            self.sounds.push(Sound::Lose);
        }
    }

    fn do_undo(&mut self) {
        if let Some(s) = self.undo.take() {
            self.b = s.b;
            self.score = s.score;
            self.moves = s.moves;
            self.slides.clear();
            self.pop = [[0.0; N]; N];
            self.anim = 10.0;
            self.dirty = true;
            self.idle = 0.0;
            self.sounds.push(Sound::Undo);
            self.state = State::Play;
        } else {
            self.shake = 1.0;
            self.sounds.push(Sound::Bump);
        }
    }

    fn enter(&mut self, s: State) {
        self.state = s;
        self.state_t = 0.0;
        self.sel = 0;
    }

    fn menu_items(&self) -> &'static [&'static str] {
        match self.state {
            State::Menu => &["Resume", "Undo", "New game"],
            State::Won => &["Keep going", "New game"],
            State::Over => &["Undo", "New game"],
            State::Play => &[],
        }
    }

    // -------------------------------------------------------------- update
    /// `pressed`: IN_* bits that went down this frame. `system_pause`: the
    /// console's overlay opened (PAUSED event).
    pub fn update(&mut self, dt: f32, pressed: u32, system_pause: bool) {
        self.t += dt;
        self.state_t += dt;
        self.anim += dt;
        self.idle += dt;
        self.shake = (self.shake - dt * 4.0).max(0.0);
        self.shown_score += (self.score as f32 - self.shown_score) * (1.0 - m::exp(-dt * 12.0));
        if (self.score as f32 - self.shown_score).abs() < 0.5 {
            self.shown_score = self.score as f32;
        }
        for p in self.popups.iter_mut() {
            p.t -= dt * 1.2;
        }
        if self.state == State::Play && system_pause {
            self.enter(State::Menu);
            return;
        }
        let dir = if pressed & IN_UP != 0 {
            Some(Dir::Up)
        } else if pressed & IN_DOWN != 0 {
            Some(Dir::Down)
        } else if pressed & IN_LEFT != 0 {
            Some(Dir::Left)
        } else if pressed & IN_RIGHT != 0 {
            Some(Dir::Right)
        } else {
            None
        };
        match self.state {
            State::Play => {
                if pressed & IN_PAUSE != 0 {
                    self.enter(State::Menu);
                    self.sounds.push(Sound::Select);
                    return;
                }
                if pressed & IN_UNDO != 0 {
                    self.do_undo();
                    return;
                }
                // A move during an animation finishes it first (feels snappy).
                if let Some(d) = dir.or(self.queued.take()) {
                    if self.anim < T_SLIDE * 0.6 {
                        self.queued = Some(d);
                    } else {
                        self.anim = self.anim.max(T_SLIDE + T_POP);
                        self.do_move(d);
                    }
                }
            }
            _ => {
                let items = self.menu_items().len();
                if self.state_t < 0.25 {
                    return; // don't skip a fresh overlay by accident
                }
                if pressed & IN_UP != 0 {
                    self.sel = (self.sel + items - 1) % items;
                    self.sounds.push(Sound::Select);
                }
                if pressed & IN_DOWN != 0 {
                    self.sel = (self.sel + 1) % items;
                    self.sounds.push(Sound::Select);
                }
                if self.state == State::Menu && pressed & (IN_PAUSE | IN_UNDO) != 0 {
                    self.state = State::Play;
                    return;
                }
                if pressed & IN_OK != 0 {
                    let item = self.menu_items()[self.sel];
                    self.sounds.push(Sound::Select);
                    match item {
                        "Resume" | "Keep going" => self.state = State::Play,
                        "Undo" => self.do_undo(),
                        _ => self.new_game(),
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------- draw
    fn tile(&self, g: &mut Gfx, e: u8, x: f32, y: f32, scale: f32) {
        let (bg, fg) = tile_colors(e);
        let s = TILE * scale;
        let (px, py) = (x + (TILE - s) / 2.0, y + (TILE - s) / 2.0);
        if e >= 7 {
            let k = ((e as f32 - 6.0) / 5.0).min(1.0);
            g.glow(x + TILE / 2.0, y + TILE / 2.0, TILE * (0.9 + 0.3 * k) * scale, alpha(bg, 0.25 + 0.3 * k));
        }
        g.rrect_grad(px, py, s, s, 22.0 * scale, mix(bg, WHITE, 0.10), mix(bg, VOID, 0.10));
        g.rrect(px + 6.0 * scale, py + 3.0 * scale, s - 12.0 * scale, 3.0 * scale, 1.5, alpha(WHITE, 0.10));
        let mut num = String::new();
        let _ = write!(num, "{}", 1u64 << e);
        let size = match num.len() {
            1 | 2 => 100.0,
            3 => 84.0,
            4 => 60.0,
            _ => 52.0,
        } * scale;
        let cap = g.cap_height(Font::Hero, size);
        g.text(Font::Hero, x + TILE / 2.0, y + TILE / 2.0 + cap / 2.0, size, fg, Align::Center, &num);
    }

    fn draw_board(&self, g: &mut Gfx) {
        let sh = self.shake * self.shake;
        let ox = sh * 10.0 * m::sin(self.t * 90.0);
        g.glow(BX + BOARD / 2.0, BY + BOARD / 2.0, 900.0, alpha(RASP_D, 0.45));
        g.rrect(BX - 2.0 + ox, BY - 2.0, BOARD + 4.0, BOARD + 4.0, 34.0, SLATE);
        g.rrect(BX + ox, BY, BOARD, BOARD, 32.0, CARBON);
        for y in 0..N {
            for x in 0..N {
                let (px, py) = cell_xy(x as f32, y as f32);
                g.rrect(px + ox, py, TILE, TILE, 22.0, GRAPHITE);
            }
        }
        let sliding = self.anim < T_SLIDE && !self.slides.is_empty();
        if sliding {
            let k = m::ease_out_cubic(self.anim / T_SLIDE);
            for s in &self.slides {
                let x = s.fx as f32 + (s.tx as f32 - s.fx as f32) * k;
                let y = s.fy as f32 + (s.ty as f32 - s.fy as f32) * k;
                let (px, py) = cell_xy(x, y);
                self.tile(g, s.e, px + ox, py, 1.0);
            }
            return;
        }
        let t = self.anim - T_SLIDE;
        for y in 0..N {
            for x in 0..N {
                let e = self.b[y][x];
                if e == 0 {
                    continue;
                }
                let p = self.pop[y][x];
                let scale = if p > 0.0 && t < T_POP {
                    1.0 + 0.14 * m::sin(core::f32::consts::PI * t / T_POP)
                } else if p < 0.0 && t < T_POP {
                    m::ease_out_back(t / T_POP).max(0.0)
                } else {
                    1.0
                };
                if scale <= 0.01 {
                    continue;
                }
                let (px, py) = cell_xy(x as f32, y as f32);
                self.tile(g, e, px + ox, py, scale);
            }
        }
    }

    fn score_card(&self, g: &mut Gfx, x: f32, y: f32, w: f32, label: &str, v: u32, accent: Rgba) {
        g.rrect(x, y, w, 132.0, 24.0, CARBON);
        g.rrect(x + 24.0, y + 22.0, 36.0, 5.0, 2.5, accent);
        g.text(Font::Ui, x + 24.0, y + 56.0, 22.0, MIST, Align::Left, label);
        let mut s = String::new();
        let _ = write!(s, "{}", v);
        g.text(Font::Big, x + 24.0, y + 112.0, 52.0, WHITE, Align::Left, &s);
    }

    fn keycap_row(&self, g: &mut Gfx, x: f32, y: f32, key: &str, what: &str) {
        let kw = g.text_width(Font::Ui, 22.0, key) + 28.0;
        g.rrect(x, y - 30.0, kw, 42.0, 10.0, SLATE);
        g.rrect(x, y - 30.0, kw, 38.0, 10.0, GRAPHITE);
        g.text(Font::Ui, x + 14.0, y - 1.0, 22.0, WHITE, Align::Left, key);
        g.text(Font::Ui, x + kw + 14.0, y, 24.0, MIST, Align::Left, what);
    }

    fn draw_side(&self, g: &mut Gfx) {
        // wordmark
        g.text(Font::Hero, LX - 6.0, 268.0, 170.0, WHITE, Align::Left, "2048");
        g.rrect(LX, 300.0, 84.0, 8.0, 4.0, RASP_L);
        g.text(Font::Ui, LX, 360.0, 30.0, MIST, Align::Left, "Join the tiles, get to 2048!");
        // scores
        self.score_card(g, LX, 410.0, 300.0, "SCORE", self.shown_score as u32, RASP_L);
        self.score_card(g, LX + 324.0, 410.0, 300.0, "BEST", self.best, GOLD);
        for p in &self.popups {
            if p.t > 0.0 {
                let mut s = String::new();
                let _ = write!(s, "+{}", p.v);
                let k = 1.0 - p.t;
                g.text(Font::Big, LX + 276.0, 470.0 - 60.0 * m::ease_out_cubic(k), 36.0, alpha(RASP_L, p.t.min(0.5) * 2.0), Align::Right, &s);
            }
        }
        // controls
        let y = 650.0;
        self.keycap_row(g, LX, y, "Arrows / WASD", "slide the tiles");
        self.keycap_row(g, LX, y + 64.0, "Backspace", "undo one move");
        self.keycap_row(g, LX, y + 128.0, "Esc", "menu");
        let mut s = String::new();
        let _ = write!(s, "Moves  {}", self.moves);
        g.text(Font::Ui, LX, y + 210.0, 24.0, alpha(MIST, 0.8), Align::Left, &s);
        // credit (the original game)
        g.text(Font::Ui, LX, SCREEN_H - SAFE_Y - 10.0, 20.0, alpha(MIST, 0.6), Align::Left,
               "Based on 2048 by Gabriele Cirulli");
    }

    fn draw_overlay(&self, g: &mut Gfx) {
        if self.state == State::Play {
            return;
        }
        let a = m::ease_out_cubic(self.state_t * 4.0);
        let (title, sub, accent): (&str, String, Rgba) = match self.state {
            State::Menu => ("PAUSED", String::new(), RASP_L),
            State::Won => ("YOU WIN!", String::from("You made 2048."), GOLD),
            _ => {
                let mut s = String::new();
                let _ = write!(s, "Score {}", self.score);
                ("GAME OVER", s, RASP_L)
            }
        };
        // cover the board only: the scores stay readable
        g.rrect(BX, BY, BOARD, BOARD, 32.0, alpha(VOID, 0.72 * a));
        let cx = BX + BOARD / 2.0;
        let items = self.menu_items();
        let h = 150.0 + if sub.is_empty() { 0.0 } else { 50.0 } + items.len() as f32 * 82.0 + 40.0;
        let y0 = BY + (BOARD - h) / 2.0 + (1.0 - a) * 30.0;
        g.glow(cx, y0 + h / 2.0, 520.0, alpha(accent, 0.25 * a));
        g.rrect(cx - 282.0, y0 - 2.0, 564.0, h + 4.0, 30.0, alpha(SLATE, a));
        g.rrect(cx - 280.0, y0, 560.0, h, 28.0, alpha(CARBON, 0.96 * a));
        g.vgrad(cx - 240.0, y0, 480.0, 4.0, alpha(accent, a), alpha(RASP, a));
        g.text(Font::Big, cx, y0 + 100.0, 60.0, alpha(if self.state == State::Won { GOLD } else { WHITE }, a), Align::Center, title);
        let mut y = y0 + 150.0;
        if !sub.is_empty() {
            g.text(Font::Ui, cx, y + 8.0, 28.0, alpha(MIST, a), Align::Center, &sub);
            y += 50.0;
        }
        for (i, it) in items.iter().enumerate() {
            let disabled = *it == "Undo" && self.undo.is_none();
            let (bx, w) = (cx - 200.0, 400.0);
            if i == self.sel {
                g.rrect(bx - 3.0, y - 3.0, w + 6.0, 70.0, 20.0, alpha(RASP_L, a));
                g.rrect_grad(bx, y, w, 64.0, 18.0, alpha(RASP, a), alpha(RASP_D, a));
            } else {
                g.rrect(bx, y, w, 64.0, 18.0, alpha(GRAPHITE, a));
            }
            let c = if disabled { alpha(MIST, 0.45 * a) } else if i == self.sel { alpha(WHITE, a) } else { alpha(MIST, a) };
            g.text(Font::Ui, cx, y + 44.0, 28.0, c, Align::Center, it);
            y += 82.0;
        }
    }

    pub fn draw(&self, g: &mut Gfx) {
        g.begin(VOID);
        g.vgrad(0.0, 0.0, SCREEN_W, SCREEN_H, VOID, hex(0x141119));
        self.draw_side(g);
        self.draw_board(g);
        self.draw_overlay(g);
    }
}
