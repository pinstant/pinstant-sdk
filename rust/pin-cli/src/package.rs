// SPDX-License-Identifier: MIT
//! Staged package validation, hashing and deterministic ustar/zstd archives.
use regex::Regex;
use serde_json::{json, Value};
use std::{
    collections::HashSet,
    fs,
    io::{self, BufReader, Write},
    path::{Path, PathBuf},
};
// The hero was a 1920x620 band before OS 7.2 made it the full-screen background;
// that size is still accepted, with a note (docs/packaging.md#art). Same text as pinpkg.py.
const HERO_LEGACY: (u32, u32) = (1920, 620);
const HERO_LEGACY_NOTE: &str = "pinpkg: note: media.hero is 1920x620, the old hero size: still accepted, but make it 1920x1080 (16:9), as it is now the full-screen background (docs/packaging.md#art)";
static NOTED: std::sync::Mutex<Option<HashSet<PathBuf>>> = std::sync::Mutex::new(None);
const ART: [&str; 5] = ["icon", "hero", "logo", "card", "cover"];
const PERMS: [&str; 7] = [
    "storage.all",
    "apps.manage",
    "net",
    "saves.all",
    "system",
    "input.inject",
    "multiplayer",
];
fn expr(s: &str) -> Regex {
    Regex::new(s).unwrap()
}
fn size(key: &str) -> (u32, u32) {
    match key {
        "icon" => (512, 512),
        "hero" => (1920, 1080),
        "card" => (1280, 720),
        "cover" => (600, 900),
        _ => (1280, 400),
    }
}
pub fn safe_rel(p: &str) -> bool {
    !p.is_empty()
        && !p.contains(['\\', ':'])
        && !p.starts_with('/')
        && p.split('/').all(|p| !p.is_empty() && p != "." && p != "..")
}
fn repr(v: &Value) -> String {
    crate::pyjson::pyrepr(v)
}
fn string(v: &Value) -> &str {
    v.as_str().unwrap_or("")
}
fn array(v: &Value) -> &[Value] {
    v.as_array().map(Vec::as_slice).unwrap_or(&[])
}
fn need<'a>(m: &'a Value, key: &str, typ: &str, errors: &mut Vec<String>) -> Option<&'a Value> {
    let v = match m.get(key) {
        Some(v) => v,
        None => {
            errors.push(format!("manifest: missing \"{key}\""));
            return None;
        }
    };
    let good = match typ {
        "str" => v.is_string(),
        "dict" => v.is_object(),
        "int" => v.is_i64() || v.is_u64() || v.is_boolean(),
        _ => false,
    };
    if !good {
        errors.push(format!("manifest: \"{key}\" must be {typ}"));
        None
    } else {
        Some(v)
    }
}
fn integer(v: &Value) -> Option<i64> {
    v.as_i64().or_else(|| v.as_bool().map(i64::from))
}
fn png_info(path: &Path) -> Result<(u32, u32, bool), String> {
    let input = fs::File::open(path).map_err(|e| e.to_string())?;
    let decoder = png::Decoder::new(BufReader::new(input));
    let mut reader = decoder
        .read_info()
        .map_err(|_| format!("{}: not a PNG file", path.display()))?;
    let info = reader.info();
    let (w, h) = (info.width, info.height);
    if info.bit_depth != png::BitDepth::Eight {
        return Err(format!(
            "{}: must be 8 bits per channel (is {})",
            path.display(),
            info.bit_depth as u8
        ));
    }
    match info.color_type {
        png::ColorType::Grayscale | png::ColorType::Rgb => return Ok((w, h, info.trns.is_some())),
        png::ColorType::Indexed => {
            return Ok((
                w,
                h,
                info.trns
                    .as_ref()
                    .is_some_and(|t| t.iter().any(|b| *b < 255)),
            ))
        }
        _ => {}
    }
    if info.interlaced {
        return Err(format!(
            "{}: interlaced PNGs are not supported; save it non-interlaced",
            path.display()
        ));
    }
    let bpp = if info.color_type == png::ColorType::GrayscaleAlpha {
        2
    } else {
        4
    };
    let n = reader.output_buffer_size().ok_or("PNG image too large")?;
    if n > 64 * 1024 * 1024 {
        return Err("PNG image too large".into());
    }
    let mut raw = vec![0u8; n];
    let frame = reader.next_frame(&mut raw).map_err(|e| e.to_string())?;
    Ok((
        w,
        h,
        raw[..frame.buffer_size()]
            .chunks(bpp)
            .any(|px| px[bpp - 1] < 255),
    ))
}
fn art_errors(path: &Path, key: &str) -> Vec<String> {
    let (w, h, transparent) = match png_info(path) {
        Ok(v) => v,
        Err(e) => return vec![format!("media.{key}: {e}")],
    };
    let mut out = vec![];
    if key != "logo" {
        let want = size(key);
        if key == "hero" && (w, h) == HERO_LEGACY {
            let full = fs::canonicalize(path).unwrap_or_else(|_| path.to_path_buf());
            let mut noted = NOTED.lock().unwrap();
            if noted.get_or_insert_with(HashSet::new).insert(full) {
                eprintln!("{HERO_LEGACY_NOTE}");
            }
        } else if (w, h) != want {
            out.push(format!(
                "media.{key}: is {w}x{h}, must be exactly {}x{} (PLATFORM_PLAN.md 4a)",
                want.0, want.1
            ));
        }
        if transparent {
            out.push(format!(
                "media.{key}: must be opaque (no transparent pixels)"
            ));
        }
    } else {
        if w > 1280 || h > 400 || w < 16 || h < 16 {
            out.push(format!("media.logo: is {w}x{h}, must fit in 1280x400"));
        }
        if !transparent {
            out.push("media.logo: must have a transparent background (RGBA PNG); it is drawn over the hero".into());
        }
    }
    out
}
fn tags(v: &Value) -> Vec<String> {
    if !v.is_array() || array(v).iter().any(|v| !v.is_string()) {
        return vec!["manifest: \"tags\" must be a list of strings".into()];
    }
    let mut e = vec![];
    let values = array(v);
    if values.len() > 10 {
        e.push("manifest: at most 10 \"tags\"".into());
    }
    let bad: Vec<_> = values
        .iter()
        .filter(|t| !expr(r"^[a-z0-9-]{1,32}$").is_match(string(t)))
        .cloned()
        .collect();
    if !bad.is_empty() {
        e.push(format!(
            "manifest: tags {} must be lowercase [a-z0-9-], <= 32 chars",
            repr(&json!(bad))
        ));
    }
    let derived: Vec<_> = values
        .iter()
        .filter(|t| ["emulated", "native"].contains(&string(t)))
        .cloned()
        .collect();
    if !derived.is_empty() {
        e.push(format!(
            "manifest: tags {} are derived automatically (PLATFORM_PLAN.md 6e); remove them",
            repr(&json!(derived))
        ));
    }
    if values.iter().map(string).collect::<HashSet<_>>().len() != values.len() {
        e.push("manifest: a tag is listed twice".into());
    }
    e
}
fn system(w: &str, m: &Value, format: &str, root: Option<&Path>) -> Vec<String> {
    if !m.is_object() {
        return vec![format!("{w}: a \"kind\": \"system\" format needs \"system\": {{\"name\", \"maker\", \"year\", \"generation\", \"description\", \"media\": {{\"icon\",\"hero\",\"logo\",\"card\"}}}}")];
    }
    let mut e = vec![];
    for k in ["name", "maker", "description"] {
        if !m[k].is_string() || string(&m[k]).is_empty() {
            e.push(format!("{w}.system.{k} must be a non-empty string"));
        }
    }
    if string(&m["name"]).chars().count() > 63 {
        e.push(format!("{w}.system.name is longer than 63 characters"));
    }
    if string(&m["description"]).len() > 2000 {
        e.push(format!("{w}.system.description is longer than 2000 bytes"));
    }
    for (k, lo, hi) in [("year", 1950, 2100), ("generation", 1, 20)] {
        if let Some(v) = m.get(k).filter(|v| !v.is_null()) {
            if v.as_i64().is_none_or(|v| v < lo || v > hi) {
                e.push(format!("{w}.system.{k} must be an integer {lo}..{hi}"));
            }
        }
    }
    if m.get("year").is_none() {
        e.push(format!("{w}.system.year is required (first release year)"));
    }
    let mut unknown: Vec<_> = m
        .as_object()
        .unwrap()
        .keys()
        .filter(|s| {
            ![
                "name",
                "maker",
                "year",
                "generation",
                "description",
                "media",
            ]
            .contains(&s.as_str())
        })
        .cloned()
        .collect();
    unknown.sort();
    if !unknown.is_empty() {
        e.push(format!(
            "{w}.system: unknown keys {}",
            repr(&json!(unknown))
        ));
    }
    let media = &m["media"];
    if !media.is_object() {
        e.push(format!("{w}.system.media must be {{\"icon\",\"hero\",\"logo\",\"card\"}} (e.g. \"media/systems/{format}/icon.png\"; `pin art` makes placeholders)"));
        return e;
    }
    for k in &ART[..4] {
        let rel = media[*k].as_str();
        if rel.is_none_or(|s| !s.starts_with("media/")) {
            e.push(format!("{w}.system.media.{k} must be a path under media/, e.g. \"media/systems/{format}/{k}.png\""));
            continue;
        }
        if let Some(root) = root {
            let rel = rel.unwrap();
            if !safe_rel(rel) {
                e.push(format!("{w}.system.media.{k}: path escapes package"));
                continue;
            }
            let p = root.join(rel);
            if !p.is_file() {
                e.push(format!("{w}.system.media.{k} file \"{rel}\" not found"));
            } else {
                e.extend(
                    art_errors(&p, k)
                        .into_iter()
                        .map(|e| format!("{w}.system.media.{k}: {e}")),
                );
            }
        }
    }
    let mut unknown: Vec<_> = media
        .as_object()
        .unwrap()
        .keys()
        .filter(|s| !ART[..4].contains(&s.as_str()))
        .cloned()
        .collect();
    unknown.sort();
    for k in unknown {
        e.push(format!("{w}.system.media: unknown key \"{k}\""));
    }
    e
}
fn provides(v: &Value, root: Option<&Path>) -> Vec<String> {
    if !v.is_array() || array(v).is_empty() {
        return vec!["manifest: an engine needs \"provides\": [{\"format\": \"nes\", \"name\": \"NES\", \"extensions\": [\".nes\"], \"format_api\": 1}]".into()];
    }
    let mut errors = vec![];
    let mut seen = HashSet::new();
    for (i, e) in array(v).iter().enumerate() {
        let w = format!("manifest: provides[{i}]");
        if !e.is_object() {
            errors.push(format!("{w} must be an object"));
            continue;
        }
        let format = string(&e["format"]);
        if !expr(r"^[a-z0-9-]{1,32}$").is_match(format) {
            errors.push(format!(
                "{w}.format must match [a-z0-9-]{{1,32}} (e.g. \"nes\", \"doom-wad\")"
            ));
        } else if !seen.insert(format) {
            errors.push(format!("{w}: format \"{format}\" listed twice"));
        }
        if !e["name"].is_string() || !(1..=31).contains(&string(&e["name"]).chars().count()) {
            errors.push(format!(
                "{w}.name must be 1..31 characters (shown to players, e.g. \"NES\")"
            ));
        }
        if e.get("extensions").is_some_and(|v| {
            !v.is_array()
                || array(v)
                    .iter()
                    .any(|s| !s.is_string() || !expr(r"^\.[a-z0-9]{1,15}$").is_match(string(s)))
        }) {
            errors.push(format!(
                "{w}.extensions must be a list like [\".nes\"] (lowercase, with the dot)"
            ));
        }
        let kind = e.get("kind").map(string).unwrap_or("runtime");
        if !["runtime", "system"].contains(&kind) {
            errors.push(format!("{w}.kind must be \"system\" (emulated hardware) or \"runtime\" (game data for an engine)"));
        } else if kind == "system" {
            errors.extend(system(&w, &e["system"], format, root));
        } else if e.get("system").is_some() {
            errors.push(format!("{w}.system is only for \"kind\": \"system\""));
        }
        if e.get("format_api")
            .is_some_and(|v| v.as_i64().is_none_or(|n| n < 1))
        {
            errors.push(format!("{w}.format_api must be an integer >= 1"));
        }
        let mut unknown: Vec<_> = e
            .as_object()
            .unwrap()
            .keys()
            .filter(|k| {
                ![
                    "format",
                    "name",
                    "extensions",
                    "format_api",
                    "kind",
                    "system",
                ]
                .contains(&k.as_str())
            })
            .cloned()
            .collect();
        unknown.sort();
        if !unknown.is_empty() {
            errors.push(format!("{w}: unknown keys {}", repr(&json!(unknown))));
        }
    }
    errors
}
/// Optional "license_terms": who made the content and on what terms (docs/shader-savers.md).
/// A non-commercial licence (an SPDX id with -NC) locks the package to "price": "free-only".
fn license_terms(m: &Value) -> Vec<String> {
    let mut e = Vec::new();
    let lic = m.get("license").and_then(Value::as_str);
    let nc = lic.is_some_and(|s| s.to_uppercase().contains("-NC"));
    let lt = match m.get("license_terms") {
        None | Some(Value::Null) => {
            let priced = m.get("price").is_some_and(|p| {
                !(p.is_null() || p.as_f64() == Some(0.0) || p == &Value::Bool(false))
            });
            if nc && priced {
                e.push(format!("manifest: \"license\" {} is non-commercial: this package cannot carry a price", lic.unwrap()));
            }
            return e;
        }
        Some(v) if !v.is_object() => {
            return vec!["manifest: \"license_terms\" must be an object".into()]
        }
        Some(v) => v,
    };
    for k in ["attribution", "author"] {
        if !lt.get(k).and_then(Value::as_str).is_some_and(|s| !s.is_empty()) {
            e.push(format!("manifest: \"license_terms.{k}\" must be a non-empty string"));
        }
    }
    for k in ["non_commercial", "share_alike"] {
        if !lt.get(k).is_some_and(Value::is_boolean) {
            e.push(format!("manifest: \"license_terms.{k}\" must be true or false"));
        }
    }
    let price = lt.get("price");
    if !price.is_none_or(|p| p == "free-only" || p == "any") {
        e.push("manifest: \"license_terms.price\" must be \"free-only\" or \"any\"".into());
    }
    let is_true = |k: &str| lt.get(k) == Some(&Value::Bool(true));
    if nc && !is_true("non_commercial") {
        e.push(format!("manifest: \"license\" {} is non-commercial: \"license_terms.non_commercial\" must be true", lic.unwrap()));
    }
    if (nc || is_true("non_commercial")) && price.is_none_or(|p| p != "free-only") {
        e.push("manifest: a non-commercial package must have \"license_terms.price\": \"free-only\"".into());
    }
    if lic.is_some_and(|s| s.to_uppercase().contains("-SA")) && !is_true("share_alike") {
        e.push(format!("manifest: \"license\" {} is share-alike: \"license_terms.share_alike\" must be true", lic.unwrap()));
    }
    if let Some(p) = m.get("price") {
        let free = nc || price.is_none_or(|p| p == "free-only");
        // Python: m['price'] not in (0, None); 0 == 0.0 == False there
        let zero = p.is_null() || p.as_f64() == Some(0.0) || p == &Value::Bool(false);
        if free && !zero {
            e.push("manifest: this package is free-only and cannot carry a price".into());
        }
    }
    e
}
fn engine_game(m: &Value, root: Option<&Path>) -> Vec<String> {
    let mut e = vec![];
    let req = &m["requires"];
    if !req.is_object()
        || !req["format"].is_string()
        || !expr(r"^[a-z0-9-]{1,32}$").is_match(string(&req["format"]))
    {
        e.push(
            "manifest: \"requires\" must be {\"format\": \"<format id>\"} ([a-z0-9-]{1,32})".into(),
        );
    } else {
        let mut unknown: Vec<_> = req
            .as_object()
            .unwrap()
            .keys()
            .filter(|k| !["format", "format_api"].contains(&k.as_str()))
            .cloned()
            .collect();
        unknown.sort();
        if !unknown.is_empty() {
            e.push(format!(
                "manifest: \"requires\": unknown keys {}",
                repr(&json!(unknown))
            ));
        } else if req
            .get("format_api")
            .is_some_and(|v| integer(v).is_none_or(|n| n < 1))
        {
            e.push("manifest: \"requires.format_api\" must be an integer >= 1".into());
        }
    }
    let content = &m["content"];
    if !content.is_array()
        || array(content).is_empty()
        || array(content).iter().any(|v| !v.is_string())
    {
        e.push("manifest: an engine-run game needs \"content\": [\"main file\", ...] (main file first)".into());
        return e;
    }
    for c in array(content).iter().map(string) {
        if !safe_rel(c) {
            e.push(format!(
                "manifest: content path \"{c}\" must be relative, \"/\"-separated, without . or .."
            ));
        } else if c == "manifest.json" || c.starts_with("media/") {
            e.push(format!(
                "manifest: content path \"{c}\" cannot be the manifest or art"
            ));
        } else if root.is_some_and(|r| !r.join(c).is_file()) {
            e.push(format!(
                "manifest: content file \"{c}\" not found in the package folder"
            ));
        }
    }
    if array(content)
        .iter()
        .map(|c| string(c).to_lowercase())
        .collect::<HashSet<_>>()
        .len()
        != array(content).len()
    {
        e.push("manifest: \"content\" lists a file twice".into());
    }
    e
}
pub fn validate(m: &Value, root: Option<&Path>) -> Vec<String> {
    let mut e = vec![];
    if let Some(id) = need(m, "id", "str", &mut e) {
        if string(id).len() > 64
            || !expr(r"^[a-z0-9]([a-z0-9-]*[a-z0-9])?(\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)+$")
                .is_match(string(id))
        {
            e.push("manifest: \"id\" must be reverse-DNS, [a-z0-9.-], <= 64 chars, e.g. \"com.example.mygame\"".into());
        }
    }
    if let Some(title) = need(m, "title", "str", &mut e) {
        if !(1..=63).contains(&string(title).chars().count()) {
            e.push("manifest: \"title\" must be 1..63 characters".into());
        }
    }
    if let Some(v) = need(m, "version", "int", &mut e) {
        if v.is_boolean() || integer(v).is_none_or(|n| n < 1) {
            e.push(
                "manifest: \"version\" must be an integer >= 1 (build number, strictly increasing)"
                    .into(),
            );
        }
    }
    need(m, "version_name", "str", &mut e);
    let typ = m.get("type").map(string).unwrap_or("game");
    // an engine-run game, or a data-only screensaver run by an engine (docs/shader-savers.md)
    let engine = (typ == "game" || typ == "app") && m.get("requires").is_some_and(|v| !v.is_null());
    let api = if !(typ == "os" || ((typ == "game" || typ == "app") && m.get("requires").is_some())) {
        need(m, "sdk_api", "int", &mut e)
    } else {
        None
    };
    if api.and_then(integer).is_some_and(|n| n < 1) {
        e.push("manifest: \"sdk_api\" must be >= 1".into());
    }
    if typ == "app"
        && m.get("requires").is_some_and(|v| !v.is_null())
        && !["screen savers", "screensaver"].contains(
            &m.get("category")
                .map(crate::pyjson::pystr)
                .unwrap_or_default()
                .to_lowercase()
                .as_str(),
        )
    {
        e.push("manifest: only a screensaver app (\"category\": \"Screen savers\") may be run by an engine (\"requires\")".into());
    }
    let entry = if engine {
        if m.get("entry").is_some() {
            e.push("manifest: an engine-run game (\"requires\") has no \"entry\"".into());
        }
        e.extend(engine_game(m, root));
        None
    } else if typ == "os" {
        if m.get("entry").is_some() {
            e.push("manifest: an \"os\" package has no \"entry\"".into());
        }
        if !m["abi"].is_object() {
            e.push("manifest: an \"os\" package needs \"abi\": {\"major\", \"minor\"} = the ABI the kernel provides".into());
        }
        if let Some(root) = root {
            for f in ["kernel8.img", "os.json"] {
                if !root.join(f).is_file() {
                    e.push(format!(
                        "manifest: an \"os\" package needs {f} at the package root"
                    ));
                }
            }
            if let Ok(data) = fs::read(root.join("os.json")) {
                if serde_json::from_slice::<Value>(&data).is_ok_and(|v| !v.is_object()) {
                    e.push("manifest: os.json must be a JSON object".into());
                }
            }
        }
        None
    } else {
        let entry = need(m, "entry", "str", &mut e);
        if m.get("content").is_some() {
            e.push(
                "manifest: \"content\" is only for engine-run games (with \"requires.format\")"
                    .into(),
            );
        }
        entry.and_then(Value::as_str)
    };
    if typ == "engine" {
        e.extend(provides(&m["provides"], root));
    } else if m.get("provides").is_some() {
        e.push("manifest: \"provides\" is only for \"type\": \"engine\"".into());
    }
    if let Some(c) = need(m, "creator", "dict", &mut e) {
        for k in ["id", "name"] {
            if !c[k].is_string() || string(&c[k]).is_empty() {
                e.push(format!(
                    "manifest: \"creator.{k}\" must be a non-empty string"
                ));
            }
        }
    }
    let cat = need(m, "category", "str", &mut e).map(string).unwrap_or("");
    let saver = ["screen savers", "screensaver"].contains(&cat.to_lowercase().as_str());
    let suspend = m.get("suspend").map(string).unwrap_or("none");
    if typ == "app"
        && !cat.is_empty()
        && ![
            "media",
            "internet",
            "tools",
            "utilities",
            "streaming",
            "screen savers",
            "screensaver",
        ]
        .contains(&cat.to_lowercase().as_str())
    {
        e.push("manifest: the app \"category\" must be one of Media, Internet, Tools, Utilities, Streaming, Screen savers".into());
    }
    if typ == "app" && saver && suspend != "none" {
        e.push(
            "manifest: a screensaver is never suspended: leave \"suspend\" out (or \"none\")"
                .into(),
        );
    }
    if let Some(pres) = m.get("presentation").filter(|v| !v.is_null()) {
        if typ != "app" {
            e.push("manifest: \"presentation\" is only for \"type\": \"app\"".into());
        } else if !["full", "modal", "micro"].contains(&string(pres)) {
            e.push("manifest: \"presentation\" must be one of full, modal, micro".into());
        } else if pres != "full" && saver {
            e.push(
                "manifest: a screensaver always runs full screen: leave \"presentation\" out"
                    .into(),
            );
        } else if pres != "full" && suspend != "none" {
            e.push("manifest: modal apps and microapps are never suspended: leave \"suspend\" out (or \"none\")".into());
        }
    }
    if let Some(bg) = m.get("background").filter(|v| !v.is_null()) {
        if !bg.is_boolean() {
            e.push("manifest: \"background\" must be true or false".into());
        } else if bg == true && m["presentation"] != "micro" {
            e.push("manifest: \"background\": true is only for microapps (\"presentation\": \"micro\")".into());
        }
    }
    if typ != "app" || m.get("age_rating").is_some() {
        if let Some(ar) = need(m, "age_rating", "dict", &mut e) {
            if !ar["system"].is_string() {
                e.push("manifest: \"age_rating.system\" must be a string (\"PEGI\")".into());
            }
            if let Some(n) = integer(&ar["value"]) {
                if ar["system"] == "PEGI" && ![3, 7, 12, 16, 18].contains(&n) {
                    e.push(
                        "manifest: PEGI \"age_rating.value\" must be one of 3, 7, 12, 16, 18"
                            .into(),
                    );
                }
            } else {
                e.push("manifest: \"age_rating.value\" must be an integer".into());
            }
        }
    }
    if need(m, "description", "str", &mut e).is_some_and(|d| string(d).len() > 4000) {
        e.push("manifest: \"description\" is longer than 4000 bytes".into());
    }
    if m.get("links").is_some_and(|links| {
        !links.is_array()
            || array(links)
                .iter()
                .any(|l| !l.is_object() || !l["type"].is_string() || !l["url"].is_string())
    }) {
        e.push("manifest: \"links\" must be a list of {\"type\",\"url\"}".into());
    }
    if let Some(t) = m.get("tags") {
        e.extend(tags(t));
    }
    if let Some(ab) = m.get("abi") {
        if !ab.is_object()
            || ab.as_object().unwrap().len() != 2
            || ab["major"].as_i64().is_none_or(|n| n < 1)
            || ab["minor"].as_i64().is_none_or(|n| n < 0)
        {
            e.push("manifest: \"abi\" must be {\"major\": N >= 1, \"minor\": N >= 0} (pin fills it in)".into());
        } else if api
            .and_then(integer)
            .is_some_and(|n| Some(n) != ab["major"].as_i64())
        {
            e.push("manifest: \"abi.major\" must equal \"sdk_api\"".into());
        }
        if (typ == "game" || typ == "app") && m.get("requires").is_some() {
            e.push("manifest: an engine-run game has no \"abi\" (its engine does)".into());
        }
    }
    if m.get("license").is_some_and(|v| !v.is_string()) {
        e.push("manifest: \"license\" must be an SPDX id string, e.g. \"MIT\", \"GPL-2.0-only\", \"Proprietary\"".into());
    }
    e.extend(license_terms(m));
    if !["game", "shell", "engine", "os", "app"].contains(&typ) {
        e.push("manifest: \"type\" must be \"game\" (default), \"engine\", \"shell\", \"app\" or \"os\"".into());
    }
    if m.get("channel")
        .is_some_and(|v| !["stable", "dev"].contains(&string(v)))
    {
        e.push("manifest: \"channel\" must be \"stable\" (default) or \"dev\"".into());
    }
    if let Some(perms) = m.get("permissions") {
        if !perms.is_array() || array(perms).iter().any(|p| !p.is_string()) {
            e.push("manifest: \"permissions\" must be a list of strings".into());
        } else {
            let bad: Vec<_> = array(perms)
                .iter()
                .filter(|p| !PERMS.contains(&string(p)))
                .cloned()
                .collect();
            if !bad.is_empty() {
                e.push(format!(
                    "manifest: unknown permissions {} (known: {})",
                    repr(&json!(bad)),
                    PERMS.join(", ")
                ));
            }
            if !array(perms).is_empty() && typ == "os" {
                e.push("manifest: an os package has no \"permissions\"".into());
            }
            if typ == "game" && array(perms).iter().any(|p| p != "multiplayer") {
                e.push("manifest: games may only request \"multiplayer\" (docs/matchmaking.md)".into());
            }
            if typ == "engine" && array(perms).iter().any(|p| p != "net") {
                e.push(
                    "manifest: engines may only request \"net\" (anything else is for shells)"
                        .into(),
                );
            }
            if typ == "app"
                && array(perms)
                    .iter()
                    .any(|p| !["net", "input.inject", "multiplayer"].contains(&string(p)))
            {
                e.push("manifest: apps may only request \"net\", \"input.inject\" and \"multiplayer\" (anything else is for shells)".into());
            }
        }
    }
    if let Some(media) = need(m, "media", "dict", &mut e) {
        for k in media.as_object().unwrap().keys() {
            if k == "banner" {
                if media.get("card").is_some_and(|v| v != &media["banner"]) {
                    e.push(
                        "manifest: media.banner is an alias of media.card; give only one".into(),
                    );
                }
            } else if !ART.contains(&k.as_str()) {
                e.push(format!("manifest: unknown media key \"{k}\" (use icon, hero, logo, card, cover; screenshots/video go to the marketplace only)"));
            }
        }
        for k in ART {
            let rel = if k == "card" && media.get("banner").is_some() && media.get("card").is_none()
            {
                media.get("banner")
            } else {
                media.get(k)
            };
            if rel.is_none_or(Value::is_null) {
                if k != "cover" {
                    let (w, h) = size(k);
                    e.push(format!("manifest: \"media.{k}\" missing (PNG {w}x{h}{}; `pin art` makes placeholders)",if k=="logo"{", transparent"}else{""}));
                }
                continue;
            }
            let rel = rel.unwrap();
            if !rel.is_string() || !string(rel).starts_with("media/") {
                e.push(format!(
                    "manifest: media.{k} must be a path under media/, e.g. \"media/{k}.png\""
                ));
                continue;
            }
            if let Some(root) = root {
                let rel = string(rel);
                if !safe_rel(rel) {
                    e.push(format!(
                        "manifest: media.{k} path escapes the package folder"
                    ));
                    continue;
                }
                let path = root.join(rel);
                if !path.is_file() {
                    e.push(format!("manifest: media.{k} file \"{rel}\" not found"));
                } else {
                    e.extend(
                        art_errors(&path, k)
                            .into_iter()
                            .map(|e| format!("manifest: {e}")),
                    );
                }
            }
        }
    }
    if let (Some(entry), Some(root)) = (entry, root) {
        if !safe_rel(entry) {
            e.push(format!(
                "manifest: entry \"{entry}\" must be a relative path within the package"
            ));
        } else if !root.join(entry).is_file() {
            e.push(format!(
                "manifest: entry \"{entry}\" not found in the package folder"
            ));
        }
    }
    e
}
fn list_files(root: &Path) -> Result<Vec<String>, String> {
    fn scan(root: &Path, path: &Path, out: &mut Vec<String>) -> Result<(), String> {
        for entry in fs::read_dir(path).map_err(|e| e.to_string())? {
            let entry = entry.map_err(|e| e.to_string())?;
            let ty = entry.file_type().map_err(|e| e.to_string())?;
            if ty.is_symlink() {
                return Err(format!(
                    "symlink refused in package: {}",
                    entry.path().display()
                ));
            }
            if ty.is_dir() {
                scan(root, &entry.path(), out)?;
            } else {
                let rel = entry
                    .path()
                    .strip_prefix(root)
                    .unwrap()
                    .to_string_lossy()
                    .replace('\\', "/");
                if rel != "manifest.json" && !rel.ends_with(".pin-tmp") {
                    out.push(rel);
                }
            }
        }
        Ok(())
    }
    let mut out = vec![];
    scan(root, root, &mut out)?;
    out.sort();
    Ok(out)
}
pub fn build(root: &Path, out: Option<&Path>, quiet: bool) -> Result<(PathBuf, Value), String> {
    let manifest = root.join("manifest.json");
    if !manifest.is_file() {
        return Err(format!("{}: no manifest.json", root.display()));
    }
    let mut m: Value = serde_json::from_slice(&fs::read(&manifest).map_err(|e| e.to_string())?)
        .map_err(|e| e.to_string())?;
    let errors = validate(&m, Some(root));
    if !errors.is_empty() {
        return Err(errors.join("\n"));
    }
    let mut files = vec![];
    for rel in list_files(root)? {
        let p = root.join(&rel);
        files.push(json!({"path":rel,"size":p.metadata().map_err(|e|e.to_string())?.len(),"sha256":crate::util::sha256_file(&p.to_string_lossy()).map_err(|e|e.to_string())?}));
    }
    if m["entry"]
        .as_str()
        .is_some_and(|entry| !files.iter().any(|f| f["path"] == entry))
    {
        return Err(format!("entry {} missing", string(&m["entry"])));
    }
    m["files"] = json!(files);
    fs::write(&manifest, crate::pyjson::dumps_unicode(&m, Some(2)) + "\n")
        .map_err(|e| e.to_string())?;
    let out = out
        .map(Path::to_path_buf)
        .unwrap_or_else(|| root.parent().unwrap_or(Path::new(".")).to_path_buf());
    fs::create_dir_all(&out).map_err(|e| e.to_string())?;
    let name = format!(
        "{}-{}.tar.zst",
        string(&m["id"]),
        crate::pyjson::pystr(&m["version"])
    );
    let path = out.join(name);
    let mut raw = tempfile::tempfile().map_err(|e| e.to_string())?;
    {
        let mut tar = tar::Builder::new(&mut raw);
        for rel in std::iter::once("manifest.json").chain(files.iter().map(|f| string(&f["path"])))
        {
            let input = root.join(rel);
            let mut h = tar::Header::new_ustar();
            h.set_path(rel).map_err(|e| e.to_string())?;
            h.set_size(input.metadata().map_err(|e| e.to_string())?.len());
            h.set_mtime(0);
            h.set_mode(0o644);
            h.set_uid(0);
            h.set_gid(0);
            h.set_entry_type(tar::EntryType::Regular);
            h.set_cksum();
            // Python's USTAR encoder uses six octal digits + NUL + space;
            // tar-rs uses seven + NUL. Both are valid; retain byte parity.
            let sum: u32 = h
                .as_bytes()
                .iter()
                .enumerate()
                .map(|(i, b)| {
                    if (148..156).contains(&i) {
                        32
                    } else {
                        *b as u32
                    }
                })
                .sum();
            h.as_mut_bytes()[148..156].copy_from_slice(format!("{sum:06o}\0 ").as_bytes());
            tar.append(&h, fs::File::open(input).map_err(|e| e.to_string())?)
                .map_err(|e| e.to_string())?;
        }
        tar.finish().map_err(|e| e.to_string())?;
    }
    let len = raw.metadata().map_err(|e| e.to_string())?.len();
    raw.set_len(len.div_ceil(10240) * 10240)
        .map_err(|e| e.to_string())?;
    use std::io::{Seek, SeekFrom};
    raw.seek(SeekFrom::Start(0)).map_err(|e| e.to_string())?;
    let mut compressed =
        zstd::stream::write::Encoder::new(fs::File::create(&path).map_err(|e| e.to_string())?, 19)
            .map_err(|e| e.to_string())?;
    compressed
        .include_checksum(true)
        .map_err(|e| e.to_string())?;
    io::copy(&mut raw, &mut compressed).map_err(|e| e.to_string())?;
    compressed.finish().map_err(|e| e.to_string())?;
    if !quiet {
        let total: u64 = files.iter().filter_map(|f| f["size"].as_u64()).sum();
        println!(
            "pinpkg: {}  ({} files, {total} bytes -> {} bytes)",
            path.display(),
            files.len(),
            path.metadata().map_err(|e| e.to_string())?.len()
        );
    }
    Ok((path, m))
}
pub fn archive_entries(path: &Path, entries: &[(String, Vec<u8>)]) -> Result<(), String> {
    let mut raw = Vec::new();
    {
        let mut archive = tar::Builder::new(&mut raw);
        for (name, data) in entries {
            let mut h = tar::Header::new_ustar();
            h.set_path(name).map_err(|e| e.to_string())?;
            h.set_size(data.len() as u64);
            h.set_mtime(0);
            h.set_mode(0o644);
            h.set_uid(0);
            h.set_gid(0);
            h.set_entry_type(tar::EntryType::Regular);
            h.set_cksum();
            let sum: u32 = h
                .as_bytes()
                .iter()
                .enumerate()
                .map(|(i, b)| {
                    if (148..156).contains(&i) {
                        32
                    } else {
                        *b as u32
                    }
                })
                .sum();
            h.as_mut_bytes()[148..156].copy_from_slice(format!("{sum:06o}\0 ").as_bytes());
            archive
                .append(&h, data.as_slice())
                .map_err(|e| e.to_string())?;
        }
        archive.finish().map_err(|e| e.to_string())?;
    }
    raw.resize(raw.len().div_ceil(10240) * 10240, 0);
    let mut z =
        zstd::stream::write::Encoder::new(fs::File::create(path).map_err(|e| e.to_string())?, 19)
            .map_err(|e| e.to_string())?;
    z.include_checksum(true).map_err(|e| e.to_string())?;
    z.write_all(&raw).map_err(|e| e.to_string())?;
    z.finish().map_err(|e| e.to_string())?;
    Ok(())
}
pub fn main(argv: &[String]) -> i32 {
    let mut p = crate::argp::Parser::new("pinpkg");
    p.pos(crate::argp::Pos::new(
        "folder",
        crate::argp::Nargs::One,
        crate::argp::Ty::Str,
        None,
    ));
    p.opt(crate::argp::Opt::val(
        &["-o", "--out"],
        "out",
        crate::argp::Ty::Str,
        None,
    ));
    p.opt(crate::argp::Opt::flag(&["--check"], "check"));
    let a = p.parse_or_exit(argv, false);
    let folder = Path::new(a.get("folder").unwrap());
    if a.flag("check") {
        let m = fs::read(folder.join("manifest.json"))
            .map_err(|e| e.to_string())
            .and_then(|b| serde_json::from_slice::<Value>(&b).map_err(|e| e.to_string()));
        return match m {
            Ok(m) => {
                let errors = validate(&m, Some(folder));
                for e in &errors {
                    eprintln!("{e}");
                }
                if errors.is_empty() {
                    0
                } else {
                    1
                }
            }
            Err(e) => {
                eprintln!("pinpkg: error: {e}");
                1
            }
        };
    }
    match build(folder, a.get("out").map(Path::new), false) {
        Ok(_) => 0,
        Err(e) => {
            eprintln!("pinpkg: error: {e}");
            1
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn package_paths() {
        for path in [
            "../secret",
            "/tmp/file",
            "C:/file",
            "media/../secret",
            "a\\b",
        ] {
            assert!(!safe_rel(path));
        }
        assert!(safe_rel("media/icon.png"));
    }
    #[test]
    fn malformed_types() {
        let errors = validate(&json!({"id":1,"version":false,"media":{}}), None);
        assert!(errors.iter().any(|e| e.contains("\"id\" must be str")));
        assert!(errors.iter().any(|e| e.contains("build number")));
    }
}
