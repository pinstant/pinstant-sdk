// SPDX-License-Identifier: MIT
//! Reference placeholder renderer; output pixels match tools/pin.py.
use sha2::{Digest, Sha256};
use std::{
    fs,
    path::{Path, PathBuf},
};
type Color = [u8; 4];
fn col(r: u8, g: u8, b: u8) -> Color {
    [r, g, b, 255]
}
struct Canvas {
    w: i32,
    h: i32,
    bpp: usize,
    pixels: Vec<u8>,
}
impl Canvas {
    fn new(w: i32, h: i32, alpha: bool) -> Self {
        let bpp = if alpha { 4 } else { 3 };
        Self {
            w,
            h,
            bpp,
            pixels: vec![0; w as usize * h as usize * bpp],
        }
    }
    fn rect(&mut self, x: i32, y: i32, w: i32, h: i32, color: Color) {
        let (x0, y0, x1, y1) = (x.max(0), y.max(0), (x + w).min(self.w), (y + h).min(self.h));
        for yy in y0..y1 {
            for xx in x0..x1 {
                let o = (yy * self.w + xx) as usize * self.bpp;
                self.pixels[o..o + self.bpp].copy_from_slice(&color[..self.bpp]);
            }
        }
    }
    fn circle(&mut self, cx: i32, cy: i32, r: i32, color: Color) {
        for y in (cy - r).max(0)..(cy + r).min(self.h) {
            let dx = ((r * r - (y - cy).pow(2)) as f64).sqrt() as i32;
            self.rect(cx - dx, y, 2 * dx, 1, color);
        }
    }
    fn gradient(&mut self, a: Color, b: Color, diagonal: bool) {
        let (w, h) = (self.w, self.h);
        for y in 0..h {
            if diagonal {
                for x in (0..w).step_by(8) {
                    let t = ((x as f64 / w as f64 + y as f64 / h as f64) / 2.0).min(1.0);
                    let mut c = [0, 0, 0, 255];
                    for i in 0..3 {
                        c[i] = (a[i] as f64 + (b[i] as f64 - a[i] as f64) * t) as u8;
                    }
                    self.rect(x, y, 8.min(w - x), 1, c);
                }
            } else {
                let t = y as f64 / (h - 1).max(1) as f64;
                let mut c = [0, 0, 0, 255];
                for i in 0..3 {
                    c[i] = (a[i] as f64 + (b[i] as f64 - a[i] as f64) * t) as u8;
                }
                self.rect(0, y, w, 1, c);
            }
        }
    }
    fn text(
        &mut self,
        text: &str,
        scale: i32,
        cx: i32,
        cy: i32,
        color: Color,
        shadow: Option<Color>,
        font: &[[u8; 8]],
    ) {
        let chars: Vec<_> = text
            .chars()
            .take(((self.w - 16) / (8 * scale)).max(1) as usize)
            .collect();
        let x0 = cx - chars.len() as i32 * 8 * scale / 2;
        let y0 = cy - 4 * scale;
        for (c, off) in [(shadow, (scale / 2).max(1)), (Some(color), 0)] {
            if let Some(c) = c {
                for (i, ch) in chars.iter().enumerate() {
                    let code = if (' '..='~').contains(ch) {
                        *ch as usize
                    } else {
                        63
                    };
                    let glyph = font[code - 32];
                    for (row, bits) in glyph.iter().enumerate() {
                        for bit in 0..8 {
                            if bits >> bit & 1 != 0 {
                                self.rect(
                                    x0 + (i as i32 * 8 + bit) * scale + off,
                                    y0 + row as i32 * scale + off,
                                    scale,
                                    scale,
                                    c,
                                );
                            }
                        }
                    }
                }
            }
        }
    }
    fn save(&self, path: &Path) -> Result<(), String> {
        let out = fs::File::create(path).map_err(|e| e.to_string())?;
        let mut encoder = png::Encoder::new(out, self.w as u32, self.h as u32);
        encoder.set_depth(png::BitDepth::Eight);
        encoder.set_color(if self.bpp == 4 {
            png::ColorType::Rgba
        } else {
            png::ColorType::Rgb
        });
        let mut writer = encoder.write_header().map_err(|e| e.to_string())?;
        writer
            .write_image_data(&self.pixels)
            .map_err(|e| e.to_string())
    }
}
fn font(sdk: &Path) -> Result<Vec<[u8; 8]>, String> {
    let text =
        fs::read_to_string(sdk.join("runtime/libpin/font8x8.c")).map_err(|e| e.to_string())?;
    let expr = regex::Regex::new(r"\{ ((?:0x[0-9A-F]{2}, ){7}0x[0-9A-F]{2}) \}").unwrap();
    let mut font = vec![];
    for m in expr.captures_iter(&text) {
        let mut bytes = [0; 8];
        for (i, x) in m[1].split(", ").enumerate() {
            bytes[i] = u8::from_str_radix(&x[2..], 16).map_err(|e| e.to_string())?;
        }
        font.push(bytes);
    }
    if font.len() < 95 {
        return Err("pin: malformed SDK font8x8.c".into());
    }
    Ok(font)
}
fn scale(s: &str, w: i32, max: i32) -> i32 {
    ((w - 32) / (8 * s.chars().count().max(1) as i32))
        .min(max)
        .max(2)
}
fn title_lines(title: &str, w: i32, max: i32) -> (Vec<String>, i32) {
    let sc = scale(title, w, max);
    let words: Vec<_> = title.split_whitespace().collect();
    if sc < 4 && words.len() > 1 {
        let half = words.len().div_ceil(2);
        let lines = vec![words[..half].join(" "), words[half..].join(" ")];
        let longest = lines.iter().max_by_key(|s| s.chars().count()).unwrap();
        let sc = scale(longest, w, max);
        (lines, sc)
    } else {
        (vec![title.into()], sc)
    }
}
fn shapes(canvas: &mut Canvas, x0: i32, hash: &[u8], accent: Color, c1: Color, c2: Color) {
    for i in 0..6 {
        let r = canvas.h / 8 + hash[10 + i] as i32 * canvas.h / 900;
        let cx = x0 + hash[16 + i] as i32 * (canvas.w - x0) / 256;
        let cy = canvas.h / 6 + (hash[22 + i] as i32 * canvas.h * 2 / 3) / 256;
        let k = 0.35 + i as f64 * 0.1;
        let mut c = [0, 0, 0, 255];
        for j in 0..3 {
            c[j] = (accent[j] as f64 * k + c1[j] as f64 * (1.0 - k)) as u8;
        }
        canvas.circle(cx, cy, r, c);
    }
    canvas.rect(
        0,
        canvas.h - canvas.h / 10,
        canvas.w,
        canvas.h / 10,
        col(c2[0] / 2, c2[1] / 2, c2[2] / 2),
    );
}
pub fn make(
    sdk: &Path,
    media: &Path,
    title: &str,
    creator: &str,
    seed: &str,
    keys: Option<&[&str]>,
    force: bool,
) -> Result<Vec<PathBuf>, String> {
    fs::create_dir_all(media).map_err(|e| e.to_string())?;
    let hash = Sha256::digest(seed.as_bytes());
    let c1 = col(hash[0] / 3, hash[1] / 3, 60 + hash[2] / 3);
    let c2 = col(hash[3] / 6, hash[4] / 6, hash[5] / 6);
    let accent = col(155 + hash[6] / 3, 120 + hash[7] / 3, 60 + hash[8] / 4);
    let white = col(255, 255, 255);
    let black = col(0, 0, 0);
    let font = font(sdk)?;
    let mut wrote = vec![];
    for key in ["icon", "hero", "logo", "card", "cover"] {
        let path = media.join(format!("{key}.png"));
        if keys.is_some_and(|keys| !keys.contains(&key)) || (!force && path.exists()) {
            continue;
        }
        let mut cv = match key {
            "icon" => Canvas::new(512, 512, false),
            "hero" => Canvas::new(1920, 1080, false),
            "card" => Canvas::new(1280, 720, false),
            "cover" => Canvas::new(600, 900, false),
            _ => {
                let (lines, sc) = title_lines(title, 1280, 12);
                let lh = 10 * sc;
                Canvas::new(
                    (lines.iter().map(|s| s.chars().count()).max().unwrap_or(0) as i32 * 8 * sc
                        + 8)
                    .min(1280),
                    (lines.len() as i32 * lh).min(400),
                    true,
                )
            }
        };
        match key {
            "icon" => {
                cv.gradient(c1, c2, true);
                cv.circle(256, 256, 170, accent);
                let letter = title
                    .trim()
                    .chars()
                    .next()
                    .map(|c| c.to_uppercase().to_string())
                    .unwrap_or("?".into());
                cv.text(&letter, 24, 256, 256, white, Some(black), &font);
            }
            "hero" => {
                cv.gradient(c2, c1, true);
                shapes(&mut cv, 960, &hash, accent, c1, c2);
            }
            "logo" => {
                let (lines, sc) = title_lines(title, 1280, 12);
                let lh = 10 * sc;
                for (i, line) in lines.iter().enumerate() {
                    cv.text(
                        line,
                        sc,
                        cv.w / 2,
                        lh / 2 + i as i32 * lh,
                        white,
                        Some([0, 0, 0, 200]),
                        &font,
                    );
                }
            }
            "card" => {
                cv.gradient(c1, c2, false);
                shapes(&mut cv, 0, &hash, accent, c1, c2);
                let (lines, sc) = title_lines(title, 1280, 12);
                for (i, line) in lines.iter().enumerate() {
                    let dy =
                        ((i as f64 - (lines.len() as f64 - 1.0) / 2.0) * 10.0 * sc as f64) as i32;
                    cv.text(line, sc, 640, 360 + dy, white, Some(black), &font);
                }
                if !creator.is_empty() {
                    cv.text(creator, 3, 640, 680, col(220, 220, 230), None, &font);
                }
            }
            "cover" => {
                cv.gradient(c1, c2, false);
                shapes(&mut cv, 0, &hash, accent, c1, c2);
                let (lines, sc) = title_lines(title, 600, 8);
                for (i, line) in lines.iter().enumerate() {
                    cv.text(
                        line,
                        sc,
                        300,
                        200 + i as i32 * 10 * sc,
                        white,
                        Some(black),
                        &font,
                    );
                }
            }
            _ => unreachable!(),
        }
        cv.save(&path)?;
        wrote.push(path);
    }
    Ok(wrote)
}
