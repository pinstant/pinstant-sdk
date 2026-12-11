//! host2048 - run 2048 on a PC for screenshots and quick tests: the same
//! game code (../src) on a virtual 60 Hz clock, its quads rasterised in
//! software, chosen frames written as PPM.
//!
//!   cargo run --release -- <outdir> <frames> [cap=F,F..] [key=F:BITS,..]
//!                          [bot=F] [stopbot] [save=FILE] [seed=N]
//!
//! key=F:BITS presses IN_* bits (game.rs) at frame F. bot=F lets a small
//! expectimax bot play from frame F (one move every 9 frames, so the
//! animations show). save=FILE loads a save file at start; the game's save
//! is written to <outdir>/2048.sav and the sound effects to <outdir>/sound.wav.
//!
//! SPDX-License-Identifier: MIT

extern crate alloc;

#[path = "../../src/font_atlas.rs"]
mod font_atlas;
#[path = "../../src/game.rs"]
mod game;
#[path = "../../src/gfx.rs"]
mod gfx;
#[path = "../../src/m.rs"]
mod m;
#[path = "../../src/snd.rs"]
mod snd;

use std::io::Write;

use game::*;
use gfx::{Gfx, Quad, TEX_H, TEX_W};

const W: usize = 1920;
const H: usize = 1080;

struct Raster {
    tex: Vec<u8>, // alpha only (colour channels are white)
    fb: Vec<f32>,
}

impl Raster {
    fn sample(&self, u: f32, v: f32) -> f32 {
        let x = u * TEX_W as f32 - 0.5;
        let y = v * TEX_H as f32 - 0.5;
        let (x0, y0) = (x.floor() as i32, y.floor() as i32);
        let (fx, fy) = (x - x0 as f32, y - y0 as f32);
        let cx = |x: i32| x.clamp(0, TEX_W as i32 - 1) as usize;
        let cy = |y: i32| y.clamp(0, TEX_H as i32 - 1) as usize;
        let t = |x: i32, y: i32| self.tex[cy(y) * TEX_W + cx(x)] as f32;
        let a = t(x0, y0) * (1.0 - fx) + t(x0 + 1, y0) * fx;
        let b = t(x0, y0 + 1) * (1.0 - fx) + t(x0 + 1, y0 + 1) * fx;
        (a * (1.0 - fy) + b * fy) / 255.0
    }

    fn draw(&mut self, g: &Gfx) {
        let c = g.clear;
        let rgb = [((c >> 16) & 255) as f32 / 255.0, ((c >> 8) & 255) as f32 / 255.0, (c & 255) as f32 / 255.0];
        for p in self.fb.chunks_mut(3) {
            p.copy_from_slice(&rgb);
        }
        for q in &g.quads {
            self.quad(q);
        }
    }

    fn quad(&mut self, q: &Quad) {
        let ix0 = ((q.x0 - 0.5).ceil() as i32).max(0) as usize;
        let ix1 = ((q.x1 - 0.5).ceil() as i32).min(W as i32).max(0) as usize;
        let iy0 = ((q.y0 - 0.5).ceil() as i32).max(0) as usize;
        let iy1 = ((q.y1 - 0.5).ceil() as i32).min(H as i32).max(0) as usize;
        let ch = |c: u32, s: u32| ((c >> s) & 255) as f32 / 255.0;
        for y in iy0..iy1 {
            let ty = (y as f32 + 0.5 - q.y0) / (q.y1 - q.y0);
            let v = q.v0 + (q.v1 - q.v0) * ty;
            let col: [f32; 4] = [16, 8, 0, 24].map(|s| ch(q.top, s) + (ch(q.bottom, s) - ch(q.top, s)) * ty);
            for x in ix0..ix1 {
                let u = q.u0 + (q.u1 - q.u0) * ((x as f32 + 0.5 - q.x0) / (q.x1 - q.x0));
                let a = col[3] * self.sample(u, v);
                let p = &mut self.fb[(y * W + x) * 3..(y * W + x) * 3 + 3];
                for k in 0..3 {
                    p[k] += (col[k] - p[k]) * a;
                }
            }
        }
    }

    fn write_ppm(&self, path: &str) {
        let mut f = std::io::BufWriter::new(std::fs::File::create(path).expect("create frame"));
        write!(f, "P6 {} {} 255\n", W, H).unwrap();
        let bytes: Vec<u8> = self.fb.iter().map(|&c| (c.clamp(0.0, 1.0) * 255.0 + 0.5) as u8).collect();
        f.write_all(&bytes).unwrap();
    }
}

// ---- the screenshot bot: a small expectimax (move, random tile, move) ----
const DIRS: [(u32, Dir); 4] = [(IN_DOWN, Dir::Down), (IN_LEFT, Dir::Left), (IN_RIGHT, Dir::Right), (IN_UP, Dir::Up)];

fn heuristic(b: &[[u8; 4]; 4]) -> f32 {
    // snake-shaped weights towards the bottom-left corner, plus empty cells
    const W: [[f32; 4]; 4] = [[1.0, 2.0, 3.0, 4.0], [12.0, 11.0, 10.0, 9.0], [13.0, 14.0, 15.0, 16.0], [40.0, 30.0, 22.0, 17.0]];
    let mut s = 0.0;
    let mut empty = 0;
    for y in 0..4 {
        for x in 0..4 {
            let e = b[y][x];
            if e == 0 {
                empty += 1;
            } else {
                s += W[y][x] * (1u32 << e) as f32;
            }
        }
    }
    s + empty as f32 * 200.0
}

fn best_after(b: &[[u8; 4]; 4], depth: u32) -> f32 {
    let mut best = -1.0f32;
    for (_, d) in DIRS {
        if let Some(nb) = App::preview(b, d) {
            let v = if depth == 0 { heuristic(&nb) } else { chance(&nb, depth - 1) };
            best = best.max(v);
        }
    }
    if best < 0.0 { 0.0 } else { best }
}

fn chance(b: &[[u8; 4]; 4], depth: u32) -> f32 {
    let (mut sum, mut n) = (0.0, 0);
    for y in 0..4 {
        for x in 0..4 {
            if b[y][x] == 0 {
                for (e, p) in [(1u8, 0.9f32), (2, 0.1)] {
                    let mut c = *b;
                    c[y][x] = e;
                    sum += p * best_after(&c, depth);
                }
                n += 1;
            }
        }
    }
    if n == 0 { heuristic(b) } else { sum / n as f32 }
}

fn bot_move(app: &App) -> u32 {
    let b = app.board();
    let mut best = (IN_OK, -1.0f32);
    for (bit, d) in DIRS {
        if let Some(nb) = App::preview(&b, d) {
            let v = chance(&nb, 1);
            if v > best.1 {
                best = (bit, v);
            }
        }
    }
    best.0
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() < 3 {
        eprintln!("usage: host2048 outdir frames [cap=..] [key=F:BITS,..] [bot=F] [save=FILE] [seed=N]");
        std::process::exit(2);
    }
    let out = args[1].clone();
    let frames: u32 = args[2].parse().unwrap();
    let (mut caps, mut keys, mut bot, mut save, mut seed) = (Vec::new(), Vec::new(), u32::MAX, None, 12345u32);
    let mut stop_bot = false; // stopbot: the bot stops at the first win / game over
    for a in &args[3..] {
        if let Some(v) = a.strip_prefix("cap=") {
            caps = v.split(',').map(|s| s.parse().unwrap()).collect();
        } else if let Some(v) = a.strip_prefix("key=") {
            for k in v.split(',') {
                let (f, b) = k.split_once(':').unwrap();
                keys.push((f.parse::<u32>().unwrap(), b.parse::<u32>().unwrap()));
            }
        } else if let Some(v) = a.strip_prefix("bot=") {
            bot = v.parse().unwrap();
        } else if let Some(v) = a.strip_prefix("save=") {
            save = Some(std::fs::read(v).expect("read save"));
        } else if a == "stopbot" {
            stop_bot = true;
        } else if let Some(v) = a.strip_prefix("seed=") {
            seed = v.parse().unwrap();
        }
    }
    let mut app = App::new(seed, save.as_deref());
    let mut g = Gfx::new();
    let tex = gfx::build_texture();
    let mut r = Raster { tex: (0..TEX_W * TEX_H).map(|i| tex[i * 4 + 3]).collect(), fb: vec![0.0; W * H * 3] };
    let mut synth = snd::Synth::new();
    let mut audio: Vec<i16> = Vec::new(); // every sound effect, as out/sound.wav
    for f in 0..frames {
        let mut pressed = keys.iter().filter(|k| k.0 == f).fold(0, |a, k| a | k.1);
        if f >= bot && (f - bot) % 9 == 0 {
            pressed |= bot_move(&app);
        }
        app.update(1.0 / 60.0, pressed, false);
        for snd in app.sounds.drain(..) {
            synth.play(snd);
        }
        let n = audio.len();
        audio.resize(n + (snd::RATE / 60) as usize, 0);
        synth.render(&mut audio[n..]);
        if let Some(s) = app.take_save(false) {
            std::fs::write(format!("{}/2048.sav", out), s).unwrap();
        }
        if caps.contains(&f) {
            app.draw(&mut g);
            r.draw(&g);
            r.write_ppm(&format!("{}/frame_{:05}.ppm", out, f));
            eprintln!("captured frame {} ({} quads, best tile {}, {:?})", f, g.quads.len(), 1u32 << app.max_tile(), app.status());
        }
        if f >= bot && app.status().0 != "play" && stop_bot {
            eprintln!("bot stopped at frame {}: {:?}, best tile {}", f, app.status(), 1u32 << app.max_tile());
            bot = u32::MAX;
        }
    }
    if let Some(s) = app.take_save(true) {
        std::fs::write(format!("{}/2048.sav", out), s).unwrap();
    }
    let mut wav = Vec::new();
    let len = (audio.len() * 2) as u32;
    wav.extend_from_slice(b"RIFF");
    wav.extend_from_slice(&(36 + len).to_le_bytes());
    wav.extend_from_slice(b"WAVEfmt ");
    for v in [16u32, 1 | (1 << 16), snd::RATE, snd::RATE * 2, 2 | (16 << 16)] {
        wav.extend_from_slice(&v.to_le_bytes());
    }
    wav.extend_from_slice(b"data");
    wav.extend_from_slice(&len.to_le_bytes());
    for v in &audio {
        wav.extend_from_slice(&v.to_le_bytes());
    }
    std::fs::write(format!("{}/sound.wav", out), wav).unwrap();
}
