// SPDX-License-Identifier: MIT
//! Shared bits: the error type (Python's SystemExit / OSError behaviour),
//! URL quoting, time, hashing, PNG writing.

use std::io;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

/// How a command ends early: a message for stderr and exit status 1 (Python's
/// `raise SystemExit("...")`), or an I/O error (printed as "<tool>: <error>").
#[derive(Debug)]
pub enum Fail {
    Exit(String),
    Io(io::Error),
}

impl From<io::Error> for Fail {
    fn from(e: io::Error) -> Fail {
        Fail::Io(e)
    }
}

impl std::fmt::Display for Fail {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self {
            Fail::Exit(m) => f.write_str(m),
            Fail::Io(e) => f.write_str(&py_os_error(e)),
        }
    }
}

pub type R<T> = Result<T, Fail>;

pub fn die<T>(m: impl Into<String>) -> R<T> {
    Err(Fail::Exit(m.into()))
}

/// An I/O error as Python prints an OSError: "[WinError N] text" on
/// Windows, "[Errno N] text" elsewhere, "timed out" for a socket timeout.
pub fn py_os_error(e: &io::Error) -> String {
    if let Some(n) = e.raw_os_error() {
        let s = e.to_string();
        let msg = s
            .strip_suffix(&format!(" (os error {n})"))
            .unwrap_or(&s)
            .trim_end();
        if cfg!(windows) {
            if n == 10060 || n == 10035 {
                // WSAETIMEDOUT / WSAEWOULDBLOCK on a socket with a timeout
                return "timed out".into();
            }
            return format!("[WinError {n}] {}", msg.trim_end_matches('.'));
        }
        if n == 11 || n == 35 {
            return "timed out".into();
        }
        return format!("[Errno {n}] {msg}");
    }
    match e.kind() {
        io::ErrorKind::TimedOut | io::ErrorKind::WouldBlock => "timed out".into(),
        _ => e.to_string(),
    }
}

/// `urllib.parse.quote(s, safe='/:')`
pub fn quote(s: &str) -> String {
    let mut o = String::new();
    for b in s.bytes() {
        if b.is_ascii_alphanumeric() || b"_.-~/:".contains(&b) {
            o.push(b as char);
        } else {
            o.push_str(&format!("%{:02X}", b));
        }
    }
    o
}

pub fn now() -> f64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs_f64())
        .unwrap_or(0.0)
}

pub fn now_s() -> i64 {
    now() as i64
}

pub fn sleep(s: f64) {
    if s > 0.0 {
        std::thread::sleep(Duration::from_secs_f64(s));
    }
}

pub fn hostname() -> String {
    gethostname::gethostname().to_string_lossy().into_owned()
}

pub fn sha256_hex(data: &[u8]) -> String {
    use sha2::{Digest, Sha256};
    let d = Sha256::digest(data);
    d.iter().map(|b| format!("{:02x}", b)).collect()
}

pub fn sha256_file(path: &str) -> io::Result<String> {
    use sha2::{Digest, Sha256};
    use std::io::Read;
    let mut f = std::fs::File::open(path)?;
    let mut h = Sha256::new();
    let mut buf = vec![0u8; 1 << 16];
    loop {
        let n = f.read(&mut buf)?;
        if n == 0 {
            break;
        }
        h.update(&buf[..n]);
    }
    Ok(h.finalize().iter().map(|b| format!("{:02x}", b)).collect())
}

pub fn crc32(data: &[u8]) -> u32 {
    static TABLE: std::sync::OnceLock<[u32; 256]> = std::sync::OnceLock::new();
    let t = TABLE.get_or_init(|| {
        let mut t = [0u32; 256];
        for (i, e) in t.iter_mut().enumerate() {
            let mut c = i as u32;
            for _ in 0..8 {
                c = if c & 1 != 0 {
                    0xEDB8_8320 ^ (c >> 1)
                } else {
                    c >> 1
                };
            }
            *e = c;
        }
        t
    });
    let mut c = 0xFFFF_FFFFu32;
    for &b in data {
        c = t[((c ^ b as u32) & 0xFF) as usize] ^ (c >> 8);
    }
    c ^ 0xFFFF_FFFF
}

/// An 8-bit RGB PNG (as pinctl's png_write: filter 0 rows, zlib level 6).
pub fn png_write(path: &str, w: u32, h: u32, rgb: &[u8]) -> io::Result<()> {
    let row = w as usize * 3;
    let mut raw = Vec::with_capacity((row + 1) * h as usize);
    for y in 0..h as usize {
        raw.push(0);
        let s = (y * row).min(rgb.len());
        let e = ((y + 1) * row).min(rgb.len());
        raw.extend_from_slice(&rgb[s..e]);
        raw.resize(raw.len() + row - (e - s), 0);
    }
    fn chunk(out: &mut Vec<u8>, t: &[u8], d: &[u8]) {
        out.extend_from_slice(&(d.len() as u32).to_be_bytes());
        let mut td = t.to_vec();
        td.extend_from_slice(d);
        out.extend_from_slice(&td);
        out.extend_from_slice(&crc32(&td).to_be_bytes());
    }
    let mut out = b"\x89PNG\r\n\x1a\n".to_vec();
    let mut ihdr = vec![];
    ihdr.extend_from_slice(&w.to_be_bytes());
    ihdr.extend_from_slice(&h.to_be_bytes());
    ihdr.extend_from_slice(&[8, 2, 0, 0, 0]);
    chunk(&mut out, b"IHDR", &ihdr);
    chunk(
        &mut out,
        b"IDAT",
        &miniz_oxide::deflate::compress_to_vec_zlib(&raw, 6),
    );
    chunk(&mut out, b"IEND", b"");
    std::fs::write(path, out)
}

/// The base name of a path, splitting on / and (on Windows) \ like os.path.basename.
pub fn basename(p: &str) -> String {
    let seps: &[char] = if cfg!(windows) { &['/', '\\'] } else { &['/'] };
    p.rsplit(seps).next().unwrap_or("").to_string()
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn crc_and_quote() {
        assert_eq!(crc32(b"123456789"), 0xCBF43926);
        assert_eq!(quote("card:/a b/é.txt"), "card:/a%20b/%C3%A9.txt");
        assert_eq!(
            sha256_hex(b"abc"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
    }
}
