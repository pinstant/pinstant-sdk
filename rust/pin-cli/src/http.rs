// SPDX-License-Identifier: MIT
//! A minimal HTTP/1.1 client over plain TCP for the console's remote-tools
//! service (port 7800, no TLS): one request per connection, bodies by
//! Content-Length, chunked, or up to the close; streamed reads for big files.

use std::io::{self, BufRead, BufReader, Read, Write};
use std::net::{TcpStream, ToSocketAddrs};
use std::time::Duration;

pub enum Body<'a> {
    None,
    Bytes(&'a [u8]),
    /// a reader and its length (sent as Content-Length)
    Reader(&'a mut dyn Read, u64),
}

enum Mode {
    Length(u64),
    Chunked { left: u64, done: bool },
    Close,
}

pub struct Resp {
    pub status: u16,
    pub reason: String,
    pub headers: Vec<(String, String)>,
    rd: BufReader<TcpStream>,
    mode: Mode,
}

impl Resp {
    pub fn header(&self, name: &str) -> Option<&str> {
        self.headers
            .iter()
            .find(|(k, _)| k.eq_ignore_ascii_case(name))
            .map(|(_, v)| v.as_str())
    }

    pub fn read_all(&mut self) -> io::Result<Vec<u8>> {
        let mut v = vec![];
        let mut buf = vec![0u8; 65536];
        loop {
            let n = self.read(&mut buf)?;
            if n == 0 {
                return Ok(v);
            }
            v.extend_from_slice(&buf[..n]);
        }
    }
}

impl Read for Resp {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        match &mut self.mode {
            Mode::Length(left) => {
                if *left == 0 {
                    return Ok(0);
                }
                let want = (*left).min(buf.len() as u64) as usize;
                let n = self.rd.read(&mut buf[..want])?;
                if n == 0 {
                    return Err(io::Error::new(
                        io::ErrorKind::UnexpectedEof,
                        "IncompleteRead",
                    ));
                }
                *left -= n as u64;
                Ok(n)
            }
            Mode::Close => self.rd.read(buf),
            Mode::Chunked { left, done } => {
                if *done {
                    return Ok(0);
                }
                if *left == 0 {
                    let mut line = String::new();
                    self.rd.read_line(&mut line)?;
                    let sz = line.trim().split(';').next().unwrap_or("");
                    let sz = u64::from_str_radix(sz.trim(), 16).map_err(|_| {
                        io::Error::new(io::ErrorKind::InvalidData, "bad chunk size")
                    })?;
                    if sz == 0 {
                        loop {
                            // trailers up to the blank line
                            let mut t = String::new();
                            if self.rd.read_line(&mut t)? == 0 || t.trim().is_empty() {
                                break;
                            }
                        }
                        *done = true;
                        return Ok(0);
                    }
                    *left = sz;
                }
                let want = (*left).min(buf.len() as u64) as usize;
                let n = self.rd.read(&mut buf[..want])?;
                if n == 0 {
                    return Err(io::Error::new(
                        io::ErrorKind::UnexpectedEof,
                        "IncompleteRead",
                    ));
                }
                *left -= n as u64;
                if *left == 0 {
                    let mut crlf = String::new();
                    self.rd.read_line(&mut crlf)?;
                }
                Ok(n)
            }
        }
    }
}

/// Connect with a timeout (each resolved address in turn); the stream gets
/// the same timeout for reads and writes, like Python's socket timeout.
pub fn connect(host: &str, port: u16, timeout: Duration) -> io::Result<TcpStream> {
    let mut last = io::Error::new(io::ErrorKind::NotFound, "[Errno 11001] getaddrinfo failed");
    let addrs = (host, port).to_socket_addrs().map_err(|e| {
        if cfg!(windows) {
            io::Error::new(io::ErrorKind::NotFound, "[Errno 11001] getaddrinfo failed")
        } else {
            e
        }
    })?;
    for a in addrs {
        match TcpStream::connect_timeout(&a, timeout) {
            Ok(s) => {
                s.set_read_timeout(Some(timeout))?;
                s.set_write_timeout(Some(timeout))?;
                let _ = s.set_nodelay(true);
                return Ok(s);
            }
            Err(e) => {
                last = if e.kind() == io::ErrorKind::TimedOut && e.raw_os_error().is_none() {
                    if cfg!(windows) {
                        io::Error::new(
                            io::ErrorKind::TimedOut,
                            "[WinError 10060] A connection attempt failed because the connected party did not properly \
                             respond after a period of time, or established connection failed because connected host has failed to respond",
                        )
                    } else {
                        io::Error::new(io::ErrorKind::TimedOut, "timed out")
                    }
                } else {
                    e
                };
            }
        }
    }
    Err(last)
}

/// One request; the response with its body still to read.
pub fn request(
    host: &str,
    port: u16,
    method: &str,
    path: &str,
    headers: &[(String, String)],
    body: Body,
    timeout: Duration,
) -> io::Result<Resp> {
    let s = connect(host, port, timeout)?;
    let mut w = io::BufWriter::with_capacity(65536, s.try_clone()?);
    let hostport = if port == 80 {
        host.to_string()
    } else {
        format!("{host}:{port}")
    };
    let mut head =
        format!("{method} {path} HTTP/1.1\r\nHost: {hostport}\r\nAccept-Encoding: identity\r\n");
    let has_len = headers
        .iter()
        .any(|(k, _)| k.eq_ignore_ascii_case("content-length"));
    for (k, v) in headers {
        head += &format!("{k}: {v}\r\n");
    }
    match &body {
        Body::None if !has_len && matches!(method, "POST" | "PUT" | "PATCH") => {
            head += "Content-Length: 0\r\n"
        }
        Body::Bytes(b) if !has_len => head += &format!("Content-Length: {}\r\n", b.len()),
        Body::Reader(_, n) if !has_len => head += &format!("Content-Length: {n}\r\n"),
        _ => {}
    }
    head += "\r\n";
    w.write_all(head.as_bytes())?;
    match body {
        Body::None => {}
        Body::Bytes(b) => w.write_all(b)?,
        Body::Reader(r, _) => {
            let mut buf = vec![0u8; 65536];
            loop {
                let n = r.read(&mut buf)?;
                if n == 0 {
                    break;
                }
                w.write_all(&buf[..n])?;
            }
        }
    }
    w.flush()?;
    drop(w);
    let mut rd = BufReader::with_capacity(65536, s);
    let mut line = String::new();
    if rd.read_line(&mut line)? == 0 {
        return Err(io::Error::new(
            io::ErrorKind::ConnectionAborted,
            "Remote end closed connection without response",
        ));
    }
    let mut it = line.trim_end().splitn(3, ' ');
    let _ver = it.next();
    let status: u16 = it.next().and_then(|x| x.parse().ok()).ok_or_else(|| {
        io::Error::new(
            io::ErrorKind::InvalidData,
            format!("BadStatusLine: {}", line.trim_end()),
        )
    })?;
    let reason = it.next().unwrap_or("").to_string();
    let mut headers = vec![];
    loop {
        let mut h = String::new();
        if rd.read_line(&mut h)? == 0 {
            break;
        }
        let h = h.trim_end_matches(['\r', '\n']);
        if h.is_empty() {
            break;
        }
        if let Some((k, v)) = h.split_once(':') {
            headers.push((k.trim().to_string(), v.trim().to_string()));
        }
    }
    let get = |n: &str| {
        headers
            .iter()
            .find(|(k, _)| k.eq_ignore_ascii_case(n))
            .map(|(_, v)| v.clone())
    };
    let mode = if method == "HEAD" || status == 204 || status == 304 || (100..200).contains(&status)
    {
        Mode::Length(0)
    } else if get("transfer-encoding")
        .map(|v| v.to_ascii_lowercase().contains("chunked"))
        .unwrap_or(false)
    {
        Mode::Chunked {
            left: 0,
            done: false,
        }
    } else if let Some(n) = get("content-length").and_then(|v| v.parse::<u64>().ok()) {
        Mode::Length(n)
    } else {
        Mode::Close
    };
    Ok(Resp {
        status,
        reason,
        headers,
        rd,
        mode,
    })
}

/// A WebSocket client on the same service (RFC 6455, no extensions): the
/// handshake, then text / binary frames until a close.
pub struct Ws {
    s: TcpStream,
    buf: Vec<u8>,
}

pub fn ws_connect(
    host: &str,
    port: u16,
    path: &str,
    token: &str,
    timeout: Duration,
) -> Result<Ws, String> {
    let mut s = connect(host, port, timeout).map_err(|e| crate::util::py_os_error(&e))?;
    let mut key_raw = [0u8; 16];
    for (i, b) in key_raw.iter_mut().enumerate() {
        *b = (crate::util::now().to_bits() >> (i % 8 * 8)) as u8 ^ (i as u8).wrapping_mul(97);
    }
    let key = b64(&key_raw);
    let req = format!(
        "GET {path} HTTP/1.1\r\nHost: {host}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\
         Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\nAuthorization: Bearer {token}\r\n\r\n"
    );
    s.write_all(req.as_bytes())
        .map_err(|e| crate::util::py_os_error(&e))?;
    let mut head = vec![];
    let mut one = [0u8; 1];
    while !head.ends_with(b"\r\n\r\n") {
        match s.read(&mut one) {
            Ok(0) => return Err("pinctl: connection closed during websocket handshake".into()),
            Ok(_) => head.push(one[0]),
            Err(e) => return Err(format!("pinctl: {}", crate::util::py_os_error(&e))),
        }
    }
    let first =
        String::from_utf8_lossy(head.split(|b| *b == b'\r').next().unwrap_or(&[])).into_owned();
    if !first.contains(" 101 ") {
        return Err(format!("pinctl: websocket refused: {first}"));
    }
    let _ = s.set_read_timeout(None);
    Ok(Ws { s, buf: vec![] })
}

impl Ws {
    fn need(&mut self, n: usize) -> io::Result<bool> {
        let mut tmp = vec![0u8; 65536];
        while self.buf.len() < n {
            let k = self.s.read(&mut tmp)?;
            if k == 0 {
                return Ok(false);
            }
            self.buf.extend_from_slice(&tmp[..k]);
        }
        Ok(true)
    }

    /// The next text / binary payload; None at a close or the end.
    pub fn next_frame(&mut self) -> io::Result<Option<Vec<u8>>> {
        loop {
            if !self.need(2)? {
                return Ok(None);
            }
            let op = self.buf[0] & 15;
            let mut ln = (self.buf[1] & 127) as usize;
            let mut hl = 2;
            if ln == 126 {
                if !self.need(4)? {
                    return Ok(None);
                }
                ln = u16::from_be_bytes([self.buf[2], self.buf[3]]) as usize;
                hl = 4;
            } else if ln == 127 {
                if !self.need(10)? {
                    return Ok(None);
                }
                ln = u64::from_be_bytes(self.buf[2..10].try_into().unwrap()) as usize;
                hl = 10;
            }
            if !self.need(hl + ln)? {
                return Ok(None);
            }
            let payload = self.buf[hl..hl + ln].to_vec();
            self.buf.drain(..hl + ln);
            if op == 8 {
                return Ok(None);
            }
            if op == 1 || op == 2 {
                return Ok(Some(payload));
            }
        }
    }
}

pub fn b64(d: &[u8]) -> String {
    const T: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut o = String::new();
    for c in d.chunks(3) {
        let n = (c[0] as u32) << 16
            | (*c.get(1).unwrap_or(&0) as u32) << 8
            | *c.get(2).unwrap_or(&0) as u32;
        o.push(T[(n >> 18) as usize & 63] as char);
        o.push(T[(n >> 12) as usize & 63] as char);
        o.push(if c.len() > 1 {
            T[(n >> 6) as usize & 63] as char
        } else {
            '='
        });
        o.push(if c.len() > 2 {
            T[n as usize & 63] as char
        } else {
            '='
        });
    }
    o
}
