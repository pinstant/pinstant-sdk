// SPDX-License-Identifier: MIT
//! pinctl (pin ctl): control and debug a Pinstant console over the LAN.
//! A port of tools/pinctl/pinctl.py: the same commands, options, output and
//! files (token file, hardware lock); protocol in docs/remote-tools.md.

use crate::argp::{Kind, Nargs, Opt, Parser, Pos, Ty};
use crate::http::{self, Body};
use crate::pyjson::{dumps, fmt_g, num, pystr, round_even, truthy};
use crate::util::{
    basename, die, hostname, now, now_s, py_os_error, quote, sha256_file, sleep, Fail, R,
};
use serde_json::{json, Map, Value};
use std::io::{self, Read, Write};
use std::net::{Ipv4Addr, SocketAddrV4, UdpSocket};
use std::path::{Path, PathBuf};
use std::time::Duration;

pub const PORT: u16 = 7800;
const DEFAULT_HOST: &str = "pinstant.local";

// ------------------------------------------------------------------ config --
pub fn cfg_path() -> PathBuf {
    if cfg!(windows) {
        if let Some(a) = std::env::var_os("APPDATA").filter(|v| !v.is_empty()) {
            return Path::new(&a).join("pinstant").join("pinctl.json");
        }
    }
    let base = std::env::var_os("XDG_CONFIG_HOME")
        .filter(|v| !v.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| home().join(".config"));
    base.join("pinstant").join("pinctl.json")
}

fn home() -> PathBuf {
    std::env::var_os(if cfg!(windows) { "USERPROFILE" } else { "HOME" })
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("."))
}

pub fn cfg_load() -> Value {
    std::fs::read(cfg_path())
        .ok()
        .and_then(|b| serde_json::from_slice::<Value>(&b).ok())
        .filter(|v| v.is_object())
        .unwrap_or_else(|| json!({"hosts": {}}))
}

pub fn cfg_save(c: &Value) -> io::Result<()> {
    let p = cfg_path();
    if let Some(d) = p.parent() {
        std::fs::create_dir_all(d)?;
    }
    let mut tmp = p.clone().into_os_string();
    tmp.push(".tmp");
    let tmp = PathBuf::from(tmp);
    std::fs::write(&tmp, dumps(c, Some(2)))?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        std::fs::set_permissions(&tmp, std::fs::Permissions::from_mode(0o600))?;
    }
    std::fs::rename(&tmp, &p)
}

fn obj_mut<'a>(v: &'a mut Value, k: &str) -> &'a mut Map<String, Value> {
    let m = v.as_object_mut().unwrap();
    if !m.get(k).map(|x| x.is_object()).unwrap_or(false) {
        m.insert(k.to_string(), json!({}));
    }
    m.get_mut(k).unwrap().as_object_mut().unwrap()
}

fn sget<'a>(v: &'a Value, path: &[&str]) -> Option<&'a Value> {
    let mut cur = v;
    for k in path {
        cur = cur.as_object()?.get(*k)?;
    }
    Some(cur)
}

fn sstr(v: &Value, path: &[&str]) -> Option<String> {
    sget(v, path).filter(|x| truthy(Some(x))).map(pystr)
}

// ------------------------------------------------------------------- mDNS ---
fn local_ipv4() -> Vec<Ipv4Addr> {
    let mut ips: Vec<Ipv4Addr> = vec![];
    for probe in ["192.168.1.1", "8.8.8.8"] {
        if let Ok(u) = UdpSocket::bind("0.0.0.0:0") {
            if u.connect((probe, 9)).is_ok() {
                if let Ok(std::net::SocketAddr::V4(a)) = u.local_addr() {
                    ips.push(*a.ip());
                }
            }
        }
    }
    if let Ok(it) = std::net::ToSocketAddrs::to_socket_addrs(&(hostname().as_str(), 0)) {
        for a in it {
            if let std::net::SocketAddr::V4(a) = a {
                ips.push(*a.ip());
            }
        }
    }
    let mut out = vec![];
    for ip in ips {
        if !out.contains(&ip) && ip.octets()[0] != 127 && !ip.is_unspecified() {
            out.push(ip);
        }
    }
    out
}

/// One-shot mDNS A query out of every local interface (QM: answers come to
/// the group, which host firewalls let in).
pub fn mdns_resolve(name: &str, timeout: f64) -> Option<String> {
    use socket2::{Domain, Protocol, Socket, Type};
    let mut q: Vec<u8> = vec![0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0];
    for label in name.trim_end_matches('.').split('.') {
        q.push(label.len() as u8);
        q.extend_from_slice(label.as_bytes());
    }
    q.extend_from_slice(&[0, 0, 1, 0, 1]);
    let group = Ipv4Addr::new(224, 0, 0, 251);
    let mut socks: Vec<UdpSocket> = vec![];
    let mut ifs = local_ipv4();
    if ifs.is_empty() {
        ifs.push(Ipv4Addr::UNSPECIFIED);
    }
    for ip in ifs {
        let s = match Socket::new(Domain::IPV4, Type::DGRAM, Some(Protocol::UDP)) {
            Ok(s) => s,
            Err(_) => continue,
        };
        let _ = s.set_reuse_address(true);
        if s.bind(&SocketAddrV4::new(ip, 0).into()).is_err() {
            continue;
        }
        let _ = s.set_multicast_ttl_v4(255);
        let _ = s.set_multicast_if_v4(&ip);
        let _ = s.join_multicast_v4(&group, &ip);
        let _ = s.set_nonblocking(true);
        socks.push(s.into());
    }
    let end = now() + timeout;
    let mut nxt = 0.0;
    let mut buf = [0u8; 1500];
    while now() < end {
        if now() >= nxt {
            for s in &socks {
                let _ = s.send_to(&q, (group, 5353));
            }
            nxt = now() + 0.5;
        }
        let mut got = false;
        for s in &socks {
            if let Ok((n, _)) = s.recv_from(&mut buf) {
                got = true;
                if let Some(ip) = parse_a(&buf[..n], name) {
                    return Some(ip);
                }
            }
        }
        if !got {
            sleep(0.01);
        }
    }
    None
}

fn read_name(d: &[u8], mut off: usize) -> Option<(String, usize)> {
    let mut labels = vec![];
    let mut jumped = false;
    let mut end = off;
    for _ in 0..64 {
        let n = *d.get(off)? as usize;
        if n == 0 {
            off += 1;
            break;
        }
        if n & 0xC0 == 0xC0 {
            if !jumped {
                end = off + 2;
            }
            off = ((n & 0x3F) << 8) | *d.get(off + 1)? as usize;
            jumped = true;
            continue;
        }
        labels.push(String::from_utf8_lossy(d.get(off + 1..off + 1 + n)?).into_owned());
        off += 1 + n;
    }
    Some((labels.join("."), if jumped { end } else { off }))
}

fn parse_a(d: &[u8], want: &str) -> Option<String> {
    if d.len() < 12 || d[2] & 0x80 == 0 {
        return None;
    }
    let qd = u16::from_be_bytes([d[4], d[5]]);
    let an = u16::from_be_bytes([d[6], d[7]]);
    let mut off = 12;
    for _ in 0..qd {
        off = read_name(d, off)?.1 + 4;
    }
    for _ in 0..an {
        let (nm, o) = read_name(d, off)?;
        off = o;
        let h = d.get(off..off + 10)?;
        let typ = u16::from_be_bytes([h[0], h[1]]);
        let rdlen = u16::from_be_bytes([h[8], h[9]]) as usize;
        off += 10;
        if typ == 1 && rdlen == 4 && nm.to_lowercase() == want.to_lowercase().trim_end_matches('.')
        {
            let a = d.get(off..off + 4)?;
            return Some(format!("{}.{}.{}.{}", a[0], a[1], a[2], a[3]));
        }
        off += rdlen;
    }
    None
}

// ------------------------------------------------------------------ client --
#[derive(Clone)]
pub struct Console {
    pub host: String,
    pub token: Option<String>,
    pub timeout: f64,
    pub rate: i64,
    pub explicit: bool,
    pub cid: Option<String>,
}

fn http_error(method: &str, path: &str, status: u16, data: &[u8]) -> Fail {
    let msg = match serde_json::from_slice::<Value>(data) {
        Ok(Value::Object(m)) => m.get("error").map(pystr).unwrap_or_default(),
        Ok(_) => String::new(),
        Err(_) => String::from_utf8_lossy(&data[..data.len().min(200)]).into_owned(),
    };
    Fail::Exit(format!("pinctl: {method} {path}: HTTP {status} {msg}"))
}

impl Console {
    fn headers(&self, ctype: Option<&str>) -> Vec<(String, String)> {
        let mut h = vec![];
        if let Some(t) = &self.token {
            h.push(("Authorization".to_string(), format!("Bearer {t}")));
        }
        if let Some(c) = ctype {
            h.push(("Content-Type".to_string(), c.to_string()));
        }
        h
    }

    pub fn stream(
        &self,
        method: &str,
        path: &str,
        body: Body,
        ctype: Option<&str>,
        timeout: Option<f64>,
    ) -> R<http::Resp> {
        let t = Duration::from_secs_f64(timeout.unwrap_or(self.timeout).max(0.001));
        Ok(http::request(
            &self.host,
            PORT,
            method,
            path,
            &self.headers(ctype),
            body,
            t,
        )?)
    }

    pub fn request(
        &self,
        method: &str,
        path: &str,
        body: Body,
        ctype: Option<&str>,
        timeout: Option<f64>,
    ) -> R<(http::Resp, Vec<u8>)> {
        let mut r = self.stream(method, path, body, ctype, timeout)?;
        let data = r.read_all()?;
        if r.status >= 400 {
            return Err(http_error(method, path, r.status, &data));
        }
        Ok((r, data))
    }

    pub fn json_t(
        &self,
        method: &str,
        path: &str,
        body: Option<&Value>,
        timeout: Option<f64>,
    ) -> R<Value> {
        let b;
        let (body, ctype) = match body {
            Some(v) => {
                b = dumps(v, None).into_bytes();
                (Body::Bytes(&b), Some("application/json"))
            }
            None => (Body::None, None),
        };
        let (_, data) = self.request(method, path, body, ctype, timeout)?;
        if data.is_empty() {
            return Ok(json!({}));
        }
        serde_json::from_slice(&data).map_err(|e| {
            Fail::Exit(format!(
                "pinctl: {method} {path}: bad JSON from the console ({e})"
            ))
        })
    }

    pub fn json(&self, method: &str, path: &str, body: Option<&Value>) -> R<Value> {
        self.json_t(method, path, body, None)
    }
}

/// /v1/hello of host (no token needed), or None if it doesn't answer.
pub fn hello(host: &str, timeout: f64) -> Option<Value> {
    let mut r = http::request(
        host,
        PORT,
        "GET",
        "/v1/hello",
        &[],
        Body::None,
        Duration::from_secs_f64(timeout),
    )
    .ok()?;
    let d = r.read_all().ok()?;
    if r.status != 200 {
        return None;
    }
    let h: Value = serde_json::from_slice(&d).ok()?;
    if h.get("service").and_then(|s| s.as_str()) == Some("pinstant-remote") {
        Some(h)
    } else {
        None
    }
}

struct G {
    host: Option<String>,
    token: Option<String>,
    timeout: f64,
    rate: i64,
}

fn strip_port(h: &str) -> String {
    if h.matches(':').count() == 1 {
        h.rsplit_once(':').unwrap().0.to_string()
    } else {
        h.to_string()
    }
}

fn env(k: &str) -> Option<String> {
    std::env::var(k).ok().filter(|v| !v.is_empty())
}

fn find_host(g: &G) -> R<String> {
    if let Some(h) = g.host.clone().or_else(|| env("PINCTL_HOST")) {
        return Ok(strip_port(&h));
    }
    if let Some(ip) = mdns_resolve(DEFAULT_HOST, 2.0) {
        return Ok(ip);
    }
    if let Ok(mut it) = std::net::ToSocketAddrs::to_socket_addrs(&(DEFAULT_HOST, 0)) {
        if let Some(a) = it.find(|a| a.is_ipv4()) {
            return Ok(a.ip().to_string());
        }
    }
    let cfg = cfg_load();
    let mut cands = vec![sstr(&cfg, &["default", "host"])];
    if let Some(m) = sget(&cfg, &["consoles"]).and_then(|v| v.as_object()) {
        for v in m.values() {
            cands.push(sstr(v, &["last_ip"]));
        }
    }
    for last in cands.into_iter().flatten() {
        if hello(&last, 2.0).is_some() {
            eprintln!(
                "pinctl: mDNS found nothing; using {last}, where the console answered last time"
            );
            return Ok(last);
        }
    }
    die("pinctl: console not found as pinstant.local; use --host <ip> (remote tools must be on: Settings > System > Remote tools)")
}

fn console_g(g: &G, need_token: bool) -> R<Console> {
    let explicit = g.host.is_some() || env("PINCTL_HOST").is_some();
    let host = find_host(g)?;
    let mut tok = g.token.clone().or_else(|| env("PINCTL_TOKEN"));
    let mut cid = None;
    if tok.is_none() {
        let mut cfg = cfg_load();
        let h = hello(&host, 3.0);
        cid = h
            .as_ref()
            .and_then(|h| h.get("console"))
            .filter(|v| truthy(Some(v)))
            .map(pystr);
        let has_ent = cid
            .as_ref()
            .and_then(|c| sget(&cfg, &["consoles", c]))
            .map(|e| truthy(Some(e)))
            .unwrap_or(false);
        if has_ent {
            let c = cid.clone().unwrap();
            let ent = sget(&cfg, &["consoles", &c]).unwrap().clone();
            tok = sstr(&ent, &["token"]);
            if ent.get("last_ip").and_then(|v| v.as_str()) != Some(host.as_str()) {
                obj_mut(&mut cfg, "consoles")
                    .get_mut(&c)
                    .unwrap()
                    .as_object_mut()
                    .map(|m| m.insert("last_ip".into(), json!(host)));
                cfg_save(&cfg)?;
            }
        } else {
            tok = sstr(&cfg, &["hosts", &host, "token"])
                .or_else(|| sstr(&cfg, &["default", "token"]));
        }
    }
    if need_token && tok.is_none() {
        return die(format!(
            "pinctl: not paired with {host}: run \"pinctl pair\" first"
        ));
    }
    Ok(Console {
        host,
        token: tok,
        timeout: g.timeout,
        rate: g.rate,
        explicit,
        cid,
    })
}

/// After a reboot the console may be on another IP: look it up by name and
/// take it only if it is the same console.
fn relocate(c: &mut Console) -> bool {
    let ip = match mdns_resolve(DEFAULT_HOST, 1.0) {
        Some(ip) if ip != c.host => ip,
        _ => return false,
    };
    let h = match hello(&ip, 2.0) {
        Some(h) => h,
        None => return false,
    };
    if let Some(cid) = &c.cid {
        if h.get("console").map(pystr).as_deref() != Some(cid.as_str()) {
            return false;
        }
    }
    println!("console moved: {} -> {}", c.host, ip);
    c.host = ip.clone();
    let mut cfg = cfg_load();
    if let Some(cid) = &c.cid {
        if sget(&cfg, &["consoles", cid]).is_some() {
            if let Some(m) = obj_mut(&mut cfg, "consoles")
                .get_mut(cid)
                .and_then(|v| v.as_object_mut())
            {
                m.insert("last_ip".into(), json!(ip));
            }
            let _ = cfg_save(&cfg);
        }
    }
    true
}

// -------------------------------------------------------- hardware lock ---
// One agent / person at a time on the console hardware: an atomic mkdir of a
// directory on the share, with an owner file "<owner>\t<unix time>\t<machine>".
// Hold it at most 15 minutes; one older than 25 minutes may be taken over.
const LOCK_HOLD_S: i64 = 15 * 60;
const LOCK_STALE_S: i64 = 25 * 60;
const KVM_LOCK_DIR: &str = "/userdata/netboot/hw.lock";

// PINCTL_LOCK_DIR; then "lock_dir" in the user's config file
// (~/.config/pinctl/config.json, or %APPDATA%\pinctl\config.json); then a
// folder of this user on this machine. The same order as pinctl.py.
fn pinctl_config_path() -> PathBuf {
    if cfg!(windows) {
        if let Some(p) = std::env::var_os("APPDATA") {
            return PathBuf::from(p).join("pinctl").join("config.json");
        }
    }
    std::env::var_os("XDG_CONFIG_HOME")
        .filter(|p| !p.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| home().join(".config"))
        .join("pinctl")
        .join("config.json")
}

fn lock_dir() -> PathBuf {
    if let Some(d) = env("PINCTL_LOCK_DIR").filter(|d| !d.is_empty()) {
        return PathBuf::from(d);
    }
    let cfg: Option<Value> = std::fs::read(pinctl_config_path())
        .ok()
        .and_then(|b| serde_json::from_slice(&b).ok());
    if let Some(d) = cfg
        .as_ref()
        .and_then(|c| c.get("lock_dir"))
        .and_then(Value::as_str)
        .filter(|d| !d.is_empty())
    {
        return PathBuf::from(d);
    }
    if cfg!(windows) {
        if let Some(p) = std::env::var_os("LOCALAPPDATA") {
            return PathBuf::from(p).join("pinctl").join("hwlock");
        }
    }
    std::env::var_os("XDG_STATE_HOME")
        .filter(|p| !p.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| home().join(".local").join("state"))
        .join("pinctl")
        .join("hwlock")
}

fn kvm_lock() -> bool {
    std::env::var("PINCTL_KVM_LOCK")
        .map(|v| v == "1")
        .unwrap_or(false)
        && env("PINCTL_KVM_HOST").is_some_and(|h| !h.is_empty())
}

fn lock_owner_default() -> String {
    env("PINCTL_OWNER")
        .or_else(|| env("USERNAME"))
        .or_else(|| env("USER"))
        .unwrap_or_else(|| "user".into())
}

fn rsplit_ws(line: &str, n: usize) -> Vec<String> {
    // str.rsplit(None, n)
    let mut parts: Vec<String> = vec![];
    let mut rest = line.trim_end();
    while parts.len() < n {
        let t = rest.trim_end();
        match t.rfind(char::is_whitespace) {
            Some(i) => {
                parts.push(t[i + 1..].to_string());
                rest = t[..i].trim_end();
            }
            None => break,
        }
    }
    let first = rest.trim();
    if !first.is_empty() {
        parts.push(first.to_string());
    }
    parts.reverse();
    parts
}

/// (owner, since, machine) of the share lock, or None if free.
fn lock_read() -> Option<(String, i64, String)> {
    let d = lock_dir();
    if !d.is_dir() {
        return None;
    }
    let parsed = std::fs::read_to_string(d.join("owner")).ok().and_then(|s| {
        let line = s.trim();
        let parts: Vec<String> = if line.contains('\t') {
            line.split('\t').map(|x| x.to_string()).collect()
        } else {
            rsplit_ws(line, 2)
        };
        let since = parts.get(1)?.trim().parse::<i64>().ok()?;
        Some((
            parts.first()?.clone(),
            since,
            parts.get(2).cloned().unwrap_or_default(),
        ))
    });
    parsed.or_else(|| {
        let m = std::fs::metadata(&d).ok()?.modified().ok()?;
        let s = m.duration_since(std::time::UNIX_EPOCH).ok()?.as_secs() as i64;
        Some(("?".into(), s, String::new()))
    })
}

fn kvm(cmd: &str) -> (i32, String) {
    let key = home().join(".ssh").join("id_picokvm");
    let child = std::process::Command::new("ssh")
        .arg("-i")
        .arg(key)
        .args([
            "-o",
            "BatchMode=yes",
            "-o",
            "ConnectTimeout=4",
            &env("PINCTL_KVM_HOST").unwrap_or_default(),
            cmd,
        ])
        .stdout(std::process::Stdio::piped())
        .stderr(std::process::Stdio::piped())
        .spawn();
    let mut child = match child {
        Ok(c) => c,
        Err(e) => return (-1, e.to_string()),
    };
    let end = now() + 12.0;
    loop {
        match child.try_wait() {
            Ok(Some(st)) => {
                let mut out = String::new();
                if let Some(mut o) = child.stdout.take() {
                    let _ = o.read_to_string(&mut out);
                }
                return (st.code().unwrap_or(-1), out.trim().to_string());
            }
            Ok(None) if now() < end => sleep(0.05),
            _ => {
                let _ = child.kill();
                return (-1, "timed out".into());
            }
        }
    }
}

fn kvm_lock_take(owner: &str) -> bool {
    let (rc, out) = kvm(&format!(
        "mkdir {d} 2>/dev/null && echo \"{owner} $(date +%s)\" > {d}/owner && echo GOT || (echo HELD; cat {d}/owner)",
        d = KVM_LOCK_DIR
    ));
    if rc != 0 || out.is_empty() {
        let shown: String = if out.is_empty() {
            rc.to_string()
        } else {
            out.chars().take(60).collect()
        };
        eprintln!("pinctl: KVM lock not reachable ({shown}); share lock only");
        return true;
    }
    if out.starts_with("GOT") {
        return true;
    }
    eprintln!(
        "pinctl: the KVM lock is held: {}",
        out.lines().last().unwrap_or("")
    );
    false
}

fn age(since: i64) -> String {
    let s = now_s() - since;
    format!("{} min {} s", s.div_euclid(60), s.rem_euclid(60))
}

fn lock_try(owner: &str) -> Option<(String, i64, String)> {
    let machine = hostname();
    let d = lock_dir();
    let cur = lock_read();
    if let Some(c) = &cur {
        if c.0 == owner {
            return None;
        }
        if now_s() - c.1 >= LOCK_STALE_S {
            eprintln!(
                "pinctl: lock of {} is stale ({}); taking it over",
                c.0,
                age(c.1)
            );
            let _ = std::fs::remove_dir_all(&d);
        }
    }
    match std::fs::create_dir(&d) {
        Ok(()) => {}
        Err(e) if e.kind() == io::ErrorKind::AlreadyExists => {
            return Some(lock_read().unwrap_or(("?".into(), now_s(), String::new())))
        }
        Err(e) => {
            eprintln!("pinctl: {}", py_os_error(&e));
            std::process::exit(1)
        }
    }
    if let Err(e) = std::fs::write(
        d.join("owner"),
        format!("{owner}\t{}\t{machine}\n", now_s()),
    ) {
        eprintln!("pinctl: {}", py_os_error(&e));
        std::process::exit(1)
    }
    if kvm_lock() && !kvm_lock_take(owner) {
        let _ = std::fs::remove_dir_all(&d);
        return Some(("KVM lock".into(), now_s(), String::new()));
    }
    None
}

fn on_machine(m: &str) -> String {
    if m.is_empty() {
        String::new()
    } else {
        format!(" on {m}")
    }
}

fn cmd_lock(a: &crate::argp::Args) -> R<()> {
    let owner = a
        .get("owner")
        .map(|s| s.to_string())
        .unwrap_or_else(lock_owner_default);
    if a.flag("status") {
        match lock_read() {
            None => println!("free"),
            Some(cur) => {
                let ag = now_s() - cur.1;
                let note = if ag >= LOCK_STALE_S {
                    " (STALE: may be taken over)"
                } else if ag >= LOCK_HOLD_S {
                    " (over the 15 min limit)"
                } else {
                    ""
                };
                println!(
                    "held by {} for {}{}{}",
                    cur.0,
                    age(cur.1),
                    on_machine(&cur.2),
                    note
                );
            }
        }
        if kvm_lock() {
            let (rc, out) = kvm(&format!(
                "cat {KVM_LOCK_DIR}/owner 2>/dev/null || echo free"
            ));
            println!(
                "KVM lock: {}",
                if rc == 0 { out } else { "unreachable".into() }
            );
        }
        return Ok(());
    }
    let wait = a.float("wait").unwrap_or(0.0);
    let end = now() + wait * 60.0;
    let mut shown: Option<String> = None;
    loop {
        match lock_try(&owner) {
            None => {
                println!("locked by {owner} (release within 15 min: pinctl unlock)");
                return Ok(());
            }
            Some(held) => {
                if now() >= end {
                    return die(format!(
                        "pinctl: locked by {} for {}{}",
                        held.0,
                        age(held.1),
                        on_machine(&held.2)
                    ));
                }
                if shown.as_deref() != Some(held.0.as_str()) {
                    shown = Some(held.0.clone());
                    println!(
                        "waiting: held by {} for {}; trying every 10 s for up to {} min",
                        held.0,
                        age(held.1),
                        fmt_g(wait)
                    );
                }
                sleep(10.0);
            }
        }
    }
}

fn cmd_unlock(a: &crate::argp::Args) -> R<()> {
    let owner = a
        .get("owner")
        .map(|s| s.to_string())
        .unwrap_or_else(lock_owner_default);
    let cur = lock_read();
    if let Some(c) = &cur {
        if c.0 != owner && !a.flag("force") {
            return die(format!(
                "pinctl: the lock is held by {}, not {} (--force to break it)",
                c.0, owner
            ));
        }
        let _ = std::fs::remove_dir_all(lock_dir());
        println!("unlocked (held {})", age(c.1));
    } else {
        println!("was not locked");
    }
    if kvm_lock() {
        kvm(&format!(
            "grep -q \"^{owner} \" {KVM_LOCK_DIR}/owner 2>/dev/null && rm -rf {KVM_LOCK_DIR}"
        ));
    }
    Ok(())
}

// ---------------------------------------------------------------- commands --
fn cmd_hello(g: &G) -> R<()> {
    let c = console_g(g, false)?;
    println!("{}", dumps(&c.json("GET", "/v1/hello", None)?, Some(2)));
    Ok(())
}

fn cmd_pair(g: &mut G, a: &crate::argp::Args) -> R<()> {
    if let Some(t) = a.get("target") {
        g.host = Some(strip_port(t));
    }
    let mut c = console_g(g, false)?;
    c.token = None;
    c.json("POST", "/v1/pair/start", None)?;
    let code = match a.get("code") {
        Some(c) => c.to_string(),
        None => {
            print!("Code shown on the console: ");
            io::stdout().flush()?;
            let mut s = String::new();
            if io::stdin().read_line(&mut s)? == 0 {
                return die("EOF when reading a line");
            }
            s.trim().to_string()
        }
    };
    let name = a
        .get("name")
        .map(|s| s.to_string())
        .unwrap_or_else(hostname);
    let r = c.json(
        "POST",
        "/v1/pair",
        Some(&json!({"code": code, "name": name})),
    )?;
    let token = r.get("token").cloned().unwrap_or(Value::Null);
    let id = r.get("id").cloned().unwrap_or(Value::Null);
    let mut cfg = cfg_load();
    obj_mut(&mut cfg, "hosts").insert(c.host.clone(), json!({"token": token, "id": id}));
    cfg.as_object_mut()
        .unwrap()
        .insert("default".into(), json!({"host": c.host, "token": token}));
    let cid = hello(&c.host, 3.0)
        .and_then(|h| h.get("console").cloned())
        .filter(|v| truthy(Some(v)));
    if let Some(cid) = cid {
        let k = pystr(&cid);
        obj_mut(&mut cfg, "consoles")
            .insert(k, json!({"token": token, "id": id, "last_ip": c.host}));
        obj_mut(&mut cfg, "default").insert("console".into(), cid);
    }
    cfg_save(&cfg)?;
    let note = if truthy(r.get("persisted")) {
        ""
    } else {
        " (console has no system drive: token lasts until reboot)"
    };
    println!(
        "paired with {} as id {}{}; token saved in {}",
        c.host,
        pystr(&id),
        note,
        cfg_path().display()
    );
    Ok(())
}

/// One line: who is using the console (kernels with "program" / "input_idle_s").
pub fn status_summary(st: &Value) -> String {
    let pr = match st.get("program") {
        None => return "in use: unknown (kernel before the \"program\" field)".into(),
        Some(p) => p,
    };
    let f = pr.get("front").filter(|v| truthy(Some(v)));
    let front = match f {
        Some(f) => format!("{} ({})", pystr(&f["id"]), pystr(&f["kind"])),
        None => "nothing".into(),
    };
    let behind: Vec<String> = pr
        .get("behind")
        .and_then(|b| b.as_array())
        .map(|b| {
            b.iter()
                .map(|x| {
                    format!(
                        "{} ({}, {})",
                        pystr(&x["id"]),
                        pystr(&x["kind"]),
                        pystr(&x["state"])
                    )
                })
                .collect()
        })
        .unwrap_or_default();
    let behind = if behind.is_empty() {
        "nothing".to_string()
    } else {
        behind.join(", ")
    };
    let idle = st.get("input_idle_s").filter(|v| !v.is_null());
    let idle_s = match idle {
        None => "no keyboard / pad / mouse use since boot".to_string(),
        Some(i) => format!("last keyboard / pad / mouse use {} s ago", pystr(i)),
    };
    let busy = f
        .map(|f| {
            matches!(
                f.get("kind").and_then(|k| k.as_str()),
                Some("game" | "saver" | "micro")
            )
        })
        .unwrap_or(false)
        && idle
            .and_then(|i| i.as_f64())
            .map(|i| i < 600.0)
            .unwrap_or(false);
    let susp = pr
        .get("suspended")
        .filter(|v| truthy(Some(v)))
        .map(pystr)
        .unwrap_or_else(|| "none".into());
    format!(
        "on screen: {front}; behind: {behind}; suspended: {susp}; {idle_s}{}",
        if busy {
            "  << someone may be playing: ask before a deploy or reboot"
        } else {
            ""
        }
    )
}

fn cmd_status(g: &G, a: &crate::argp::Args) -> R<()> {
    let st = console_g(g, true)?.json("GET", "/v1/status", None)?;
    if a.flag("brief") {
        println!("{}", status_summary(&st));
        return Ok(());
    }
    println!("{}", dumps(&st, Some(2)));
    eprintln!("{}", status_summary(&st));
    Ok(())
}

fn cmd_perf(g: &G, a: &crate::argp::Args) -> R<()> {
    let c = console_g(g, true)?;
    loop {
        let p = c.json("GET", "/v1/perf", None)?;
        println!(
            "{:5.1} fps  max frame {:6.2} ms  {:.1} C  {} MHz  rx {} tx {}",
            num(p.get("fps")),
            num(p.get("frame_us_max")) / 1000.0,
            num(p.get("temp_c")),
            pystr(&p["arm_mhz"]),
            pystr(&p["net"]["rx"]),
            pystr(&p["net"]["tx"])
        );
        if let Some(bg) = p.get("bg").and_then(|b| b.as_object()) {
            if let Some(fr) = bg.get("front").and_then(|f| f.as_object()) {
                let g0 = |k: &str| fr.get(k).map(|v| num(Some(v))).unwrap_or(0.0);
                let gs = |k: &str| fr.get(k).map(pystr).unwrap_or_else(|| "None".into());
                println!(
                    "  front {}: busy avg {:.2} ms  max {:.2} ms  >=15 ms {}  missed vblank {}  of {} frames",
                    gs("id"),
                    g0("busy_us_avg") / 1000.0,
                    g0("busy_us_max") / 1000.0,
                    gs("over_15ms"),
                    gs("over_frame"),
                    gs("frames")
                );
            }
            if let Some(cores) = bg.get("cores").and_then(|c| c.as_array()) {
                let alive = |c: &Value| truthy(c.get("alive"));
                if cores.iter().skip(1).any(|c| c.is_object() && alive(c)) {
                    let parts: Vec<String> = cores
                        .iter()
                        .enumerate()
                        .filter(|(_, c)| c.is_object())
                        .map(|(i, c)| {
                            format!(
                                "{}:{} wakes {}",
                                i,
                                if alive(c) { "up" } else { "down" },
                                c.get("wakes").map(pystr).unwrap_or_else(|| "None".into())
                            )
                        })
                        .collect();
                    println!("  cores: {}", parts.join("  "));
                }
            }
            if !truthy(bg.get("on")) {
                println!("  bg: off (no timer interrupt)");
            }
            for (app_id, s) in bg
                .iter()
                .filter(|(k, v)| v.is_object() && k.as_str() != "front")
            {
                let gs = |k: &str| s.get(k).map(pystr).unwrap_or_else(|| "None".into());
                println!(
                    "  bg {}: {}  cpu {} ms  ticks {} (forced {}, starved {})  slices {}  spare {} ms  overruns {}  max {} us",
                    app_id,
                    gs("state"),
                    gs("cpu_ms"),
                    gs("ticks"),
                    gs("forced"),
                    gs("starved"),
                    gs("slices"),
                    gs("spare_ms"),
                    gs("overruns"),
                    gs("max_us")
                );
            }
        }
        if !a.flag("watch") {
            return Ok(());
        }
        sleep(1.0);
    }
}

fn cmd_logs(g: &G, a: &crate::argp::Args) -> R<()> {
    let c = console_g(g, true)?;
    let out = io::stdout();
    if a.flag("previous") {
        let (r, data) = c.request("GET", "/v1/logs?previous=1", Body::None, None, None)?;
        let ms: i64 = r
            .header("X-Log-Uptime-Ms")
            .and_then(|v| v.trim().parse().ok())
            .unwrap_or(0);
        eprint!(
            "previous boot ended by {} after {:.1} s\n",
            r.header("X-Log-Ended")
                .filter(|s| !s.is_empty())
                .unwrap_or("?"),
            ms as f64 / 1000.0
        );
        let mut o = out.lock();
        o.write_all(&data)?;
        o.flush()?;
        return Ok(());
    }
    let path = if a.flag("all") {
        "/v1/logs?since=0"
    } else {
        "/v1/logs"
    };
    let (r, data) = c.request("GET", path, Body::None, None, None)?;
    {
        let mut o = out.lock();
        o.write_all(&data)?;
        o.flush()?;
    }
    if !a.flag("follow") {
        return Ok(());
    }
    let nxt = r
        .header("X-Log-Next")
        .filter(|s| !s.is_empty())
        .unwrap_or("0")
        .to_string();
    let tok = c.token.clone().unwrap_or_default();
    let mut ws = match http::ws_connect(
        &c.host,
        PORT,
        &format!("/v1/logs/stream?since={nxt}"),
        &tok,
        Duration::from_secs_f64(c.timeout),
    ) {
        Ok(w) => w,
        Err(m) => return die(m),
    };
    while let Ok(Some(p)) = ws.next_frame() {
        let mut o = out.lock();
        o.write_all(&p)?;
        o.flush()?;
    }
    Ok(())
}

fn cmd_shot(g: &G, a: &crate::argp::Args) -> R<()> {
    let c = console_g(g, true)?;
    if a.flag("list") {
        let r = c.json("GET", "/v1/screenshot?list=1", None)?;
        for p in r
            .get("planes")
            .and_then(|v| v.as_array())
            .cloned()
            .unwrap_or_default()
        {
            let ov = p["overlay"].as_i64().unwrap_or(-1);
            let what = if ov < 0 {
                "main".to_string()
            } else {
                format!("overlay {ov}")
            };
            let alpha = p["alpha"].as_i64().unwrap_or(0) * 100;
            println!(
                "plane {}: {:10} {}x{} at {},{} shown {}x{} alpha {}%",
                pystr(&p["plane"]),
                what,
                pystr(&p["src"][0]),
                pystr(&p["src"][1]),
                pystr(&p["pos"][0]),
                pystr(&p["pos"][1]),
                pystr(&p["size"][0]),
                pystr(&p["size"][1]),
                alpha.div_euclid(4095)
            );
        }
        return Ok(());
    }
    let t0 = now();
    let mut qs = format!("/v1/screenshot?scale={}", a.int("scale").unwrap_or(1));
    if let Some(pl) = a.int("plane") {
        qs += &format!("&plane={pl}");
    }
    let (_, data) = c.request("GET", &qs, Body::None, None, Some(120.0))?;
    let out = a.get("out").unwrap_or("shot.png").to_string();
    if out.to_lowercase().ends_with(".ppm") {
        std::fs::write(&out, &data)?;
    } else {
        let mut parts = data.splitn(4, |b| *b == b'\n');
        let _p6 = parts.next();
        let dims = String::from_utf8_lossy(parts.next().unwrap_or(b"")).into_owned();
        let _max = parts.next();
        let rgb = parts.next().unwrap_or(b"");
        let mut it = dims
            .split_whitespace()
            .map(|x| x.parse::<u32>().unwrap_or(0));
        let (w, h) = (it.next().unwrap_or(0), it.next().unwrap_or(0));
        let need = (w as usize * h as usize * 3).min(rgb.len());
        crate::util::png_write(&out, w, h, &rgb[..need])?;
    }
    println!("{}  ({} KB in {:.1} s)", out, data.len() / 1024, now() - t0);
    Ok(())
}

const PAD_AXES: [&str; 6] = ["lx", "ly", "rx", "ry", "lt", "rt"];

fn usage_exit(m: &str) -> R<()> {
    die(m.to_string())
}

fn cmd_mouse(g: &G, a: &crate::argp::Args) -> R<()> {
    let v = a.list("args");
    let what = a.get("what").unwrap_or("");
    let body = match what {
        "move" => {
            if v.len() != 2 {
                return usage_exit("pinctl mouse move DX DY");
            }
            let (x, y) = (pyint(&v[0])?, pyint(&v[1])?);
            json!({"move": [x, y]})
        }
        "click" | "down" | "up" => {
            let b = v
                .first()
                .map(|s| s.to_lowercase())
                .unwrap_or_else(|| "l".into());
            let b = b.chars().next().map(|c| c.to_string()).unwrap_or_default();
            if !"lrm".contains(b.as_str()) {
                return usage_exit("pinctl mouse click [l|r|m]");
            }
            let name = match b.as_str() {
                "r" => "right",
                "m" => "middle",
                "l" => "left",
                _ => "left",
            };
            if b.is_empty() {
                // ''[:1] is '' and '' in 'lrm' is True in Python: KeyError there
                return die("pinctl mouse click [l|r|m]");
            }
            json!({"button": name, "action": what})
        }
        _ => {
            if v.len() != 1 {
                return usage_exit("pinctl mouse wheel N   (+ = up)");
            }
            json!({"wheel": pyint(&v[0])?})
        }
    };
    console_g(g, true)?.json("POST", "/v1/input/mouse", Some(&body))?;
    Ok(())
}

fn pyint(s: &str) -> R<i64> {
    crate::argp::parse_int(s).ok_or_else(|| {
        Fail::Exit(format!(
            "pinctl: invalid literal for int() with base 10: {}",
            crate::pyjson::str_repr(s)
        ))
    })
}

fn cmd_pointer(g: &G, a: &crate::argp::Args) -> R<()> {
    let on = if a.get("state") == Some("on") { 1 } else { 0 };
    console_g(g, true)?.json("POST", "/v1/pointer", Some(&json!({"on": on})))?;
    Ok(())
}

fn cmd_view(g: &G, a: &crate::argp::Args) -> R<()> {
    let c = console_g(g, true)?;
    let r = c.json("POST", "/v1/view/code", Some(&json!({})))?;
    if !truthy(r.get("ok")) || !truthy(r.get("code")) {
        let e = r
            .get("error")
            .map(pystr)
            .unwrap_or_else(|| crate::pyjson::pyrepr(&r));
        return die(format!("pinctl: view: no code: {e}"));
    }
    let path = r
        .get("path")
        .filter(|v| truthy(Some(v)))
        .map(pystr)
        .unwrap_or_else(|| "/view".into());
    let exp = r
        .get("expires_s")
        .filter(|v| truthy(Some(v)))
        .map(|v| v.as_f64().unwrap_or(120.0).trunc())
        .unwrap_or(120.0);
    let mins = round_even(exp / 60.0).max(1);
    if a.flag("json") {
        let v = json!({"url": format!("http://{}:{}{}", c.host, PORT, path), "code": r["code"], "expires_s": r.get("expires_s").cloned().unwrap_or(Value::Null)});
        println!("{}", dumps(&v, None));
    } else {
        println!(
            "Open http://{}:{}{} and enter code {} ({} min)",
            c.host,
            PORT,
            path,
            pystr(&r["code"]),
            mins
        );
    }
    Ok(())
}

fn cmd_release(g: &G) -> R<()> {
    console_g(g, true)?.json("POST", "/v1/input/release", Some(&json!({})))?;
    Ok(())
}

fn cmd_key(g: &G, a: &crate::argp::Args, pad: bool) -> R<()> {
    let c = console_g(g, true)?;
    let action = if a.flag("down") {
        "down"
    } else if a.flag("up") {
        "up"
    } else {
        "tap"
    };
    let name = a.get("name").unwrap_or("").to_string();
    if pad {
        if let Some(value) = a.int("value") {
            if !PAD_AXES.contains(&name.to_lowercase().as_str()) {
                return die(format!(
                    "pinctl: a value is for an axis: {}",
                    PAD_AXES.join("|")
                ));
            }
            let mut body = json!({"axis": name.to_lowercase(), "value": value});
            if let Some(k) = a.get("kind") {
                body["kind"] = json!(k);
            }
            c.json("POST", "/v1/input/pad", Some(&body))?;
            return Ok(());
        }
    }
    let mut body = Map::new();
    body.insert((if pad { "button" } else { "key" }).into(), json!(name));
    body.insert("action".into(), json!(action));
    body.insert("hold_ms".into(), json!(a.int("hold").unwrap_or(80)));
    if pad {
        if let Some(k) = a.get("kind") {
            body.insert("kind".into(), json!(k));
        }
    }
    if !pad {
        if let Some(m) = a.get("mods").filter(|m| !m.is_empty()) {
            let mods: Vec<String> = m
                .split(',')
                .map(|x| x.trim().to_string())
                .filter(|x| !x.is_empty())
                .collect();
            body.insert("mods".into(), json!(mods));
        }
    }
    c.json(
        "POST",
        if pad {
            "/v1/input/pad"
        } else {
            "/v1/input/key"
        },
        Some(&Value::Object(body)),
    )?;
    Ok(())
}

/// Holds an upload to `rate` bytes/s (--rate, for old kernels).
struct Paced<'a> {
    f: &'a mut dyn Read,
    rate: f64,
    n: u64,
    t0: f64,
}

impl Read for Paced<'_> {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        let k = buf.len().min(8192);
        let n = self.f.read(&mut buf[..k])?;
        self.n += n as u64;
        let ahead = self.n as f64 / self.rate - (now() - self.t0);
        sleep(ahead);
        Ok(n)
    }
}

fn upload(c: &Console, method: &str, path: &str, local: &str, what: &str) -> R<Value> {
    let size = std::fs::metadata(local)?.len();
    let t0 = now();
    let mut f = std::fs::File::open(local)?;
    let (_, data) = if c.rate > 0 {
        let mut p = Paced {
            f: &mut f,
            rate: c.rate as f64 * 1024.0,
            n: 0,
            t0: now(),
        };
        c.request(
            method,
            path,
            Body::Reader(&mut p, size),
            Some("application/octet-stream"),
            Some(600.0),
        )?
    } else {
        c.request(
            method,
            path,
            Body::Reader(&mut f, size),
            Some("application/octet-stream"),
            Some(600.0),
        )?
    };
    let res: Value = serde_json::from_slice(&data)
        .map_err(|e| Fail::Exit(format!("pinctl: {what}: bad JSON from the console ({e})")))?;
    let want = sha256_file(local)?;
    if res.get("sha256").and_then(|v| v.as_str()) != Some(want.as_str()) {
        let got = res
            .get("sha256")
            .map(pystr)
            .unwrap_or_else(|| "None".into());
        return die(format!(
            "pinctl: {what}: checksum mismatch (console {got}, local {want})"
        ));
    }
    let dt = (now() - t0).max(1e-3);
    println!(
        "{what}: {size} bytes in {dt:.1} s ({:.2} MB/s), sha256 ok",
        size as f64 / dt / 1e6
    );
    Ok(res)
}

fn is_fat_image(path: &str) -> bool {
    let mut b = vec![0u8; 512];
    let n = std::fs::File::open(path)
        .and_then(|mut f| f.read(&mut b))
        .unwrap_or(0);
    n == 512
        && b[0] == 0xEB
        && &b[510..512] == b"\x55\xaa"
        && (&b[54..59] == b"FAT12" || &b[54..59] == b"FAT16")
}

/// The SDK folder: $PINSTANT_SDK, else the one this binary sits in (any
/// parent with tools/mkbootdrive).
pub fn sdk_root() -> Option<PathBuf> {
    if let Some(s) = env("PINSTANT_SDK") {
        return Some(PathBuf::from(s));
    }
    let exe = std::env::current_exe().ok()?;
    let mut d = exe.parent();
    while let Some(p) = d {
        if p.join("tools").join("mkbootdrive").is_dir() {
            return Some(p.to_path_buf());
        }
        d = p.parent();
    }
    None
}

fn boot_image_for(a: &crate::argp::Args) -> R<String> {
    let img = a.get("image").unwrap_or("").to_string();
    if is_fat_image(&img) {
        return Ok(img);
    }
    let sdk = sdk_root().unwrap_or_else(|| PathBuf::from("."));
    let fw = a.get("firmware").map(PathBuf::from).unwrap_or_else(|| {
        sdk.parent()
            .unwrap_or(Path::new("."))
            .join("Pi400ConsoleProject")
            .join("boot")
            .join("firmware")
    });
    if !fw.join("start4.elf").is_file() {
        return die(format!(
            "pinctl: --image needs the Pi firmware (start4.elf ...): --firmware DIR ({} has none)",
            fw.display()
        ));
    }
    let dir = std::env::temp_dir().join(format!("pinctl-bootimg-{}", std::process::id()));
    std::fs::create_dir_all(&dir)?;
    let out = dir.join("boot.img");
    let image = crate::bootdrive::make_bootimg(&out, &fw, Path::new(&img), 1, None, None)
        .map_err(Fail::Exit)?;
    println!(
        "mkbootdrive: {} {} bytes, sha256 {} (os {})",
        out.display(),
        image["size"],
        image["sha256"].as_str().unwrap_or(""),
        image["version"]
    );
    Ok(out.to_string_lossy().into_owned())
}

/// A fresh status check, enforcing the existing shared-Pi deployment rule.
pub fn activity_refusal(st: &Value) -> Option<String> {
    let unknown = "console activity is unknown (status needs program.front and input_idle_s)";
    let front = match st
        .get("program")
        .and_then(Value::as_object)
        .and_then(|p| p.get("front"))
    {
        Some(front) if st.get("input_idle_s").is_some() => front,
        _ => return Some(unknown.into()),
    };
    if !front.is_null() {
        let kind = match front.get("kind").and_then(Value::as_str) {
            Some(kind @ ("game" | "shell" | "saver" | "micro" | "background")) => kind,
            _ => return Some(unknown.into()),
        };
        if kind == "game" {
            return Some(
                "a game is on screen; return to the dashboard before deploying or rebooting".into(),
            );
        }
    }
    let idle = &st["input_idle_s"];
    if !idle.is_null() {
        let idle = match idle.as_f64() {
            Some(idle) if idle.is_finite() && idle >= 0.0 => idle,
            _ => return Some(unknown.into()),
        };
        if idle < 120.0 {
            return Some(format!(
                "real input was {} s ago (need at least 120 s idle)",
                fmt_g(idle)
            ));
        }
    }
    None
}

fn guard_activity(c: &Console, action: &str) -> R<()> {
    if std::env::var("PINCTL_ALLOW_ACTIVE_USE").as_deref() == Ok("1") {
        eprintln!("pinctl: {action}: activity guard overridden by PINCTL_ALLOW_ACTIVE_USE=1 (requires explicit user authorization)");
        return Ok(());
    }
    let status = c.json("GET", "/v1/status", None).map_err(|e| {
        Fail::Exit(format!(
            "pinctl: {action} refused: cannot verify current console activity ({e})"
        ))
    })?;
    if let Some(reason) = activity_refusal(&status) {
        return die(format!("pinctl: {action} refused: {reason}"));
    }
    Ok(())
}

fn cmd_deploy_os(g: &G, a: &crate::argp::Args) -> R<()> {
    let mut c = console_g(g, true)?;
    let image_mode = a.flag("image_mode");
    let direct = a.flag("direct");
    if image_mode {
        if direct {
            return die("pinctl: --image always goes through tryboot (no --direct)");
        }
        let img = boot_image_for(a)?;
        guard_activity(&c, "deploy-os")?;
        if let Err(e) = upload(&c, "POST", "/v1/os/deploy?target=img", &img, "tryboot.img") {
            if let Fail::Exit(m) = &e {
                if m.contains("target=next|current") {
                    return die("pinctl: this console's kernel has no boot.img support (build it with USE_BOOTIMG=1)");
                }
            }
            return Err(e);
        }
    } else {
        let target = if direct { "current" } else { "next" };
        guard_activity(&c, "deploy-os")?;
        upload(
            &c,
            "POST",
            &format!("/v1/os/deploy?target={target}"),
            a.get("image").unwrap_or(""),
            &format!("os/{target}/kernel8.img"),
        )?;
    }
    if a.flag("no_reboot") {
        return Ok(());
    }
    guard_activity(&c, "reboot")?;
    c.json("POST", "/v1/reboot", Some(&json!({"tryboot": !direct})))?;
    let how = if direct {
        ""
    } else if image_mode {
        " (tryboot into tryboot.img)"
    } else {
        " (tryboot into os/next)"
    };
    println!("rebooting{how}");
    if direct {
        if a.flag("wait") {
            wait_back(&mut c, 90.0)?;
        }
        return Ok(());
    }
    wait_back(&mut c, 240.0)?;
    let r = c
        .json("POST", "/v1/os/confirm", None)
        .unwrap_or_else(|_| json!({}));
    if truthy(r.get("confirmed")) {
        println!(
            "confirmed: {} after 30 s healthy",
            if image_mode {
                "tryboot.img becomes boot.img"
            } else {
                "os/next becomes os/current"
            }
        );
    } else {
        println!("nothing to confirm (an older kernel promotes on its own)");
    }
    Ok(())
}

fn wait_back(c: &mut Console, limit: f64) -> R<()> {
    sleep(5.0);
    let end = now() + limit;
    let t_lost = now();
    while now() < end {
        if c.json_t("GET", "/v1/hello", None, Some(3.0)).is_err() {
            if (!c.explicit || now() - t_lost > 20.0) && relocate(c) {
                continue;
            }
            sleep(2.0);
            continue;
        }
        match c.json_t("GET", "/v1/status", None, Some(5.0)) {
            Ok(st) => println!("back up: kernel {}, {} fps", pystr(&st["kernel"]["build"]), pystr(&st["fps"])),
            Err(Fail::Exit(e)) => println!("back up, but {e} (tokens of a console without a system drive end at reboot: pair again)"),
            Err(e) => return Err(e),
        }
        return Ok(());
    }
    die(format!(
        "pinctl: console did not come back within {} s",
        limit as i64
    ))
}

fn cmd_deploy_pkg(g: &G, a: &crate::argp::Args) -> R<()> {
    let c = console_g(g, true)?;
    let pkg = a.get("pkg").unwrap_or("");
    let name = basename(pkg);
    upload(
        &c,
        "POST",
        &format!("/v1/shell/deploy?name={}", quote(&name)),
        pkg,
        &format!("card:/pinstant/inbox/{name}"),
    )?;
    println!("installing on the console (watch \"pinctl logs -f\")");
    Ok(())
}

const UI_TARGETS: &[&str] = &[
    "app",
    "dashboard.home",
    "dashboard.games",
    "dashboard.emulated",
    "dashboard.apps",
    "dashboard.store",
    "dashboard.settings",
    "dashboard.settings.storage",
    "dashboard.settings.account",
    "dashboard.settings.stores",
    "dashboard.settings.network",
    "dashboard.settings.engines",
    "dashboard.settings.system",
    "dashboard.settings.theme",
    "dashboard.settings.screensaver",
    "dashboard.details",
    "overlay.home",
    "overlay.game",
    "overlay.apps",
    "overlay.status",
    "overlay.devices",
    "overlay.settings",
    "overlay.wifi",
    "overlay.close",
];

fn debug_id(id: &str) -> R<()> {
    if id.is_empty()
        || id.len() > 64
        || matches!(id, "." | "..")
        || !id
            .bytes()
            .all(|c| c.is_ascii_alphanumeric() || matches!(c, b'_' | b'-' | b'.'))
    {
        return die("pinctl: invalid app ID (1..64 ASCII letters, digits, _, - or .)");
    }
    Ok(())
}

fn debug_navigate(g: &G, target: &str, id: Option<&str>) -> R<()> {
    if !UI_TARGETS.contains(&target) {
        return die(format!(
            "pinctl: unknown UI target: {target} (use ui --list)"
        ));
    }
    if matches!(target, "app" | "dashboard.details") {
        match id {
            Some(id) => debug_id(id)?,
            None => return die(format!("pinctl: {target} requires an app ID")),
        }
    } else if id.is_some() {
        return die(format!("pinctl: {target} does not accept an app ID"));
    }
    let mut body = json!({"target": target});
    if let Some(id) = id {
        body["id"] = json!(id);
    }
    let r = console_g(g, true)?.json("POST", "/v1/debug/navigate", Some(&body)).map_err(|e| {
        if let Fail::Exit(ref message) = e {
            if message.starts_with("pinctl: POST /v1/debug/navigate: bad JSON") {
                return Fail::Exit("pinctl: debug navigation returned an invalid acceptance response".into());
            }
            for code in [404, 405, 501] {
                if message.starts_with(&format!("pinctl: POST /v1/debug/navigate: HTTP {code} ")) {
                    return Fail::Exit(format!("pinctl: debug navigation unsupported (HTTP {code}); update kernel/dashboard; launch --defer uses the legacy queue"));
                }
            }
        }
        e
    })?;
    if r.get("ok") != Some(&Value::Bool(true))
        || r.get("accepted") != Some(&Value::Bool(true))
        || r.get("serial").and_then(Value::as_u64).is_none()
    {
        return die("pinctl: debug navigation returned an invalid acceptance response");
    }
    println!(
        "accepted: {target}{} (serial {})",
        id.map(|id| format!(" {id}")).unwrap_or_default(),
        r["serial"]
    );
    Ok(())
}

fn cmd_ui(g: &G, a: &crate::argp::Args) -> R<()> {
    if a.flag("list") {
        if a.get("target").is_some() || a.get("id").is_some() {
            return die("pinctl: ui --list does not accept TARGET or ID");
        }
        for target in UI_TARGETS {
            println!(
                "{target}{}",
                if matches!(*target, "app" | "dashboard.details") {
                    " ID"
                } else {
                    ""
                }
            );
        }
        return Ok(());
    }
    match a.get("target") {
        Some(target) => debug_navigate(g, target, a.get("id")),
        None => die("pinctl: ui requires TARGET (use --list)"),
    }
}

fn cmd_launch(g: &G, a: &crate::argp::Args) -> R<()> {
    let id = a.get("id").unwrap_or("");
    debug_id(id)?;
    if !a.flag("defer") {
        return debug_navigate(g, "app", Some(id));
    }
    let r = console_g(g, true)?.json("POST", "/v1/app/launch", Some(&json!({"id": id})))?;
    match r.get("deferred") {
        Some(Value::Bool(true)) => println!(
            "launch queued: {id} starts when the running program exits (the dashboard counts: quit it, or start the app from the dashboard)"
        ),
        Some(Value::Bool(false)) => println!("launching {id}"),
        _ => println!("launch requested: {id} (if the dashboard or another program is running, it starts only once that program exits)"),
    }
    Ok(())
}

fn cmd_ls(g: &G, a: &crate::argp::Args) -> R<()> {
    let path = a.get("path").unwrap_or("sys:/");
    let r = console_g(g, true)?.json("GET", &format!("/v1/fs/list?path={}", quote(path)), None)?;
    for e in r
        .get("entries")
        .and_then(|v| v.as_array())
        .cloned()
        .unwrap_or_default()
    {
        let dir = truthy(e.get("dir"));
        println!(
            "{} {:>12}  {}{}",
            if dir { "d" } else { "-" },
            pystr(&e["size"]),
            pystr(&e["name"]),
            if dir { "/" } else { "" }
        );
    }
    if truthy(r.get("truncated")) {
        println!("... (truncated)");
    }
    Ok(())
}

/// System-drive files that hold secrets: never printed or saved unless --force.
const SECRET_FILES: [&str; 2] = ["system/remote.json", "system/stores.json"];

pub fn is_secret(remote: &str) -> bool {
    let (vol, path) = remote.split_once(':').unwrap_or((remote, ""));
    let path = path.replace('\\', "/");
    let path: Vec<&str> = path
        .split('/')
        .filter(|p| !p.is_empty() && *p != ".")
        .collect();
    let path = path.join("/").to_lowercase();
    vol.to_lowercase() == "sys"
        && SECRET_FILES
            .iter()
            .any(|f| path == *f || path.starts_with(&format!("{f}.")))
}

fn cmd_get(g: &G, a: &crate::argp::Args) -> R<()> {
    let remote = a.get("remote").unwrap_or("");
    if is_secret(remote) && !a.flag("force") {
        return die(format!(
            "pinctl: get: {remote} holds token hashes / credentials; not printed or saved without --force (never commit or share it)"
        ));
    }
    let c = console_g(g, true)?;
    let mut r = c.stream(
        "GET",
        &format!("/v1/fs/file?path={}", quote(remote)),
        Body::None,
        None,
        Some(600.0),
    )?;
    if r.status != 200 {
        let d = r.read_all()?;
        return die(format!(
            "pinctl: get: HTTP {} {}",
            r.status,
            String::from_utf8_lossy(&d[..d.len().min(200)])
        ));
    }
    let to_stdout = a.get("local") == Some("-");
    let local = a.get("local").map(|s| s.to_string()).unwrap_or_else(|| {
        basename(
            remote
                .split_once(':')
                .map(|x| x.1)
                .unwrap_or(remote)
                .trim_end_matches('/'),
        )
    });
    let mut n = 0u64;
    let mut buf = vec![0u8; 65536];
    if to_stdout {
        let so = io::stdout();
        let mut o = so.lock();
        loop {
            let k = r.read(&mut buf)?;
            if k == 0 {
                break;
            }
            o.write_all(&buf[..k])?;
        }
        o.flush()?;
    } else {
        let mut f = std::fs::File::create(&local)?;
        loop {
            let k = r.read(&mut buf)?;
            if k == 0 {
                break;
            }
            f.write_all(&buf[..k])?;
            n += k as u64;
        }
        println!("{local}: {n} bytes");
    }
    Ok(())
}

fn cmd_put(g: &G, a: &crate::argp::Args) -> R<()> {
    let remote = a.get("remote").unwrap_or("");
    upload(
        &console_g(g, true)?,
        "PUT",
        &format!("/v1/fs/file?path={}", quote(remote)),
        a.get("local").unwrap_or(""),
        remote,
    )?;
    Ok(())
}

fn cmd_rm(g: &G, a: &crate::argp::Args) -> R<()> {
    console_g(g, true)?.json(
        "DELETE",
        &format!("/v1/fs/file?path={}", quote(a.get("remote").unwrap_or(""))),
        None,
    )?;
    Ok(())
}

fn cmd_mkdir(g: &G, a: &crate::argp::Args) -> R<()> {
    console_g(g, true)?.json(
        "POST",
        &format!("/v1/fs/mkdir?path={}", quote(a.get("remote").unwrap_or(""))),
        None,
    )?;
    Ok(())
}

fn cmd_reboot(g: &G, a: &crate::argp::Args) -> R<()> {
    let mut c = console_g(g, true)?;
    let tb = a.flag("tryboot");
    guard_activity(&c, "reboot")?;
    c.json("POST", "/v1/reboot", Some(&json!({"tryboot": tb})))?;
    println!("rebooting{}", if tb { " (tryboot)" } else { "" });
    if a.flag("wait") {
        wait_back(&mut c, 90.0)?;
    }
    Ok(())
}

fn cmd_udpburst(g: &G, a: &crate::argp::Args) -> R<()> {
    let c = console_g(g, true)?;
    let host = c.host.clone();
    let _ = c.json("DELETE", "/v1/debug/udpsink", None);
    let (count, size, port) = (
        a.int("count").unwrap_or(400),
        a.int("size").unwrap_or(1400),
        a.int("port").unwrap_or(5999),
    );
    let (depth, bursts, gap) = (
        a.int("depth").unwrap_or(0),
        a.int("bursts").unwrap_or(1),
        a.int("gap").unwrap_or(200),
    );
    let mode = a.get("mode").unwrap_or("frame").to_string();
    let mut qs = format!("/v1/debug/udpsink?port={port}");
    if depth != 0 {
        qs += &format!("&depth={depth}");
    }
    let spin_ms = if mode == "spin" {
        (bursts as f64 * (gap as f64 + 50.0) + 600.0) as i64
    } else {
        0
    };
    let mut th = None;
    if mode == "spin" {
        let c2 = c.clone();
        let q2 = format!("{qs}&spin_ms={spin_ms}");
        th = Some(std::thread::spawn(move || {
            c2.json_t("POST", &q2, None, Some(spin_ms as f64 / 1000.0 + 20.0))
                .ok()
        }));
        sleep(0.3);
    } else {
        c.json("POST", &qs, None)?;
        sleep(0.2);
    }
    let sk = socket2::Socket::new(socket2::Domain::IPV4, socket2::Type::DGRAM, None)?;
    let _ = sk.set_send_buffer_size(8 << 20);
    let sk: UdpSocket = sk.into();
    let mut payload = vec![0u8; size.max(8) as usize];
    for (i, b) in payload.iter_mut().enumerate() {
        *b = (i as u32).wrapping_mul(2654435761).to_be_bytes()[0];
    }
    let target = format!("{host}:{port}");
    let mut total_s = 0.0;
    for b in 0..bursts {
        let bid = ((now() * 1000.0) as u64 + b as u64) as u32;
        let t0 = std::time::Instant::now();
        for i in 0..count {
            payload[0..4].copy_from_slice(&bid.to_be_bytes());
            payload[4..8].copy_from_slice(&(i as u32).to_be_bytes());
            sk.send_to(&payload, &target)?;
        }
        total_s += t0.elapsed().as_secs_f64();
        if b + 1 < bursts {
            sleep(gap as f64 / 1000.0);
            if mode == "frame" {
                let r = c.json("GET", "/v1/debug/udpsink", None)?;
                println!(
                    "burst {}: {}/{} received",
                    b + 1,
                    pystr(&r["unique"]),
                    count
                );
            }
        }
    }
    let r = if mode == "spin" {
        th.unwrap()
            .join()
            .ok()
            .flatten()
            .unwrap_or_else(|| json!({}))
    } else {
        sleep(0.5);
        c.json("GET", "/v1/debug/udpsink", None)?
    };
    c.json("DELETE", "/v1/debug/udpsink", None)?;
    let per = total_s / bursts as f64;
    let mbit = if total_s > 0.0 {
        (count * size * 8) as f64 / per / 1e6
    } else {
        0.0
    };
    println!(
        "sent {bursts} x {count} x {size} B, {:.1} ms per burst ({mbit:.0} Mbit/s)",
        per * 1000.0
    );
    let gs = |k: &str| r.get(k).map(pystr).unwrap_or_else(|| "None".into());
    let unique = r.get("unique").and_then(|v| v.as_i64()).unwrap_or(0);
    println!(
        "last burst: {}/{} received, lost {} (socket queue {} dropped, NIC ring {} discarded; mode {}, depth {}, {} drains, max batch {})",
        gs("unique"),
        count,
        count - unique,
        gs("socket_dropped"),
        gs("nic_discards"),
        gs("mode"),
        gs("depth"),
        gs("drains"),
        gs("max_batch")
    );
    if a.flag("json") {
        println!("{}", dumps(&r, Some(2)));
    }
    Ok(())
}

fn cmd_tokens(g: &G) -> R<()> {
    let r = console_g(g, true)?.json("GET", "/v1/tokens", None)?;
    for t in r
        .get("tokens")
        .and_then(|v| v.as_array())
        .cloned()
        .unwrap_or_default()
    {
        println!(
            "{}  {:<22} {}",
            pystr(&t["id"]),
            pystr(&t["created"]),
            pystr(&t["name"])
        );
    }
    Ok(())
}

fn cmd_revoke(g: &G, a: &crate::argp::Args) -> R<()> {
    console_g(g, true)?.json(
        "DELETE",
        &format!("/v1/tokens/{}", a.get("id").unwrap_or("")),
        None,
    )?;
    Ok(())
}

// ------------------------------------------------------------- arguments ---
const COMMANDS: [&str; 31] = [
    "hello",
    "pair",
    "status",
    "perf",
    "logs",
    "shot",
    "screenshot",
    "key",
    "pad",
    "release",
    "pointer",
    "mouse",
    "deploy-os",
    "deploy-shell",
    "deploy-app",
    "launch",
    "ui",
    "ls",
    "get",
    "put",
    "rm",
    "mkdir",
    "reboot",
    "udpburst",
    "lock",
    "unlock",
    "tokens",
    "view",
    "revoke",
    "",
    "",
];

fn global_parser(prog: &str) -> Parser {
    let mut p = Parser::new(prog);
    p.description = "Pinstant console remote tools";
    p.opt(
        Opt::val(&["--host"], "host", Ty::Str, None)
            .help("console address (default: pinstant.local via mDNS, or $PINCTL_HOST)"),
    );
    p.opt(
        Opt::val(&["--token"], "token", Ty::Str, None)
            .help("bearer token (default: saved by \"pinctl pair\", or $PINCTL_TOKEN)"),
    );
    p.opt(Opt::val(&["--timeout"], "timeout", Ty::Float, Some("30")));
    p.opt(
        Opt::val(&["--rate"], "rate", Ty::Int, Some("0"))
            .metavar("KB/s")
            .help("limit upload speed (only for consoles with kernels before 2026-12-05 that stall on big uploads)"),
    );
    p.pos(Pos::new("cmd", Nargs::One, Ty::Str, None).choices(&COMMANDS[..29]));
    p.reference_help = help_snapshot("");
    p
}

fn help_snapshot(command: &str) -> Option<String> {
    let help: Value = serde_json::from_str(include_str!("ctl_help.json")).ok()?;
    help.get(command)?.as_str().map(str::to_string)
}

fn sub_parser(prog: &str, cmd: &str) -> Parser {
    let mut s = Parser::new(&format!("{prog} {cmd}"));
    let flag = |n: &[&'static str], d: &'static str| Opt::flag(n, d);
    match cmd {
        "pair" => {
            s.pos(
                Pos::new("target", Nargs::Opt, Ty::Str, None).help("ip[:port] shown in Settings"),
            );
            s.opt(Opt::val(&["--name"], "name", Ty::Str, None));
            s.opt(Opt::val(&["--code"], "code", Ty::Str, None));
        }
        "status" => {
            s.opt(
                flag(&["--brief"], "brief").help("only the one-line \"who is using it\" summary"),
            );
        }
        "perf" => {
            s.opt(flag(&["-w", "--watch"], "watch"));
        }
        "logs" => {
            s.opt(flag(&["-f", "--follow"], "follow"));
            s.opt(flag(&["--all"], "all").help("whole log ring, not just what is new"));
            s.opt(
                flag(&["--previous"], "previous")
                    .help("the previous boot's log (after a crash, hang or reboot)"),
            );
        }
        "shot" | "screenshot" => {
            s.pos(Pos::new("out", Nargs::Opt, Ty::Str, Some("shot.png")));
            s.opt(Opt::val(&["--scale"], "scale", Ty::Int, Some("1")).choices(&["1", "2", "4"]));
            s.opt(
                Opt::val(&["--plane"], "plane", Ty::Int, None)
                    .metavar("N")
                    .help(
                    "one HVS plane only (0 = main, see --list); default: every plane composited",
                ),
            );
            s.opt(flag(&["--list"], "list").help("list the planes on screen"));
        }
        "key" | "pad" => {
            s.pos(Pos::new("name", Nargs::One, Ty::Str, None));
            s.opt(flag(&["--down"], "down").group(1));
            s.opt(flag(&["--up"], "up").group(1));
            s.opt(Opt::val(&["--hold"], "hold", Ty::Int, Some("80")).help("tap length in ms"));
            if cmd == "key" {
                s.opt(Opt::val(&["--mods"], "mods", Ty::Str, None).help("ctrl,shift,alt,gui"));
            } else {
                s.pos(
                    Pos::new("value", Nargs::Opt, Ty::Int, None)
                        .help("axis position (name lx|ly|rx|ry: -32768..32767, lt|rt: 0..32767)"),
                );
                s.opt(
                    Opt::val(&["--kind"], "kind", Ty::Str, None)
                        .choices(&["xboxone", "xbox360", "ps4", "ps5", "switch", "generic"])
                        .help("controller type (default: keep the current one, xboxone at first)"),
                );
            }
        }
        "pointer" => {
            s.pos(Pos::new("state", Nargs::One, Ty::Str, None).choices(&["on", "off"]));
        }
        "mouse" => {
            s.pos(
                Pos::new("what", Nargs::One, Ty::Str, None)
                    .choices(&["move", "click", "down", "up", "wheel"]),
            );
            s.pos(Pos::new("args", Nargs::Star, Ty::Str, None));
        }
        "deploy-os" => {
            s.pos(Pos::new("image", Nargs::One, Ty::Str, None));
            s.opt(
                flag(&["--direct"], "direct")
                    .help("write os/current and reboot normally (no fallback)"),
            );
            s.opt(flag(&["--no-reboot"], "no_reboot"));
            s.opt(flag(&["--wait"], "wait"));
            s.opt(flag(&["--image"], "image_mode").help(
                "boot.img A/B: send a boot.img (or build one around kernel8.img) as tryboot.img",
            ));
            s.opt(Opt::val(&["--firmware"], "firmware", Ty::Str, None).help(
                "Pi firmware folder for building the boot.img (default: the console project's)",
            ));
        }
        "deploy-shell" | "deploy-app" => {
            s.pos(Pos::new("pkg", Nargs::One, Ty::Str, None));
        }
        "launch" => {
            s.pos(Pos::new("id", Nargs::One, Ty::Str, None));
            s.opt(
                flag(&["--defer"], "defer")
                    .help("use the legacy launch queue instead of direct debug launch"),
            );
        }
        "ui" => {
            s.pos(Pos::new("target", Nargs::Opt, Ty::Str, None));
            s.pos(Pos::new("id", Nargs::Opt, Ty::Str, None));
            s.opt(
                flag(&["--list"], "list")
                    .help("list navigation targets without contacting a console"),
            );
        }
        "ls" => {
            s.pos(Pos::new("path", Nargs::Opt, Ty::Str, Some("sys:/")));
        }
        "get" => {
            s.pos(Pos::new("remote", Nargs::One, Ty::Str, None));
            s.pos(Pos::new("local", Nargs::Opt, Ty::Str, None).help("file, or - for stdout"));
            s.opt(
                flag(&["--force"], "force").help("allow system/remote.json and system/stores.json"),
            );
        }
        "put" => {
            s.pos(Pos::new("local", Nargs::One, Ty::Str, None));
            s.pos(Pos::new("remote", Nargs::One, Ty::Str, None));
        }
        "rm" | "mkdir" => {
            s.pos(Pos::new("remote", Nargs::One, Ty::Str, None));
        }
        "reboot" => {
            s.opt(flag(&["--tryboot"], "tryboot"));
            s.opt(flag(&["--wait"], "wait"));
        }
        "udpburst" => {
            s.opt(Opt::val(&["--count"], "count", Ty::Int, Some("400")));
            s.opt(Opt::val(&["--size"], "size", Ty::Int, Some("1400")));
            s.opt(Opt::val(&["--port"], "port", Ty::Int, Some("5999")));
            s.opt(
                Opt::val(&["--depth"], "depth", Ty::Int, Some("0"))
                    .help("socket queue (default: the kernel default)"),
            );
            s.opt(
                Opt::val(&["--mode"], "mode", Ty::Str, Some("frame"))
                    .choices(&["frame", "spin"])
                    .help("frame: the console reads once per frame; spin: it polls continuously"),
            );
            s.opt(Opt::val(&["--bursts"], "bursts", Ty::Int, Some("1")));
            s.opt(Opt::val(&["--gap"], "gap", Ty::Int, Some("200")).help("ms between bursts"));
            s.opt(flag(&["--json"], "json"));
        }
        "lock" => {
            s.opt(
                Opt::val(&["--owner", "--name"], "owner", Ty::Str, None).help(
                    "who holds it, may contain spaces (default: $PINCTL_OWNER or the user name)",
                ),
            );
            s.opt(flag(&["--status"], "status").help("show the holder, take nothing"));
            s.opt(
                Opt {
                    kind: Kind::OptVal("60"),
                    ..Opt::val(&["--wait"], "wait", Ty::Float, Some("0"))
                }
                .metavar("MIN")
                .help("queue: keep trying for MIN minutes (default 60 if MIN is left out)"),
            );
        }
        "unlock" => {
            s.opt(Opt::val(&["--owner", "--name"], "owner", Ty::Str, None));
            s.opt(flag(&["--force"], "force"));
        }
        "view" => {
            s.opt(flag(&["--json"], "json"));
        }
        "revoke" => {
            s.pos(Pos::new("id", Nargs::One, Ty::Str, None));
        }
        _ => {}
    }
    s.reference_help = help_snapshot(cmd);
    s
}

/// pinctl's main: argv without the program name. Returns the exit status.
pub fn main(argv: &[String]) -> i32 {
    let prog = "pinctl";
    let gp = global_parser(prog);
    let ga = gp.parse_or_exit(argv, true);
    let cmd = match ga.get("__cmd") {
        Some(c) => c.to_string(),
        None => gp.fail("the following arguments are required: cmd"),
    };
    if !COMMANDS[..29].contains(&cmd.as_str()) {
        gp.fail(&format!(
            "argument cmd: invalid choice: {} (choose from {})",
            crate::pyjson::str_repr(&cmd),
            crate::argp::choice_list(&COMMANDS[..29], false)
        ));
    }
    let sp = sub_parser(prog, &cmd);
    let a = match sp.parse(&ga.list("__rest"), false) {
        Ok(crate::argp::Outcome::Args(a)) => a,
        Ok(crate::argp::Outcome::Help) => {
            print!("{}", sp.help_text());
            return 0;
        }
        Err(crate::argp::Error(m)) if m.starts_with("unrecognized arguments:") => gp.fail(&m),
        Err(crate::argp::Error(m)) => sp.fail(&m),
    };
    let mut g = G {
        host: ga.get("host").map(|s| s.to_string()),
        token: ga.get("token").map(|s| s.to_string()),
        timeout: ga.float("timeout").unwrap_or(30.0),
        rate: ga.int("rate").unwrap_or(0),
    };
    let r = match cmd.as_str() {
        "hello" => cmd_hello(&g),
        "pair" => cmd_pair(&mut g, &a),
        "status" => cmd_status(&g, &a),
        "perf" => cmd_perf(&g, &a),
        "logs" => cmd_logs(&g, &a),
        "shot" | "screenshot" => cmd_shot(&g, &a),
        "key" => cmd_key(&g, &a, false),
        "pad" => cmd_key(&g, &a, true),
        "release" => cmd_release(&g),
        "pointer" => cmd_pointer(&g, &a),
        "mouse" => cmd_mouse(&g, &a),
        "deploy-os" => cmd_deploy_os(&g, &a),
        "deploy-shell" | "deploy-app" => cmd_deploy_pkg(&g, &a),
        "launch" => cmd_launch(&g, &a),
        "ui" => cmd_ui(&g, &a),
        "ls" => cmd_ls(&g, &a),
        "get" => cmd_get(&g, &a),
        "put" => cmd_put(&g, &a),
        "rm" => cmd_rm(&g, &a),
        "mkdir" => cmd_mkdir(&g, &a),
        "reboot" => cmd_reboot(&g, &a),
        "udpburst" => cmd_udpburst(&g, &a),
        "lock" => cmd_lock(&a),
        "unlock" => cmd_unlock(&a),
        "tokens" => cmd_tokens(&g),
        "view" => cmd_view(&g, &a),
        "revoke" => cmd_revoke(&g, &a),
        _ => Ok(()),
    };
    match r {
        Ok(()) => 0,
        Err(Fail::Exit(m)) => {
            eprintln!("{m}");
            1
        }
        Err(Fail::Io(e)) => {
            eprintln!("pinctl: {}", py_os_error(&e));
            1
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn secrets() {
        assert!(is_secret("sys:/system/remote.json"));
        assert!(is_secret("SYS:\\system\\stores.json.tmp"));
        assert!(is_secret("sys:/./system//remote.json"));
        assert!(!is_secret("card:/system/remote.json"));
        assert!(!is_secret("sys:/system/remote.jsonx"));
    }

    #[test]
    fn summary() {
        let st = json!({"program": {"front": {"id": "org.x", "kind": "game"}, "behind": [{"id": "dash", "kind": "shell", "state": "paused"}], "suspended": null}, "input_idle_s": 12});
        assert_eq!(
            status_summary(&st),
            "on screen: org.x (game); behind: dash (shell, paused); suspended: none; last keyboard / pad / mouse use 12 s ago  << someone may be playing: ask before a deploy or reboot"
        );
        assert_eq!(
            status_summary(&json!({})),
            "in use: unknown (kernel before the \"program\" field)"
        );
    }

    #[test]
    fn rsplit() {
        assert_eq!(
            rsplit_ws("A planes 1700000000 host", 2),
            vec!["A planes", "1700000000", "host"]
        );
        assert_eq!(rsplit_ws("A 17", 2), vec!["A", "17"]);
    }

    #[test]
    fn mdns_parse() {
        // response: 1 answer pinstant.local A 192.168.0.10
        let mut d = vec![0, 0, 0x84, 0, 0, 0, 0, 1, 0, 0, 0, 0];
        for l in ["pinstant", "local"] {
            d.push(l.len() as u8);
            d.extend_from_slice(l.as_bytes());
        }
        d.extend_from_slice(&[0, 0, 1, 0x80, 1, 0, 0, 0, 120, 0, 4, 192, 168, 0, 10]);
        assert_eq!(
            parse_a(&d, "pinstant.local").as_deref(),
            Some("192.168.0.10")
        );
    }
}
