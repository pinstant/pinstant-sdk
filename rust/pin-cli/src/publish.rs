// SPDX-License-Identifier: MIT
//! Marketplace publisher. Native TLS, per-origin credentials and streamed uploads.
use crate::argp::{Args, Nargs, Opt, Outcome, Parser, Pos, Ty};
use crate::pyjson::{dumps, pystr, truthy};
use serde_json::{json, Map, Value};
use std::{
    fs,
    io::Read,
    path::{Path, PathBuf},
    time::Duration,
};
pub const PUBLIC: &str = "https://pinstant.ezmuze.co.uk";
#[derive(Debug)]
struct Error {
    code: i32,
    message: String,
    body: Option<Value>,
}
type R<T> = Result<T, Error>;
fn fail<T>(code: i32, m: impl Into<String>) -> R<T> {
    Err(Error {
        code,
        message: m.into(),
        body: None,
    })
}
fn local(e: impl std::fmt::Display) -> Error {
    Error {
        code: 1,
        message: e.to_string(),
        body: None,
    }
}
pub fn server_url(s: &str) -> String {
    match s {
        "public" => PUBLIC,
        _ => s,
    }
    .trim_end_matches('/')
    .into()
}
fn config_path() -> PathBuf {
    if cfg!(windows) {
        if let Some(p) = std::env::var_os("APPDATA") {
            return PathBuf::from(p).join("pinpub").join("config.json");
        }
    }
    std::env::var_os("XDG_CONFIG_HOME")
        .map(PathBuf::from)
        .unwrap_or_else(|| {
            PathBuf::from(
                std::env::var_os(if cfg!(windows) { "USERPROFILE" } else { "HOME" })
                    .unwrap_or_default(),
            )
            .join(".config")
        })
        .join("pinpub")
        .join("config.json")
}
fn load_config() -> Value {
    let old: Value = fs::read(config_path())
        .ok()
        .and_then(|b| serde_json::from_slice(&b).ok())
        .unwrap_or(json!({}));
    let mut tokens = old["tokens"].as_object().cloned().unwrap_or_default();
    let saved = server_url(
        old["server"]
            .as_str()
            .filter(|s| !s.is_empty())
            .unwrap_or(PUBLIC),
    );
    if truthy(old.get("token")) {
        tokens.entry(saved.clone()).or_insert(old["token"].clone());
    }
    let server = std::env::var("PINPUB_SERVER")
        .ok()
        .filter(|s| !s.is_empty())
        .map(|s| server_url(&s))
        .unwrap_or(saved);
    let token = std::env::var("PINPUB_TOKEN")
        .ok()
        .filter(|s| !s.is_empty())
        .map(Value::String)
        .or_else(|| tokens.get(&server).cloned())
        .unwrap_or(Value::Null);
    json!({"tokens":tokens,"server":server,"token":token})
}
fn save_config(cfg: &Value) -> R<()> {
    let path = config_path();
    fs::create_dir_all(path.parent().unwrap()).map_err(local)?;
    let tmp = path.with_extension("tmp");
    fs::write(&tmp, dumps(cfg, Some(2))).map_err(local)?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        fs::set_permissions(&tmp, fs::Permissions::from_mode(0o600)).map_err(local)?;
    }
    fs::rename(tmp, path).map_err(local)
}
fn request(
    cfg: &Value,
    method: &str,
    path: &str,
    data: Option<&Value>,
    file: Option<(&Path, &str)>,
    auth: bool,
    timeout: u64,
) -> R<Value> {
    let server = cfg["server"].as_str().unwrap_or(PUBLIC);
    if auth && !truthy(cfg.get("token")) {
        return fail(2,"not signed in: run `pinpub login --token <TOKEN>` (create a token on the web UI: Account -> Create an API token)");
    }
    // Never follow an upload/authentication redirect to another origin.
    let agent = ureq::AgentBuilder::new()
        .timeout(Duration::from_secs(timeout))
        .redirects(0)
        .build();
    let mut req = agent
        .request(method, &format!("{server}{path}"))
        .set("Accept", "application/json")
        .set("User-Agent", "pinpub/1");
    if auth {
        req = req.set(
            "Authorization",
            &format!("Bearer {}", cfg["token"].as_str().unwrap_or("")),
        );
    }
    let response = if let Some((path, kind)) = file {
        let f = fs::File::open(path).map_err(local)?;
        let len = f.metadata().map_err(local)?.len();
        req.set("Content-Type", kind)
            .set("Content-Length", &len.to_string())
            .send(f)
    } else if let Some(data) = data {
        req.set("Content-Type", "application/json")
            .send_string(&dumps(data, None))
    } else {
        req.call()
    };
    match response {
        Ok(r) => {
            if (300..400).contains(&r.status()) {
                return fail(
                    4,
                    format!(
                        "{}: redirect refused (credentials and uploads stay on the selected store)",
                        r.status()
                    ),
                );
            }
            let mut raw = vec![];
            r.into_reader().read_to_end(&mut raw).map_err(local)?;
            if raw.is_empty() {
                Ok(json!({}))
            } else {
                serde_json::from_slice(&raw).map_err(local)
            }
        }
        Err(ureq::Error::Status(code, r)) => {
            let reason = r.status_text().to_string();
            let raw = r.into_string().unwrap_or_default();
            let b:Value=serde_json::from_str(&raw).unwrap_or_else(|_|json!({"error":if raw.is_empty(){reason.clone()}else{raw.chars().take(500).collect()}}));
            let msg = b.get("error").map(pystr).unwrap_or(reason);
            Err(Error {
                code: if code == 401 || code == 403 {
                    2
                } else if code < 500 {
                    3
                } else {
                    4
                },
                message: format!("{code}: {msg}"),
                body: Some(b),
            })
        }
        Err(e) => fail(4, format!("cannot reach {server}: {e}")),
    }
}
fn get(cfg: &Value, path: &str) -> R<Value> {
    request(cfg, "GET", path, None, None, true, 60)
}
fn post(cfg: &Value, path: &str, data: Option<&Value>) -> R<Value> {
    request(cfg, "POST", path, data, None, true, 60)
}
fn q(s: &str) -> String {
    crate::util::quote(s).replace(':', "%3A")
}
fn form(s: &str) -> String {
    q(s).replace('/', "%2F").replace("%20", "+")
}
fn val<'a>(a: &'a Args, k: &str) -> &'a str {
    a.get(k).unwrap_or("")
}
fn field(v: &Value, k: &str) -> String {
    v.get(k).map(pystr).unwrap_or_default()
}
fn arr<'a>(v: &'a Value, k: &str) -> &'a [Value] {
    v.get(k)
        .and_then(Value::as_array)
        .map(Vec::as_slice)
        .unwrap_or(&[])
}
fn read_json(path: &str) -> R<Value> {
    serde_json::from_slice(&fs::read(path).map_err(|e| local(format!("cannot read {path}: {e}")))?)
        .map_err(|e| local(format!("cannot read {path}: {e}")))
}
fn version(s: &str) -> R<&str> {
    if !regex::Regex::new(r"^\d+\.\d+\.\d+-r\d+$")
        .unwrap()
        .is_match(s)
    {
        fail(
            1,
            format!(
                "version must be <MAJOR.MINOR.PATCH>-r<revision>, e.g. 5.4.6-r1 (got {})",
                crate::pyjson::str_repr(s)
            ),
        )
    } else {
        Ok(s)
    }
}
/// Features that were previews once and are not now (mirrors pinpub.py PREVIEW_GRADUATED):
/// Vulkan left preview in SDK 1.0.0-rc16, so its marker no longer stops a package.
const PREVIEW_GRADUATED: [&str; 1] = ["vulkan"];
/// Packages built with a preview feature (manifest "preview": [...]) are for private and
/// developer use: no store takes them yet (mirrors pinpub.py _refuse_preview).
fn refuse_preview(path: &Path) -> R<()> {
    let manifest = || -> Option<Value> {
        let input = fs::File::open(path).ok()?;
        let decoder = zstd::stream::read::Decoder::new(input).ok()?;
        let mut tar = tar::Archive::new(decoder);
        for entry in tar.entries().ok()? {
            let entry = entry.ok()?;
            if entry
                .path()
                .ok()?
                .to_string_lossy()
                .trim_start_matches(['.', '/'])
                == "manifest.json"
            {
                let mut raw = String::new();
                entry.take(4 * 1024 * 1024).read_to_string(&mut raw).ok()?;
                return serde_json::from_str::<Value>(&raw).ok();
            }
        }
        None
    };
    let m = match manifest() {
        Some(m) => m,
        None => return Ok(()),
    };
    let previews = m["preview"].clone();
    let listed: Vec<String> = match &previews {
        Value::Array(items) => items
            .iter()
            .map(|p| p.as_str().map(str::to_string).unwrap_or_else(|| p.to_string()))
            .collect(),
        Value::String(s) if !s.is_empty() => vec![s.clone()],
        _ => Vec::new(),
    };
    let names = listed
        .into_iter()
        .filter(|p| !PREVIEW_GRADUATED.contains(&p.as_str()))
        .collect::<Vec<_>>()
        .join(", ");
    if !names.is_empty() {
        return fail(
            3,
            format!(
                "{} is built with a preview feature ({names}) and cannot be published to a store yet; it stays a private/developer package (docs/versioning.md)",
                path.file_name().unwrap_or_default().to_string_lossy()
            ),
        );
    }
    // A package that records where its licence stands (shader screensavers) is published only
    // once that is settled.
    if let Some(status) = m.get("license_terms").and_then(|lt| lt.as_object()).and_then(|lt| lt.get("status")) {
        if status.as_str() != Some("confirmed") {
            let shown = status.as_str().map(str::to_string).unwrap_or_else(|| status.to_string());
            return fail(
                3,
                format!(
                    "{}: its licence is not confirmed (license_terms.status is \"{shown}\") and it cannot be published to a store",
                    path.file_name().unwrap_or_default().to_string_lossy()
                ),
            );
        }
    }
    Ok(())
}
fn package_id(path: &Path, explicit: Option<&str>) -> R<String> {
    if let Some(id) = explicit {
        return Ok(id.into());
    }
    let from_archive = || -> Option<String> {
        let input = fs::File::open(path).ok()?;
        let decoder = zstd::stream::read::Decoder::new(input).ok()?;
        let mut tar = tar::Archive::new(decoder);
        for entry in tar.entries().ok()? {
            let entry = entry.ok()?;
            if entry
                .path()
                .ok()?
                .to_string_lossy()
                .trim_start_matches(['.', '/'])
                == "manifest.json"
            {
                let mut raw = String::new();
                entry.take(4 * 1024 * 1024).read_to_string(&mut raw).ok()?;
                return serde_json::from_str::<Value>(&raw).ok()?["id"]
                    .as_str()
                    .map(str::to_string);
            }
        }
        None
    };
    if let Some(id) = from_archive() {
        return Ok(id);
    }
    let name = path.file_name().unwrap_or_default().to_string_lossy();
    let expr = regex::Regex::new(r"^([a-z0-9.-]+)-(\d+)\.tar\.zst$").unwrap();
    expr.captures(&name).map(|m|m[1].to_string()).ok_or_else(||local(format!("cannot tell the game id from {}: name it <id>-<version>.tar.zst (as pinpkg does) or pass --id",crate::pyjson::str_repr(&name))))
}
fn perform(cfg: &mut Value, cmd: &str, a: &Args, json_output: bool) -> R<(Value, String)> {
    let server = field(cfg, "server");
    let gid = val(a, "game_id");
    let id = val(a, "id");
    let name = val(a, "name");
    match cmd {
        "login" => {
            cfg["token"] = json!(val(a, "token"));
            let me = get(cfg, "/api/v1/me")?;
            let default = server.clone();
            let mut tokens = cfg["tokens"].as_object().cloned().unwrap_or_default();
            tokens.insert(server.clone(), cfg["token"].clone());
            save_config(&json!({"server":default,"tokens":tokens}))?;
            let text = format!(
                "signed in to {server} as {} ({}); saved to {}",
                field(&me, "username"),
                field(&me, "role"),
                config_path().display()
            );
            Ok((me, text))
        }
        "whoami" => {
            let me = get(cfg, "/api/v1/me")?;
            let creators = arr(&me, "creators")
                .iter()
                .map(|c| field(c, "id"))
                .collect::<Vec<_>>()
                .join(", ");
            let text = format!(
                "{} ({}) on {server}; creators: {}",
                field(&me, "username"),
                field(&me, "role"),
                if creators.is_empty() {
                    "none"
                } else {
                    &creators
                }
            );
            Ok((me, text))
        }
        "creator create" => {
            let mut body = json!({"id":id,"name":name,"bio":val(a,"bio"),"url":val(a,"url")});
            let links = a.list("link");
            if !links.is_empty() {
                body["links"] = json!(links
                    .iter()
                    .map(|url| json!({"type":"website","url":url}))
                    .collect::<Vec<_>>());
            }
            let r = post(cfg, "/api/v1/publish/creators", Some(&body))?;
            let text = format!("creator {} ({}) saved", field(&r, "id"), field(&r, "name"));
            Ok((r, text))
        }
        "creator list" => {
            let r = get(cfg, "/api/v1/publish/creators")?;
            let mut t = arr(&r, "creators")
                .iter()
                .map(|c| format!("{}\t{}", field(c, "id"), field(c, "name")))
                .collect::<Vec<_>>()
                .join("\n");
            if t.is_empty() {
                t = "no creators (pinpub creator create ...)".into();
            }
            Ok((r, t))
        }
        "game create" | "game update" => {
            let m = read_json(val(a, "from_"))?;
            let mut body = Map::new();
            for k in [
                "id",
                "title",
                "creator",
                "category",
                "age_rating",
                "description",
                "links",
                "license",
            ] {
                if let Some(v) = m.get(k) {
                    body.insert(k.into(), v.clone());
                }
            }
            if m["type"] == "shell" {
                body.insert("category".into(), json!("Dashboards"));
            }
            for k in ["license_note", "video_url"] {
                if let Some(v) = a.get(k) {
                    body.insert(k.into(), json!(v));
                }
            }
            if let Some(path) = a.get("description_file") {
                body.insert(
                    "description".into(),
                    json!(fs::read_to_string(path).map_err(local)?),
                );
            }
            let gid = body
                .get("id")
                .and_then(Value::as_str)
                .ok_or_else(|| local("manifest has no id"))?
                .to_string();
            let exists = match get(cfg, &format!("/api/v1/publish/games/{}", q(&gid))) {
                Ok(_) => true,
                Err(e) if e.body.as_ref().is_some_and(|b| b["code"] == "not_found") => false,
                Err(e) => return Err(e),
            };
            let create = cmd == "game create";
            if create && exists {
                return fail(
                    3,
                    format!("game {gid} already exists; use `pinpub game update`"),
                );
            }
            if !create && !exists {
                return fail(
                    3,
                    format!("game {gid} does not exist; use `pinpub game create`"),
                );
            }
            let r = post(cfg, "/api/v1/publish/games", Some(&Value::Object(body)))?;
            let text = format!(
                "game {} {}: {server}/game/{}",
                field(&r, "id"),
                if create { "created" } else { "updated" },
                field(&r, "id")
            );
            Ok((r, text))
        }
        "media clear-screenshots" => {
            let r = request(
                cfg,
                "DELETE",
                &format!("/api/v1/publish/games/{}/screenshots", q(gid)),
                None,
                None,
                true,
                60,
            )?;
            Ok((r, "screenshots removed".into()))
        }
        "media upload" => {
            let path = Path::new(val(a, "file"));
            if !path.is_file() {
                return fail(1, format!("no such file: {}", path.display()));
            }
            let kind = val(a, "kind");
            let caption = val(a, "caption");
            let qs = format!("kind={}&caption={}", form(kind), form(caption));
            let mime = match path
                .extension()
                .and_then(|s| s.to_str())
                .unwrap_or("")
                .to_ascii_lowercase()
                .as_str()
            {
                "png" => "image/png",
                "jpg" | "jpeg" => "image/jpeg",
                "webp" => "image/webp",
                "gif" => "image/gif",
                "mp4" => "video/mp4",
                "webm" => "video/webm",
                _ => "application/octet-stream",
            };
            let r = request(
                cfg,
                "POST",
                &format!("/api/v1/publish/games/{}/media?{qs}", q(gid)),
                None,
                Some((path, mime)),
                true,
                600,
            )?;
            let mut t = format!(
                "{} uploaded: {server}{}",
                field(&r, "kind"),
                field(&r, "url")
            );
            for w in arr(&r, "warnings") {
                t += &format!("\n  warning: {}", pystr(w));
            }
            Ok((r, t))
        }
        "publish" => {
            let path = Path::new(val(a, "package"));
            if !path.is_file() {
                return fail(1, format!("no such file: {}", path.display()));
            }
            refuse_preview(path)?;
            let gid = package_id(path, a.get("id"))?;
            let ch = if ["release", "stable"].contains(&val(a, "channel")) {
                "release"
            } else {
                "dev"
            };
            if !json_output {
                if ch == "release" {
                    eprintln!("pinpub: RELEASE channel: every console gets this version once it is approved (dev builds: leave out --channel release)");
                }
                eprintln!("uploading {} ({} bytes) as {gid}; the server validates it and builds the delta from the previous version...",path.file_name().unwrap().to_string_lossy(),path.metadata().map_err(local)?.len());
            }
            let r = request(
                cfg,
                "POST",
                &format!("/api/v1/publish/games/{}/versions?channel={ch}", q(&gid)),
                None,
                Some((path, "application/octet-stream")),
                true,
                a.int("timeout").unwrap_or(3600).max(1) as u64,
            )?;
            let mut text = format!(
                "{} version {} ({}): {}, channel {}\n  full:  {}  {} bytes  sha256 {}",
                field(&r, "id"),
                field(&r, "version"),
                field(&r, "version_name"),
                r.get("status").map(pystr).unwrap_or("published".into()),
                r.get("channel").map(pystr).unwrap_or(ch.into()),
                field(&r["full"], "url"),
                field(&r["full"], "size"),
                field(&r["full"], "sha256")
            );
            if truthy(r.get("delta")) {
                let d = &r["delta"];
                text += &format!(
                    "\n  delta: {} -> {}  {} bytes  (verified on the server)",
                    field(d, "from"),
                    field(d, "to"),
                    field(d, "size")
                );
            }
            for w in arr(&r, "warnings") {
                text += &format!("\n  warning: {}", pystr(w));
            }
            Ok((r, text))
        }
        "promote" => {
            let r = post(
                cfg,
                &format!(
                    "/api/v1/publish/games/{}/versions/{}/promote",
                    q(gid),
                    val(a, "version")
                ),
                None,
            )?;
            let t = format!(
                "{gid} version {}: {}",
                val(a, "version"),
                if r["status"] == "pending_approval" {
                    "release requested; it stays on the dev channel until an admin approves it"
                } else {
                    "now a release"
                }
            );
            Ok((r, t))
        }
        "lib publish" => {
            let path = Path::new(val(a, "archive"));
            if !path.is_file() {
                return fail(
                    1,
                    format!(
                        "no such file: {} (make it with `pin lib package`)",
                        path.display()
                    ),
                );
            }
            if !json_output {
                eprintln!("uploading {} ({} bytes); the server checks lib.json, licences and every file's sha256...",path.file_name().unwrap().to_string_lossy(),path.metadata().map_err(local)?.len());
            }
            let r = request(
                cfg,
                "POST",
                "/api/v1/publish/libs",
                None,
                Some((path, "application/octet-stream")),
                true,
                a.int("timeout").unwrap_or(600).max(1) as u64,
            )?;
            let t = format!(
                "{} {}-r{}: {}\n  SDK {}  licence {}  {} bytes  sha256 {}",
                field(&r, "name"),
                field(&r, "version"),
                field(&r, "revision"),
                r.get("status").map(pystr).unwrap_or("published".into()),
                field(&r, "sdk"),
                field(&r, "license"),
                field(&r, "size"),
                field(&r, "sha256")
            );
            Ok((r, t))
        }
        "lib yank" | "lib sdk-cap" | "lib compat" => {
            let ver = version(val(a, "version"))?;
            let base = format!("/api/v1/publish/libs/{}/versions/{ver}", q(name));
            let (path, body) = match cmd {
                "lib yank" => (base + "/yank", json!({"yanked":!a.flag("undo")})),
                "lib sdk-cap" => (base + "/sdk", json!({"max":val(a,"max")})),
                _ => (
                    format!("/api/v1/admin/libs/{}/versions/{ver}/compat", q(name)),
                    json!({"sdk":val(a,"sdk"),"result":val(a,"result"),"log":val(a,"log")}),
                ),
            };
            let r = post(cfg, &path, Some(&body))?;
            let t = match cmd {
                "lib yank" => format!(
                    "{name} {ver}: {}",
                    if truthy(r.get("yanked")) {
                        "yanked"
                    } else {
                        "available again"
                    }
                ),
                "lib sdk-cap" => format!("{name} {ver}: SDK range now {}", field(&r, "sdk")),
                _ => format!("{name} {ver}: SDK {} {}", val(a, "sdk"), val(a, "result")),
            };
            Ok((r, t))
        }
        "lib info" => {
            let r = request(
                cfg,
                "GET",
                &format!("/api/v1/libs/{}", q(name)),
                None,
                None,
                truthy(cfg.get("token")),
                60,
            )?;
            let mut t = format!(
                "{}: {} (licence {}, owner {})",
                field(&r, "name"),
                field(&r, "description"),
                r.get("license").map(pystr).unwrap_or("None".into()),
                r.get("owner").map(pystr).unwrap_or("None".into())
            );
            for v in arr(&r, "versions") {
                let mut compat: Vec<_> = v["compat"]
                    .as_object()
                    .map(|m| m.iter().collect())
                    .unwrap_or_default();
                compat.sort_by(|a, b| a.0.cmp(b.0));
                let tested = compat
                    .iter()
                    .map(|(s, c)| format!("{s} {}", field(c, "result")))
                    .collect::<Vec<_>>()
                    .join(", ");
                t += &format!(
                    "\n  {}-r{}{}  SDK {}  tested: {}",
                    field(v, "version"),
                    field(v, "revision"),
                    if truthy(v.get("yanked")) {
                        " (yanked)"
                    } else {
                        ""
                    },
                    field(v, "sdk"),
                    if tested.is_empty() {
                        "not yet"
                    } else {
                        &tested
                    }
                );
            }
            Ok((r, t))
        }
        "status" => {
            if gid.is_empty() {
                let r = get(cfg, "/api/v1/publish/games")?;
                let mut t = arr(&r, "games")
                    .iter()
                    .map(|g| {
                        format!(
                            "{}\tv{}\t{}{}",
                            field(g, "id"),
                            field(g, "latest_version"),
                            field(g, "title"),
                            if truthy(g.get("hidden")) {
                                "\t(hidden)"
                            } else {
                                ""
                            }
                        )
                    })
                    .collect::<Vec<_>>()
                    .join("\n");
                if t.is_empty() {
                    t = "no games yet".into();
                }
                return Ok((r, t));
            }
            let r = get(cfg, &format!("/api/v1/publish/games/{}", q(gid)))?;
            let mut t = format!(
                "{} ({}) by {}; latest public version: {}\n  store page: {server}/game/{}{}",
                field(&r, "title"),
                field(&r, "id"),
                field(&r["creator"], "name"),
                field(&r, "latest_version"),
                field(&r, "id"),
                if truthy(r.get("hidden")) {
                    "  [hidden]"
                } else {
                    ""
                }
            );
            for v in arr(&r, "versions") {
                t += &format!(
                    "\n  v{} {}: {}, {} bytes, sdk_api {} sdk {}",
                    field(v, "version"),
                    field(v, "version_name"),
                    field(v, "status"),
                    field(v, "size"),
                    field(v, "sdk_api"),
                    if truthy(v.get("sdk_version")) {
                        field(v, "sdk_version")
                    } else {
                        "?".into()
                    }
                );
            }
            for d in arr(&r, "deltas") {
                t += &format!(
                    "\n  delta {}->{}: {} bytes",
                    field(d, "from"),
                    field(d, "to"),
                    field(d, "size")
                );
            }
            Ok((r, t))
        }
        "update-plan" => {
            let r = request(
                cfg,
                "GET",
                &format!("/api/v1/games/{}/update?from={}", q(gid), val(a, "from_v")),
                None,
                None,
                false,
                60,
            )?;
            let t = dumps(&r, Some(2));
            Ok((r, t))
        }
        _ => fail(1, format!("unsupported publisher command {cmd}")),
    }
}

fn parser(command: &str) -> (Parser, Vec<&'static str>) {
    let mut p = Parser::new(&format!(
        "pinpub{}",
        if command.is_empty() {
            "".into()
        } else {
            format!(" {command}")
        }
    ));
    let mut required = vec![];
    let pos = |p: &mut Parser, n: &'static str, opt: bool| {
        p.pos(Pos::new(
            n,
            if opt { Nargs::Opt } else { Nargs::One },
            Ty::Str,
            None,
        ));
    };
    let option = |p: &mut Parser, name: &'static str, dest: &'static str| {
        p.opt(Opt::val(&[name], dest, Ty::Str, None));
    };
    match command {
        "login" => {
            option(&mut p, "--token", "token");
            required.push("token");
        }
        "creator create" => {
            for (n, d) in [
                ("--id", "id"),
                ("--name", "name"),
                ("--bio", "bio"),
                ("--url", "url"),
                ("--link", "link"),
            ] {
                option(&mut p, n, d);
            }
            required.extend(["id", "name"]);
        }
        "game create" | "game update" => {
            for (n, d) in [
                ("--from", "from_"),
                ("--description-file", "description_file"),
                ("--license-note", "license_note"),
                ("--video-url", "video_url"),
            ] {
                option(&mut p, n, d);
            }
            required.push("from_");
        }
        "media upload" => {
            pos(&mut p, "game_id", false);
            p.pos(Pos::new("kind", Nargs::One, Ty::Str, None).choices(&[
                "icon",
                "hero",
                "logo",
                "card",
                "banner",
                "cover",
                "screenshot",
                "video",
            ]));
            pos(&mut p, "file", false);
            option(&mut p, "--caption", "caption");
        }
        "media clear-screenshots" => pos(&mut p, "game_id", false),
        "publish" => {
            pos(&mut p, "package", false);
            option(&mut p, "--id", "id");
            p.opt(Opt::val(&["--timeout"], "timeout", Ty::Int, Some("3600")));
            p.opt(
                Opt::val(&["--channel"], "channel", Ty::Str, Some("dev"))
                    .choices(&["dev", "release", "stable"]),
            );
        }
        "promote" => {
            pos(&mut p, "game_id", false);
            p.pos(Pos::new("version", Nargs::One, Ty::Int, None));
        }
        "lib publish" => {
            pos(&mut p, "archive", false);
            p.opt(Opt::val(&["--timeout"], "timeout", Ty::Int, Some("600")));
        }
        "lib yank" | "lib sdk-cap" | "lib compat" => {
            pos(&mut p, "name", false);
            pos(&mut p, "version", false);
            match command {
                "lib yank" => {
                    p.opt(Opt::flag(&["--undo"], "undo"));
                }
                "lib sdk-cap" => pos(&mut p, "max", false),
                _ => {
                    option(&mut p, "--sdk", "sdk");
                    p.opt(
                        Opt::val(&["--result"], "result", Ty::Str, None).choices(&["ok", "failed"]),
                    );
                    option(&mut p, "--log", "log");
                    required.extend(["sdk", "result"]);
                }
            }
        }
        "lib info" => pos(&mut p, "name", false),
        "status" => pos(&mut p, "game_id", true),
        "update-plan" => {
            pos(&mut p, "game_id", false);
            p.opt(Opt::val(&["--from"], "from_v", Ty::Int, None));
            required.push("from_v");
        }
        _ => {}
    }
    let help: Value = serde_json::from_str(include_str!("pub_help.json")).unwrap();
    p.reference_help = help[command].as_str().map(str::to_string);
    (p, required)
}
fn usage_error(parser: &Parser, msg: &str) -> i32 {
    eprint!("{}{}: error: {msg}\n", parser.usage(), parser.prog);
    2
}
pub fn main(argv: &[String]) -> i32 {
    let (mut rest, mut server, mut json_output, mut links) = (vec![], None, false, vec![]);
    let mut i = 0;
    while i < argv.len() {
        let s = &argv[i];
        if s == "--json" {
            json_output = true;
        } else if s == "--server" {
            i += 1;
            if i >= argv.len() {
                return usage_error(&parser("").0, "argument --server: expected one argument");
            }
            server = Some(server_url(&argv[i]));
        } else if let Some(v) = s.strip_prefix("--server=") {
            server = Some(server_url(v));
        } else {
            if s == "--link" {
                if let Some(link) = argv.get(i + 1) {
                    links.push(link.clone());
                }
            }
            rest.push(s.clone());
        }
        i += 1;
    }
    let mut command = rest.first().cloned().unwrap_or_default();
    let root = parser("").0;
    if command == "--help" || command == "-h" {
        print!("{}", root.help_text());
        return 0;
    }
    if command.is_empty() {
        return usage_error(&root, "the following arguments are required: cmd");
    }
    let groups = ["creator", "game", "media", "lib"];
    let start = if groups.contains(&command.as_str()) {
        if rest.get(1).is_some_and(|s| s == "-h" || s == "--help") {
            print!("{}", parser(&command).0.help_text());
            return 0;
        }
        if rest.len() < 2 {
            return usage_error(
                &parser(&command).0,
                "the following arguments are required: sub",
            );
        }
        command += &format!(" {}", rest[1]);
        2
    } else {
        1
    };
    let help: Value = serde_json::from_str(include_str!("pub_help.json")).unwrap();
    if help.get(&command).is_none() {
        return usage_error(
            &root,
            &format!(
                "argument cmd: invalid choice: {}",
                crate::pyjson::str_repr(&command)
            ),
        );
    }
    let (p, required) = parser(&command);
    let a = match p.parse(&rest[start..], false) {
        Ok(Outcome::Args(mut a)) => {
            if !links.is_empty() {
                a.vals.insert("link".into(), links);
            }
            a
        }
        Ok(Outcome::Help) => {
            print!("{}", p.help_text());
            return 0;
        }
        Err(crate::argp::Error(e)) => return usage_error(&p, &e),
    };
    let missing: Vec<_> = required
        .into_iter()
        .filter(|s| a.get(s).is_none())
        .map(|s| match s {
            "from_" | "from_v" => "--from".into(),
            _ => format!("--{s}"),
        })
        .collect();
    if !missing.is_empty() {
        return usage_error(
            &p,
            &format!(
                "the following arguments are required: {}",
                missing.join(", ")
            ),
        );
    }
    let mut cfg = load_config();
    if let Some(server) = server {
        cfg["server"] = json!(server);
        if std::env::var("PINPUB_TOKEN")
            .ok()
            .filter(|s| !s.is_empty())
            .is_none()
        {
            cfg["token"] = cfg["tokens"][&server].clone();
        }
    }
    if [
        "login",
        "creator create",
        "game create",
        "game update",
        "media upload",
        "media clear-screenshots",
        "publish",
        "promote",
        "lib publish",
        "lib yank",
        "lib sdk-cap",
        "lib compat",
    ]
    .contains(&command.as_str())
    {
        let channel = if command == "publish" {
            format!(
                ", channel: {}",
                if ["release", "stable"].contains(&val(&a, "channel")) {
                    "RELEASE"
                } else {
                    "dev"
                }
            )
        } else {
            "".into()
        };
        eprintln!("pinpub: store: {}{channel}", field(&cfg, "server"));
    }
    match perform(&mut cfg, &command, &a, json_output) {
        Ok((data, text)) => {
            println!(
                "{}",
                if json_output {
                    dumps(&json!({"ok":true,"result":data}), None)
                } else {
                    text
                }
            );
            0
        }
        Err(e) => {
            if json_output {
                let mut out = json!({"ok":false,"exit_code":e.code,"error":e.message});
                if let Some(body) = e.body.filter(|b| truthy(Some(b))) {
                    out["response"] = body;
                }
                println!("{}", dumps(&out, None));
            } else {
                eprintln!("pinpub: error: {}", e.message);
                if let Some(code) = e
                    .body
                    .as_ref()
                    .and_then(|b| b.get("code"))
                    .filter(|c| truthy(Some(c)))
                {
                    eprintln!("pinpub: code: {}", pystr(code));
                }
            }
            e.code
        }
    }
}
