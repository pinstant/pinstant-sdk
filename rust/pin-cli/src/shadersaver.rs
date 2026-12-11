// SPDX-License-Identifier: MIT
//! `pin shader`: Shadertoy-style shader screensaver packages (docs/shader-savers.md).
//! The port of tools/pinshader/pinshader.py; rust/pin-cli/tests/parity_shader.py compares them.
use crate::argp::{Nargs, Opt, Outcome, Parser, Pos, Ty};
use crate::project::{abs, err, R};
use crate::pyjson::{pyrepr, pystr, truthy};
use regex::Regex;
use serde_json::{json, Map, Value};
use std::{
    collections::{BTreeSet, HashMap},
    fs,
    path::{Path, PathBuf},
    process::{Command, Stdio},
};

const FORMAT_ID: &str = "shadertoy";
const FORMAT_API: u32 = 1;
const PSHD_MAGIC: u32 = 0x4448_5350;
const PSHD_VERSION: u32 = 1;
// ---- tables shared with the engine (shader-engine/src/se_format.h) ----
const PASS_TYPES: [&str; 4] = ["image", "buffer", "cubemap", "volume"];
const TARGET_FORMATS: [&str; 2] = ["rgba16f", "rgba32f"];
const FILTERS: [&str; 3] = ["nearest", "linear", "mipmap"];
const WRAPS: [&str; 2] = ["clamp", "repeat"];
const UPSCALE: [&str; 2] = ["linear", "nearest"];
const MOUSE_MODES: [&str; 3] = ["none", "fixed", "orbit"];
const IN_PASS: u8 = 1;
const IN_ASSET: u8 = 2;
const DIM_2D: u8 = 0;
const DIM_CUBE: u8 = 1;
const DIM_3D: u8 = 2;
const ASSETS: [(&str, u8); 11] = [
    ("black", DIM_2D),
    ("noise-rgba-256", DIM_2D),
    ("noise-rgba-64", DIM_2D),
    ("noise-grey-256", DIM_2D),
    ("texture-abstract", DIM_2D),
    ("texture-organic", DIM_2D),
    ("font-atlas", DIM_2D),
    ("noise3d-rgba-32", DIM_3D),
    ("noise3d-grey-32", DIM_3D),
    ("cubemap-sky", DIM_CUBE),
    ("keyboard", DIM_2D),
];
const STOCK_SUBSTITUTES: [(&str, &str); 2] =
    [("f735bee5", "noise-rgba-256"), ("1f7dca9c", "texture-abstract")];
const LICENCES: [(&str, &str); 9] = [
    ("MIT", "MIT"),
    ("CC0-1.0", "CC0 1.0"),
    ("WTFPL", "WTFPL"),
    ("CC-BY-3.0", "CC BY 3.0"),
    ("CC-BY-4.0", "CC BY 4.0"),
    ("CC-BY-SA-3.0", "CC BY-SA 3.0"),
    ("CC-BY-SA-4.0", "CC BY-SA 4.0"),
    ("CC-BY-NC-SA-3.0", "CC BY-NC-SA 3.0"),
    ("CC-BY-NC-SA-4.0", "CC BY-NC-SA 4.0"),
];
const CLASSES: [&str; 6] = ["A", "A-", "B", "C", "X", "own"];
const STATUSES: [&str; 3] = ["confirmed", "needs-author-confirmation", "incomplete"];

const WRAP_HEAD_A: &str = "precision highp float;
precision highp int;
precision highp sampler2D;
precision highp samplerCube;
precision highp sampler3D;
layout(std140, set = 0, binding = 0) uniform PinShaderInputs {
    vec3  iResolution;
    float iTime;
    vec4  iMouse;
    vec4  iDate;
    vec3  iChannelResolution[4];
    float iChannelTime[4];
    float iTimeDelta;
    float iFrameRate;
    int   iFrame;
    float iSampleRate;
    vec4  _pin_extra;
};
layout(push_constant) uniform PinDraw { vec4 _pin_draw; };
";
const WRAP_HEAD_B: &str = "
layout(location = 0) out vec4 _pin_out;
#define _pin_empty
// pow(x, 2.0) with x < 0 is undefined in GLSL, yet shaders written for the web rely on it: browsers'
// drivers turn small whole exponents into multiplications. Do the same on every driver. With a
// literal exponent the compiler folds the test away.
float _pin_pow(float x, float y) { return y == 2.0 ? x * x : y == 3.0 ? x * x * x : y == 4.0 ? (x * x) * (x * x) : pow(x, y); }
vec2 _pin_pow(vec2 x, vec2 y) { return vec2(_pin_pow(x.x, y.x), _pin_pow(x.y, y.y)); }
vec3 _pin_pow(vec3 x, vec3 y) { return vec3(_pin_pow(x.x, y.x), _pin_pow(x.y, y.y), _pin_pow(x.z, y.z)); }
vec4 _pin_pow(vec4 x, vec4 y) { return vec4(_pin_pow(x.x, y.x), _pin_pow(x.y, y.y), _pin_pow(x.z, y.z), _pin_pow(x.w, y.w)); }
#define pow(x, y) _pin_pow(x, y)
";
const MAIN_BUFFER: &str = "
void main() {
    vec4 c = vec4(0.0);
    mainImage(c, gl_FragCoord.xy + _pin_extra.yz);     // .yz: the seed offset (watchdog.seed_frames), else 0
    _pin_out = c;
}
";
const MAIN_IMAGE: &str = "
void main() {
    vec4 c = vec4(0.0);
    mainImage(c, vec2(gl_FragCoord.x, iResolution.y - gl_FragCoord.y));
    _pin_out = vec4(c.rgb, 1.0);
}
";
const MAIN_CUBEMAP: &str = "
void main() {
    vec2 s = gl_FragCoord.xy / iResolution.xy * 2.0 - 1.0;
    int f = int(_pin_draw.x);
    vec3 d = f == 0 ? vec3(1.0, -s.y, -s.x) : f == 1 ? vec3(-1.0, -s.y, s.x) :
             f == 2 ? vec3(s.x, 1.0, s.y)   : f == 3 ? vec3(s.x, -1.0, -s.y) :
             f == 4 ? vec3(s.x, -s.y, 1.0)  : vec3(-s.x, -s.y, -1.0);
    vec4 c = vec4(0.0);
    mainCubemap(c, gl_FragCoord.xy, vec3(0.0), normalize(d));
    _pin_out = c;
}
";
const MAIN_VOLUME: &str = "
void main() {
    vec4 c = vec4(0.0);
    mainVolume(c, vec3(gl_FragCoord.xy, _pin_draw.x + 0.5));
    _pin_out = c;
}
";

fn s<'a>(v: &'a Value, k: &str) -> Option<&'a str> {
    v.get(k).and_then(Value::as_str)
}
fn sd<'a>(v: &'a Value, k: &str, d: &'a str) -> &'a str {
    match v.get(k) {
        None => d,
        Some(x) => x.as_str().unwrap_or("\u{0}"), // not a string: matches nothing
    }
}
/// A Python number (bool counts: True == 1).
fn pynum(v: Option<&Value>) -> Option<f64> {
    match v? {
        Value::Bool(b) => Some(*b as u8 as f64),
        Value::Number(n) => n.as_f64(),
        _ => None,
    }
}
/// isinstance(v, int) in Python (bool is an int there).
fn pyint(v: Option<&Value>) -> Option<i64> {
    match v? {
        Value::Bool(b) => Some(*b as i64),
        Value::Number(n) if n.is_i64() || n.is_u64() => n.as_i64(),
        _ => None,
    }
}
fn obj<'a>(v: &'a Value, k: &str) -> &'a Value {
    static EMPTY: std::sync::OnceLock<Value> = std::sync::OnceLock::new();
    match v.get(k) {
        Some(x) if x.is_object() => x,
        _ => EMPTY.get_or_init(|| json!({})),
    }
}
fn list<'a>(v: &'a Value, k: &str) -> &'a [Value] {
    v.get(k).and_then(Value::as_array).map(Vec::as_slice).unwrap_or(&[])
}
fn licence_name(spdx: &str) -> Option<&'static str> {
    LICENCES.iter().find(|(k, _)| *k == spdx).map(|(_, v)| *v)
}
fn asset(name: &str) -> Option<(u8, u8)> {
    ASSETS.iter().position(|(k, _)| *k == name).map(|i| (i as u8, ASSETS[i].1))
}
fn index_of(table: &[&str], v: &str) -> Option<u8> {
    table.iter().position(|k| *k == v).map(|i| i as u8)
}
fn basename(p: &str) -> &str {
    p.rsplit(['/', '\\']).next().unwrap_or(p)
}

fn find_tool(name: &str) -> R<PathBuf> {
    if let Some(p) = crate::build::find(name) {
        return Ok(p);
    }
    let exe = format!("{name}{}", if cfg!(windows) { ".exe" } else { "" });
    if let Some(sdk) = std::env::var_os("VULKAN_SDK") {
        for d in ["Bin", "bin"] {
            let p = Path::new(&sdk).join(d).join(&exe);
            if p.is_file() {
                return Ok(p);
            }
        }
    }
    Err(format!("{name} not found: install the LunarG Vulkan SDK (or glslang-tools and spirv-tools) and put it on PATH"))
}

fn load(d: &Path) -> R<Value> {
    let p = d.join("shader.json");
    if !p.is_file() {
        return Err(format!("{}: no shader.json (pin shader new makes one)", d.display()));
    }
    serde_json::from_slice(&fs::read(p).map_err(err)?).map_err(|e| format!("shader.json: {e}"))
}

fn pass_order(passes: &[Value]) -> Vec<&Value> {
    let key = |p: &Value| match s(p, "type") {
        Some("buffer") => Some(0),
        Some("cubemap") => Some(1),
        Some("volume") => Some(2),
        Some("image") => Some(3),
        _ => None,
    };
    let mut r: Vec<&Value> = passes.iter().filter(|p| key(p).is_some()).collect();
    r.sort_by(|a, b| (key(a), sd(a, "slot", "")).cmp(&(key(b), sd(b, "slot", ""))));
    r
}

fn valid_date(t: &str) -> bool {
    Regex::new(r"^\d{4}-\d{2}-\d{2}$").unwrap().is_match(t)
        && chrono::NaiveDate::parse_from_str(t, "%Y-%m-%d").is_ok()
}

/// Returns (errors, warnings).
fn validate(sh: &Value, d: &Path, release: bool) -> (Vec<String>, Vec<String>) {
    let (mut e, mut w) = (Vec::<String>::new(), Vec::<String>::new());
    fn need<'a>(o: &'a Value, k: &str, wh: &str, e: &mut Vec<String>) -> Option<&'a str> {
        match o.get(k).and_then(Value::as_str) {
            Some(x) if !x.is_empty() => Some(x),
            _ => {
                e.push(format!("{wh}: missing or bad \"{k}\""));
                None
            }
        }
    }
    if pynum(sh.get("format")) != Some(1.0) {
        e.push("shader.json: \"format\" must be 1".into());
    }
    if !["release", "engine-test"].contains(&sd(sh, "availability", "release")) {
        e.push("shader.json: \"availability\" must be \"release\" or \"engine-test\"".into());
    }
    if let Some(sid) = need(sh, "id", "shader.json", &mut e) {
        let re = Regex::new(r"^[a-z0-9]([a-z0-9-]*[a-z0-9])?(\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)+$").unwrap();
        if !re.is_match(sid) {
            e.push("shader.json: \"id\" must be reverse-DNS, e.g. \"org.pinstant.shader.starfield\"".into());
        }
    }
    if let Some(t) = need(sh, "title", "shader.json", &mut e) {
        if t.chars().count() > 63 {
            e.push("shader.json: \"title\" is longer than 63 characters".into());
        }
    }
    let v = sh.get("version");
    if v.is_some_and(Value::is_boolean) || pyint(v).is_none_or(|n| n < 1) {
        e.push("shader.json: \"version\" must be an integer >= 1".into());
    }
    need(sh, "description", "shader.json", &mut e);

    // ---- licence block: mandatory for every shader ----
    let (src, lic) = (obj(sh, "source"), obj(sh, "license"));
    let has = |o: &Value| o.as_object().is_some_and(|m| !m.is_empty());
    if !has(src) {
        e.push("shader.json: missing \"source\" (author, url, retrieved)".into());
    }
    if !has(lic) {
        e.push("shader.json: missing \"license\"".into());
    }
    let author = if has(src) { need(src, "author", "source", &mut e) } else { None };
    let cls = s(lic, "class");
    if has(lic) {
        let spdx = need(lic, "spdx", "license", &mut e);
        let names: Vec<&str> = LICENCES.iter().map(|x| x.0).collect();
        if let Some(x) = spdx {
            if licence_name(x).is_none() {
                e.push(format!("license.spdx \"{x}\" is not accepted for shaders (accepted: {})", names.join(", ")));
            }
        }
        if !cls.is_some_and(|c| CLASSES.contains(&c)) {
            e.push(format!("license.class must be one of {} (SHORTLIST.md section 1)", CLASSES.join(", ")));
        }
        if !s(lic, "status").is_some_and(|c| STATUSES.contains(&c)) {
            e.push(format!("license.status must be one of {}", STATUSES.join(", ")));
        }
        for k in ["source_header", "page_label"] {
            if s(lic, k).is_none() {
                e.push(format!("license.{k} must be a string (what the source header / the page says; \"\" if nothing)"));
            }
        }
        need(lic, "attribution", "license", &mut e);
        if let Some(tf) = need(lic, "text", "license", &mut e) {
            let p = d.join(tf);
            if !p.is_file() || fs::metadata(&p).map(|m| m.len()).unwrap_or(0) < 20 {
                e.push(format!("license.text: \"{tf}\" not found or empty: the licence text ships with the package"));
            }
        }
        if let (Some(_), Some(a), Some(at)) = (spdx, author, s(lic, "attribution")) {
            if !at.contains(a) {
                e.push("license.attribution must name the author".into());
            }
        }
        if spdx.is_some_and(|x| licence_name(x).is_some() && x.contains("-NC"))
            && !matches!(lic.get("price"), None | Some(Value::Null))
            && s(lic, "price") != Some("free-only")
        {
            e.push("license.price: a non-commercial licence can only be \"free-only\"".into());
        }
    }
    if has(src)
        && cls != Some("own")
        && s(lic, "status") == Some("incomplete")
        && !(truthy(src.get("url")) && truthy(src.get("retrieved")))
    {
        // Work in progress: it can be built and run locally, never released.
        w.push("source.url / source.retrieved are missing: this package cannot be released until they are known".into());
    } else if has(src) && cls != Some("own") {
        if let Some(url) = need(src, "url", "source", &mut e) {
            if !url.starts_with("https://") {
                e.push("source.url must be an https URL".into());
            }
        }
        if let Some(rd) = need(src, "retrieved", "source", &mut e) {
            if !valid_date(rd) {
                e.push("source.retrieved must be a date, YYYY-MM-DD".into());
            }
        }
    }
    if release && has(lic) {
        if s(lic, "status") != Some("confirmed") {
            e.push(format!(
                "--release: license.status is \"{}\": {}",
                lic.get("status").map(pystr).unwrap_or_else(|| "None".into()),
                lic.get("notes").map(pystr).unwrap_or_else(|| "see ATTRIBUTION.md".into())
            ));
        }
        if cls.is_some_and(|c| ["B", "C", "X"].contains(&c)) && !truthy(lic.get("author_confirmation")) {
            e.push(format!("--release: licence class {} needs the author's confirmation recorded in license.author_confirmation (who, when, where)", cls.unwrap()));
        }
    }

    // ---- settings ----
    let r = obj(sh, "render");
    match (pyint(r.get("width")), pyint(r.get("height"))) {
        (Some(wd), Some(h)) if (64..=1920).contains(&wd) && (36..=1080).contains(&h) => {
            if wd % 2 != 0 || h % 2 != 0 {
                e.push("render.width/height must be even".into());
            }
        }
        _ => e.push("render.width/height: integers, 64x36 .. 1920x1080 (the internal resolution)".into()),
    }
    if !UPSCALE.contains(&sd(r, "upscale", "linear")) {
        e.push("render.upscale must be \"linear\" or \"nearest\"".into());
    }
    if !["300 es", "310 es", "320 es"].contains(&sd(r, "glsl", "320 es")) {
        e.push("render.glsl must be \"310 es\" or \"320 es\" (\"300 es\" is compiled as 310 es)".into());
    }
    let t = obj(sh, "time");
    for (k, lo, hi, los, his) in [
        ("wrap_s", 0.0, 86400.0, "0", "86400"),
        ("max_delta_s", 0.001, 1.0, "0.001", "1"),
        ("scale", 0.01, 100.0, "0.01", "100"),
    ] {
        if t.get(k).is_some() && !pynum(t.get(k)).is_some_and(|x| lo <= x && x <= hi) {
            e.push(format!("time.{k} must be a number in {los}..{his}"));
        }
    }
    if !MOUSE_MODES.contains(&sd(obj(sh, "mouse"), "mode", "none")) {
        e.push("mouse.mode must be \"none\", \"fixed\" or \"orbit\"".into());
    }
    let wd = obj(sh, "watchdog");
    for k in ["frozen_s", "activity", "reseed_s", "slow_ms", "min_height", "seed_frames"] {
        if wd.get(k).is_some() && !pynum(wd.get(k)).is_some_and(|x| x >= 0.0) {
            e.push(format!("watchdog.{k} must be a number >= 0"));
        }
    }

    // ---- pass graph ----
    let compat_bad = "compat: each entry needs \"file\", \"find\", \"replace\" and \"why\"";
    match sh.get("compat") {
        None => {}
        Some(Value::Array(a)) => {
            for c in a {
                if !(c.is_object() && ["file", "find", "replace", "why"].iter().all(|k| s(c, k).is_some_and(|x| !x.is_empty()))) {
                    e.push(compat_bad.into());
                }
            }
        }
        Some(_) => e.push(compat_bad.into()),
    }
    let passes = match sh.get("passes").and_then(Value::as_array) {
        Some(p) if !p.is_empty() => p,
        _ => {
            e.push("shader.json: \"passes\" must be a non-empty list".into());
            return (e, w);
        }
    };
    let mut names: HashMap<&str, &Value> = HashMap::new();
    for p in passes {
        let n = match s(p, "name") {
            Some(n) if !n.is_empty() && !names.contains_key(n) => n,
            _ => {
                e.push(format!("passes: every pass needs a unique \"name\" ({})", pyrepr(p.get("name").unwrap_or(&Value::Null))));
                continue;
            }
        };
        names.insert(n, p);
        let ty = s(p, "type").unwrap_or("");
        if !PASS_TYPES.contains(&ty) && ty != "common" {
            e.push(format!("pass \"{n}\": type must be image, buffer, cubemap, volume or common"));
            continue;
        }
        if !s(p, "file").is_some_and(|f| d.join(f).is_file()) {
            e.push(format!("pass \"{n}\": file \"{}\" not found", p.get("file").map(pystr).unwrap_or_else(|| "None".into())));
        }
        if ty == "buffer" && !s(p, "slot").is_some_and(|x| ["A", "B", "C", "D"].contains(&x)) {
            e.push(format!("pass \"{n}\": a buffer needs \"slot\": \"A\"..\"D\""));
        }
        if ["buffer", "cubemap", "volume"].contains(&ty) && !TARGET_FORMATS.contains(&sd(p, "format", "rgba16f")) {
            e.push(format!("pass \"{n}\": format must be rgba16f or rgba32f"));
        }
        if ty == "cubemap" && p.get("size").is_some() && !pynum(p.get("size")).is_some_and(|x| [64.0, 128.0, 256.0, 512.0, 1024.0].contains(&x)) {
            e.push(format!("pass \"{n}\": cubemap \"size\" must be 64, 128, 256, 512 or 1024"));
        }
        if ty == "volume" && p.get("size").is_some() {
            let ok = p["size"].as_array().is_some_and(|a| a.len() == 3 && a.iter().all(|x| pyint(Some(x)).is_some_and(|n| (4..=128).contains(&n))));
            if !ok {
                e.push(format!("pass \"{n}\": volume \"size\" must be [x, y, z], each 4..128"));
            }
        }
    }
    let count = |ty: &str| passes.iter().filter(|p| s(p, "type") == Some(ty)).count();
    if count("image") != 1 {
        e.push("passes: exactly one image pass is needed".into());
    }
    for (ty, mx) in [("cubemap", 1), ("volume", 1), ("common", 1), ("buffer", 4)] {
        if count(ty) > mx {
            e.push(format!("passes: at most {mx} {ty} pass(es)"));
        }
    }
    let slots: Vec<String> = passes.iter().filter(|p| s(p, "type") == Some("buffer")).map(|p| pyrepr(p.get("slot").unwrap_or(&Value::Null))).collect();
    if slots.iter().collect::<BTreeSet<_>>().len() != slots.len() {
        e.push("passes: two buffers use the same slot".into());
    }
    for p in passes {
        let n = p.get("name").map(pystr).unwrap_or_else(|| "None".into());
        let common = s(p, "type") == Some("common");
        if common && truthy(p.get("inputs")) {
            e.push(format!("pass \"{n}\": the common block has no inputs"));
        }
        let mut seen = vec![];
        for i in if common { &[] } else { list(p, "inputs") } {
            let chv = i.get("channel");
            let wh = format!("pass \"{n}\" channel {}", chv.map(pystr).unwrap_or_else(|| "None".into()));
            let ch = pynum(chv).filter(|c| [0.0, 1.0, 2.0, 3.0].contains(c)).map(|c| c as u8);
            match ch {
                Some(c) if !seen.contains(&c) => seen.push(c),
                _ => {
                    e.push(format!("{wh}: channel must be 0..3, once each"));
                    continue;
                }
            }
            if !FILTERS.contains(&sd(i, "filter", "linear")) {
                e.push(format!("{wh}: filter must be nearest, linear or mipmap"));
            }
            if !WRAPS.contains(&sd(i, "wrap", "clamp")) {
                e.push(format!("{wh}: wrap must be clamp or repeat"));
            }
            if i.get("pass").is_some() == i.get("asset").is_some() {
                e.push(format!("{wh}: give either \"pass\" or \"asset\""));
            } else if let Some(pn) = i.get("pass") {
                let pn = pystr(pn);
                match names.get(pn.as_str()) {
                    Some(sp) if s(sp, "type").is_some_and(|t| ["buffer", "cubemap", "volume"].contains(&t)) => {
                        if sd(sp, "format", "rgba16f") == "rgba32f" && sd(i, "filter", "linear") != "nearest" {
                            e.push(format!("{wh}: \"{pn}\" is rgba32f, which V3D 4.2 cannot filter: use filter nearest, or make the pass rgba16f"));
                        }
                    }
                    _ => e.push(format!("{wh}: \"{pn}\" is not a buffer, cubemap or volume pass")),
                }
            } else if !s(i, "asset").is_some_and(|a| asset(a).is_some()) {
                let known: Vec<&str> = ASSETS.iter().map(|x| x.0).collect();
                e.push(format!("{wh}: unknown asset \"{}\" (known: {})", pystr(&i["asset"]), known.join(", ")));
            }
            let srgb = i.get("srgb");
            if srgb == Some(&json!(true)) || srgb == Some(&json!("true")) || (srgb.is_some_and(Value::is_number) && pynum(srgb) == Some(1.0)) {
                w.push(format!("{wh}: the sRGB flag is ignored (not supported)"));
            }
        }
    }
    (e, w)
}

// ---------------------------------------------------------------- compiling

fn input_dim(sh: &Value, i: &Value) -> u8 {
    if let Some(a) = s(i, "asset") {
        return asset(a).map(|x| x.1).unwrap_or(DIM_2D);
    }
    let ty = list(sh, "passes").iter().find(|p| p.get("name") == i.get("pass")).and_then(|p| s(p, "type"));
    match ty {
        Some("cubemap") => DIM_CUBE,
        Some("volume") => DIM_3D,
        _ => DIM_2D,
    }
}

fn wrap_source(sh: &Value, d: &Path, p: &Value) -> R<String> {
    let mut glsl = sd(obj(sh, "render"), "glsl", "320 es");
    if glsl == "300 es" {
        glsl = "310 es"; // Vulkan SPIR-V needs ES 3.10 or later; 3.10 accepts 3.00 source
    }
    let mut dims = [DIM_2D; 4];
    for i in list(p, "inputs") {
        dims[pynum(i.get("channel")).unwrap_or(0.0) as usize & 3] = input_dim(sh, i);
    }
    let mut out = format!("#version {glsl}\n{WRAP_HEAD_A}");
    for (c, dim) in dims.iter().enumerate() {
        let ty = ["sampler2D", "samplerCube", "sampler3D"][*dim as usize];
        out += &format!("layout(set = 0, binding = {}) uniform {ty} iChannel{c};\n", 1 + c);
    }
    out += WRAP_HEAD_B;
    let ptype = s(p, "type").unwrap_or("");
    if ptype == "image" {
        out += "#define dFdy(v) (-dFdy(v))\n"; // the image pass is flipped (see MAIN_IMAGE)
    }
    let common = list(sh, "passes").iter().find(|c| s(c, "type") == Some("common"));
    let define = Regex::new(r"(?m)^[ \t]*#[ \t]*define[ \t]+(\w+)\([ \t]*\w+[ \t]*\)").unwrap();
    for (n, part) in common.into_iter().chain([p]).enumerate() {
        let file = s(part, "file").unwrap_or("");
        let mut code = String::from_utf8(fs::read(d.join(file)).map_err(err)?).map_err(err)?.replace("\r\n", "\n");
        // "compat": compile-time edits for source that WebGL accepts and glslang does not.
        for c in list(sh, "compat") {
            if s(c, "file") == Some(file) {
                let (find, rep) = (s(c, "find").unwrap_or(""), s(c, "replace").unwrap_or(""));
                if !code.contains(find) {
                    return Err(format!("compat: \"{find}\" not found in {file}"));
                }
                code = code.replace(find, rep);
            }
        }
        // WebGL accepts M() for a one-parameter macro; glslang does not. M(_pin_empty) is the same.
        let macros: BTreeSet<String> = define.captures_iter(&code).map(|m| m[1].to_string()).collect();
        for name in macros {
            let call = Regex::new(&format!(r"\b{}\([ \t]*\)", regex::escape(&name))).unwrap();
            code = call.replace_all(&code, regex::NoExpand(&format!("{name}(_pin_empty)"))).into_owned();
        }
        out += &format!("#line 1 {}\n{code}\n", n + 1);
    }
    out += "#line 1 9\n";
    out += match ptype {
        "buffer" => MAIN_BUFFER,
        "image" => MAIN_IMAGE,
        "cubemap" => MAIN_CUBEMAP,
        _ => MAIN_VOLUME,
    };
    Ok(out)
}

#[derive(Default, Clone)]
struct Stats {
    instructions: u32,
    loops: u32,
    texture_ops: u32,
    branches: u32,
    discard: u32,
    ext_calls: u32,
    functions: u32,
}
fn words(spv: &[u8]) -> Vec<u32> {
    spv.chunks_exact(4).map(|c| u32::from_le_bytes([c[0], c[1], c[2], c[3]])).collect()
}
fn bytes(w: &[u32]) -> Vec<u8> {
    w.iter().flat_map(|x| x.to_le_bytes()).collect()
}
fn spv_stats(spv: &[u8]) -> Stats {
    let w = words(spv);
    let (mut i, mut infn, mut st) = (5usize, false, Stats::default());
    while i < w.len() {
        let (op, n) = (w[i] & 0xFFFF, (w[i] >> 16) as usize);
        if n == 0 {
            break;
        }
        if op == 54 {
            infn = true;
            st.functions += 1;
        } else if op == 56 {
            infn = false;
        } else if infn {
            st.instructions += 1;
            match op {
                246 => st.loops += 1,
                87..=104 => st.texture_ops += 1,
                250 | 251 => st.branches += 1,
                252 => st.discard += 1,
                12 => st.ext_calls += 1,
                _ => {}
            }
        }
        i += n;
    }
    st
}

/// Give every function-local variable a zero initialiser (WebGL guarantees it; SPIR-V does not).
fn zero_init_locals(spv: &[u8]) -> R<Vec<u8>> {
    let w = words(spv);
    if w.len() < 5 {
        return Err("not a SPIR-V module".into());
    }
    let (mut head, body) = (w[..5].to_vec(), &w[5..]);
    let mut bound = head[3];
    let (mut insts, mut i) = (Vec::<Vec<u32>>::new(), 0usize);
    while i < body.len() {
        let n = (body[i] >> 16) as usize;
        if n == 0 || i + n > body.len() {
            return Err("malformed SPIR-V module".into());
        }
        insts.push(body[i..i + n].to_vec());
        i += n;
    }
    let mut pointee = HashMap::new();
    for ins in &insts {
        if ins[0] & 0xFFFF == 32 && ins.len() > 3 {
            pointee.insert(ins[1], ins[3]);
        }
    }
    let mut nulls: Vec<(u32, u32)> = vec![]; // (type, id), in first-use order
    for ins in insts.iter_mut() {
        if ins[0] & 0xFFFF == 59 && ins.len() == 4 && ins[3] == 7 {
            let ty = *pointee.get(&ins[1]).ok_or("SPIR-V: a variable's pointer type is missing")?;
            let id = match nulls.iter().find(|x| x.0 == ty) {
                Some(x) => x.1,
                None => {
                    nulls.push((ty, bound));
                    bound += 1;
                    bound - 1
                }
            };
            *ins = vec![(5 << 16) | 59, ins[1], ins[2], 7, id];
        }
    }
    let first_fn = insts.iter().position(|x| x[0] & 0xFFFF == 54).ok_or("SPIR-V: no function")?;
    head[3] = bound;
    let mut flat = head;
    for (k, ins) in insts.iter().enumerate() {
        if k == first_fn {
            for (ty, id) in &nulls {
                flat.extend([(3 << 16) | 46, *ty, *id]); // OpConstantNull
            }
        }
        flat.extend(ins);
    }
    Ok(bytes(&flat))
}

fn run(cmd: &mut Command) -> R<(bool, String)> {
    let o = cmd.output().map_err(err)?;
    let text = String::from_utf8_lossy(&o.stdout).replace("\r\n", "\n") + &String::from_utf8_lossy(&o.stderr).replace("\r\n", "\n");
    Ok((o.status.success(), text))
}

fn compile_pass(sh: &Value, d: &Path, p: &Value, tmp: &Path, optimize: bool) -> R<(Vec<u8>, Stats)> {
    let src = wrap_source(sh, d, p)?;
    let name = s(p, "name").unwrap_or("");
    let stem = Regex::new(r"[^a-z0-9]+").unwrap().replace_all(&name.to_lowercase(), "-").into_owned();
    let (frag, spv) = (tmp.join(format!("{stem}.frag")), tmp.join(format!("{stem}.spv")));
    fs::write(&frag, src).map_err(err)?;
    let (ok, text) = run(Command::new(find_tool("glslangValidator")?).args(["-V", "--target-env", "vulkan1.0", "-S", "frag", "-o"]).arg(&spv).arg(&frag))?;
    if !ok {
        let file = s(p, "file").unwrap_or("");
        let common = list(sh, "passes").iter().find(|c| s(c, "type") == Some("common")).and_then(|c| s(c, "file"));
        let re = Regex::new(r"ERROR: (\d+):").unwrap();
        let msg = re.replace_all(&text, |m: &regex::Captures| {
            let f = match &m[1] {
                "1" => common.unwrap_or(file),
                "2" => file,
                "9" => "(engine wrapper)",
                other => return format!("ERROR: {other}:"),
            };
            format!("ERROR: {f}:")
        });
        return Err(format!("pass \"{name}\" does not compile:\n{}", msg.trim()));
    }
    fs::write(&spv, zero_init_locals(&fs::read(&spv).map_err(err)?)?).map_err(err)?;
    if optimize {
        let (ok, text) = run(Command::new(find_tool("spirv-opt")?).arg("-O").arg(&spv).arg("-o").arg(&spv))?;
        if !ok {
            return Err(format!("pass \"{name}\": spirv-opt failed:\n{}", text.trim()));
        }
    }
    let (ok, text) = run(Command::new(find_tool("spirv-val")?).args(["--target-env", "vulkan1.0"]).arg(&spv))?;
    if !ok {
        return Err(format!("pass \"{name}\": spirv-val rejects the module:\n{}", text.trim()));
    }
    let b = fs::read(&spv).map_err(err)?;
    let st = spv_stats(&b);
    Ok((b, st))
}

fn fixed(text: &str, n: usize) -> Vec<u8> {
    let mut b = text.as_bytes()[..text.len().min(n - 1)].to_vec();
    b.resize(n, 0);
    b
}

/// Compile every pass and return (pshd bytes, per-pass report).
fn build_bundle(sh: &Value, d: &Path, optimize: bool) -> R<(Vec<u8>, Value)> {
    let order = pass_order(list(sh, "passes"));
    let index = |name: &Value| order.iter().position(|p| p.get("name") == Some(name)).unwrap_or(0) as u8;
    let mip_targets: Vec<&Value> = order.iter().flat_map(|p| list(p, "inputs")).filter(|i| i.get("pass").is_some() && s(i, "filter") == Some("mipmap")).map(|i| &i["pass"]).collect();
    let tmp = tempfile::Builder::new().prefix("pinshader-").tempdir().map_err(err)?;
    let (mut blobs, mut recs, mut report) = (Vec::<u8>::new(), Vec::<u8>::new(), vec![]);
    let (head_len, pass_len) = (220usize, 88usize);
    let mut off = head_len + pass_len * order.len();
    for p in &order {
        let (spv, st) = compile_pass(sh, d, p, tmp.path(), optimize)?;
        let ty = s(p, "type").unwrap_or("");
        let mips = mip_targets.iter().any(|n| Some(*n) == p.get("name"));
        let flags = (if st.discard > 0 { 1u8 } else { 0 }) | (if mips { 2 } else { 0 });
        let mut size = [0u16; 3];
        if ty == "cubemap" {
            let n = pynum(p.get("size")).unwrap_or(256.0) as u16;
            size = [n, n, 0];
        } else if ty == "volume" {
            for (k, x) in size.iter_mut().enumerate() {
                *x = p.get("size").and_then(|a| pyint(a.get(k))).unwrap_or(32) as u16;
            }
        }
        let mut ins = [[0u8; 8]; 4];
        for i in list(p, "inputs") {
            let is_pass = i.get("pass").is_some();
            let vflip = i.get("vflip");
            let off_flip = vflip == Some(&json!(false)) || vflip == Some(&json!("false")) || (vflip.is_some_and(Value::is_number) && pynum(vflip) == Some(0.0));
            ins[pynum(i.get("channel")).unwrap_or(0.0) as usize & 3] = [
                if is_pass { IN_PASS } else { IN_ASSET },
                if is_pass { index(&i["pass"]) } else { 0 },
                index_of(&FILTERS, sd(i, "filter", "linear")).unwrap_or(1),
                index_of(&WRAPS, sd(i, "wrap", "clamp")).unwrap_or(0),
                if off_flip { 0 } else { 1 },
                input_dim(sh, i),
                if is_pass { 0 } else { s(i, "asset").and_then(asset).map(|x| x.0).unwrap_or(0) },
                0,
            ];
        }
        let mut rec = fixed(s(p, "name").unwrap_or(""), 24);
        rec.extend([
            index_of(&PASS_TYPES, ty).unwrap_or(0),
            if ty == "buffer" { index_of(&["A", "B", "C", "D"], sd(p, "slot", "A")).unwrap_or(0) } else { 0 },
            if ty != "image" { index_of(&TARGET_FORMATS, sd(p, "format", "rgba16f")).unwrap_or(0) } else { 0 },
            flags,
        ]);
        for x in size {
            rec.extend(x.to_le_bytes());
        }
        rec.extend(0u16.to_le_bytes());
        for x in [off as u32, spv.len() as u32, st.instructions, st.loops, st.texture_ops] {
            rec.extend(x.to_le_bytes());
        }
        for i in ins {
            rec.extend(i);
        }
        assert_eq!(rec.len(), pass_len);
        recs.extend(rec);
        off += spv.len();
        report.push(json!({"pass": p["name"], "type": ty, "spv_bytes": spv.len(), "instructions": st.instructions,
            "loops": st.loops, "texture_ops": st.texture_ops, "branches": st.branches, "discard": st.discard,
            "ext_calls": st.ext_calls, "functions": st.functions, "mips": mips, "load": st.discard > 0}));
        blobs.extend(spv);
    }
    let (r, t, mo, wd) = (obj(sh, "render"), obj(sh, "time"), obj(sh, "mouse"), obj(sh, "watchdog"));
    let f = |o: &Value, k: &str, dflt: f64| pynum(o.get(k)).unwrap_or(dflt);
    let wd_flags = (if f(wd, "frozen_s", 0.0) > 0.0 { 1u8 } else { 0 })
        | (if wd.get("nan").is_none() || truthy(wd.get("nan")) { 2 } else { 0 })
        | (if f(wd, "slow_ms", 0.0) > 0.0 { 4 } else { 0 });
    let (w, h) = (pyint(r.get("width")).unwrap_or(0), pyint(r.get("height")).unwrap_or(1).max(1));
    let min_h = (f(wd, "min_height", 90.max(h / 2) as f64) as i64) & !1;
    let min_w = (w * min_h).div_euclid(h) & !1;
    let mut head = Vec::with_capacity(head_len);
    for x in [PSHD_MAGIC, PSHD_VERSION, off as u32, order.len() as u32] {
        head.extend(x.to_le_bytes());
    }
    for x in [w as u16, h as u16, min_w as u16, min_h as u16] {
        head.extend(x.to_le_bytes());
    }
    head.extend([
        index_of(&UPSCALE, sd(r, "upscale", "linear")).unwrap_or(0),
        index_of(&MOUSE_MODES, sd(mo, "mode", "none")).unwrap_or(0),
        truthy(mo.get("button")) as u8,
        wd_flags,
    ]);
    for x in [
        f(mo, "x", 0.5), f(mo, "y", 0.5), f(mo, "rx", 0.25), f(mo, "ry", 0.25), f(mo, "period_s", 60.0),
        f(t, "wrap_s", 3600.0), f(t, "max_delta_s", 1.0 / 15.0), f(t, "scale", 1.0),
        f(wd, "frozen_s", 0.0), f(wd, "activity", 0.002), f(wd, "reseed_s", 0.0), f(wd, "slow_ms", 0.0),
    ] {
        head.extend((x as f32).to_le_bytes());
    }
    for x in [f(wd, "seed_frames", 0.0) as u32, 0, 0, 0] {
        head.extend(x.to_le_bytes());
    }
    head.extend(fixed(s(sh, "id").unwrap_or(""), 64));
    head.extend(fixed(s(sh, "title").unwrap_or(""), 64));
    assert_eq!(head.len(), head_len);
    head.extend(recs);
    head.extend(blobs);
    Ok((head, Value::Array(report)))
}

// ---------------------------------------------------------------- commands

fn check(d: &Path, release: bool, optimize: bool, quiet: bool) -> R<(Value, Vec<u8>, Value)> {
    let sh = load(d)?;
    let (e, w) = validate(&sh, d, release);
    for x in w {
        eprintln!("pin shader: warning: {x}");
    }
    if !e.is_empty() {
        return Err(e.join("\n"));
    }
    let (pshd, report) = build_bundle(&sh, d, optimize)?;
    if !quiet {
        let lic = &sh["license"];
        let spdx = s(lic, "spdx").unwrap_or("");
        println!(
            "pin shader: {} v{} \"{}\" by {}: {}, class {}, {}{}{}",
            pystr(&sh["id"]), pystr(&sh["version"]), pystr(&sh["title"]), pystr(&sh["source"]["author"]),
            licence_name(spdx).unwrap_or(""), pystr(&lic["class"]), pystr(&lic["status"]),
            if spdx.contains("-NC") { ", non-commercial (free only)" } else { "" },
            if spdx.contains("-SA") { ", share-alike" } else { "" }
        );
        let r = &sh["render"];
        println!("  internal {}x{}, upscale {}, bundle {} bytes", pystr(&r["width"]), pystr(&r["height"]), sd(r, "upscale", "linear"), pshd.len());
        for x in report.as_array().unwrap() {
            println!(
                "  {:<12} {:<8} spv {:>6} B  instr {:>5}  loops {:>2}  tex {:>3}  ext {:>3}{}{}",
                pystr(&x["pass"]), pystr(&x["type"]), pystr(&x["spv_bytes"]), pystr(&x["instructions"]), pystr(&x["loops"]), pystr(&x["texture_ops"]), pystr(&x["ext_calls"]),
                if x["mips"] == json!(true) { "  mips" } else { "" },
                if x["load"] == json!(true) { "  discard" } else { "" }
            );
        }
        println!("pin shader check: OK (every pass compiles and passes spirv-val)");
    }
    Ok((sh, pshd, report))
}


fn manifest_for(sh: &Value) -> Value {
    let (lic, src) = (&sh["license"], &sh["source"]);
    let spdx = s(lic, "spdx").unwrap_or("");
    let (nc, sa) = (spdx.contains("-NC"), spdx.contains("-SA"));
    let mut terms = vec![];
    if nc {
        terms.push("non-commercial use only");
    }
    if sa {
        terms.push("share-alike: adaptations must carry the same licence");
    }
    let line = format!(
        "{}. Licence: {}{}.",
        pystr(&lic["attribution"]),
        licence_name(spdx).unwrap_or(""),
        if terms.is_empty() { String::new() } else { format!(" ({})", terms.join("; ")) }
    );
    let or = |k: &str, d: Value| sh.get(k).cloned().unwrap_or(d);
    let text = |o: &Value, k: &str| o.get(k).cloned().unwrap_or(json!(""));
    let mut m = Map::new();
    m.insert("id".into(), sh["id"].clone());
    m.insert("title".into(), sh["title"].clone());
    m.insert("version".into(), sh["version"].clone());
    m.insert("version_name".into(), or("version_name", json!(format!("{}.0", pystr(&sh["version"])))));
    m.insert("creator".into(), or("creator", json!({"id": "pinstant", "name": "Pinstant"})));
    m.insert("type".into(), json!("app"));
    m.insert("category".into(), json!("Screen savers"));
    m.insert("suspend".into(), json!("none"));
    m.insert("requires".into(), json!({"format": FORMAT_ID, "format_api": FORMAT_API}));
    m.insert("content".into(), json!(["shader/shader.pshd"]));
    m.insert("description".into(), json!(format!("{}\n\n{line}", s(sh, "description").unwrap_or("").trim_end())));
    m.insert("license".into(), json!(spdx));
    m.insert("age_rating".into(), or("age_rating", json!({"system": "PEGI", "value": 3})));
    let mut lt = Map::new();
    lt.insert("attribution".into(), lic["attribution"].clone());
    lt.insert("author".into(), src["author"].clone());
    lt.insert("source_url".into(), text(src, "url"));
    lt.insert("retrieved".into(), text(src, "retrieved"));
    lt.insert("source_header".into(), lic["source_header"].clone());
    lt.insert("page_label".into(), lic["page_label"].clone());
    lt.insert("class".into(), lic["class"].clone());
    lt.insert("status".into(), lic["status"].clone());
    lt.insert("non_commercial".into(), json!(nc));
    lt.insert("share_alike".into(), json!(sa));
    lt.insert("attribution_required".into(), json!(!["CC0-1.0", "WTFPL"].contains(&spdx)));
    lt.insert("price".into(), if nc { json!("free-only") } else { lic.get("price").cloned().unwrap_or(json!("any")) });
    lt.insert("text".into(), json!(format!("licenses/{}", basename(s(lic, "text").unwrap_or("")))));
    if truthy(src.get("ai_disclosure")) {
        lt.insert("ai_disclosure".into(), src["ai_disclosure"].clone());
    }
    m.insert("license_terms".into(), Value::Object(lt));
    m.insert("links".into(), if truthy(src.get("url")) { json!([{"type": "source", "url": src["url"]}]) } else { json!([]) });
    m.insert("tags".into(), or("tags", json!(["shader"])));
    Value::Object(m)
}

fn copy_tree(from: &Path, to: &Path) -> R<()> {
    fs::create_dir_all(to).map_err(err)?;
    for e in fs::read_dir(from).map_err(err)? {
        let e = e.map_err(err)?;
        let dst = to.join(e.file_name());
        if e.path().is_dir() {
            copy_tree(&e.path(), &dst)?;
        } else {
            fs::copy(e.path(), dst).map_err(err)?;
        }
    }
    Ok(())
}

fn pin_self(args: &[&str], dir: &Path, quiet: bool) -> R<bool> {
    let mut c = Command::new(std::env::current_exe().map_err(err)?);
    c.args(args).arg(dir);
    if quiet {
        c.stdout(Stdio::null());
    }
    Ok(c.status().map_err(err)?.success())
}

fn cmd_package(dir: &str, release: bool, optimize: bool) -> R<()> {
    let d = abs(Path::new(dir))?;
    let av = load(&d)?.get("availability").map(pystr).unwrap_or_else(|| "release".into());
    if av != "release" {
        // "engine-test": a shader kept to exercise the engine on a PC. No console package is made.
        return Err(format!("this shader is marked \"availability\": \"{av}\": it is not packaged for the console (pin shader check and pin shader bundle still work)"));
    }
    let (sh, pshd, report) = check(&d, release, optimize, false)?;
    if sh.get("age_rating").is_none() {
        eprintln!("pin shader: note: age rating PEGI 3 is the default, not an assessment (set \"age_rating\" in shader.json)");
    }
    let proj = d.join("build").join("project");
    if proj.is_dir() {
        fs::remove_dir_all(&proj).map_err(err)?;
    }
    fs::create_dir_all(proj.join("shader").join("src")).map_err(err)?;
    fs::write(proj.join("shader").join("shader.pshd"), &pshd).map_err(err)?;
    // The sources travel with the package, unchanged, with their headers.
    fs::copy(d.join("shader.json"), proj.join("shader").join("shader.json")).map_err(err)?;
    for p in list(&sh, "passes") {
        let f = s(p, "file").unwrap_or("");
        fs::copy(d.join(f), proj.join("shader").join("src").join(basename(f))).map_err(err)?;
    }
    let mut lic_files = vec![s(&sh["license"], "text").unwrap_or("").to_string()];
    if d.join("ATTRIBUTION.md").is_file() {
        lic_files.push("ATTRIBUTION.md".into());
    }
    if d.join("media").is_dir() {
        copy_tree(&d.join("media"), &proj.join("media"))?;
    }
    let mut pj = Map::new();
    pj.insert("manifest".into(), manifest_for(&sh));
    pj.insert("build".into(), json!({"data": [{"from": "shader", "to": "shader"}], "licenses": lic_files.iter().map(|x| basename(x)).collect::<Vec<_>>()}));
    if truthy(sh.get("sdk_min")) {
        pj.insert("sdk_min".into(), sh["sdk_min"].clone());
    }
    for x in &lic_files {
        fs::copy(d.join(x), proj.join(basename(x))).map_err(err)?;
    }
    fs::write(proj.join("pin.json"), crate::pyjson::dumps_unicode(&Value::Object(pj), Some(2)) + "\n").map_err(err)?;
    if !proj.join("media").is_dir() && !pin_self(&["art"], &proj, true)? {
        return Err("pin art failed".into());
    }
    if !pin_self(&["package"], &proj, false)? {
        return Err("pin package failed".into());
    }
    let dist = d.join("dist");
    fs::create_dir_all(&dist).map_err(err)?;
    let name = format!("{}-{}.tar.zst", pystr(&sh["id"]), pystr(&sh["version"]));
    fs::copy(proj.join("dist").join(&name), dist.join(&name)).map_err(err)?;
    fs::write(d.join("build").join("report.json"), crate::pyjson::dumps(&report, Some(2)) + "\n").map_err(err)?;
    println!("pin shader: dist/{name}");
    Ok(())
}

fn cmd_bundle(dir: &str, output: &str, optimize: bool) -> R<()> {
    let (_, pshd, _) = check(&abs(Path::new(dir))?, false, optimize, true)?;
    if let Some(parent) = abs(Path::new(output))?.parent() {
        fs::create_dir_all(parent).map_err(err)?;
    }
    fs::write(output, pshd).map_err(err)
}

fn cmd_new(dir: &str, from: &str, id: Option<&str>, retrieved: Option<&str>) -> R<()> {
    let (d, srcd) = (abs(Path::new(dir))?, abs(Path::new(from))?);
    let pj: Value = serde_json::from_slice(&fs::read(srcd.join("passes.json")).map_err(err)?).map_err(|e| format!("passes.json: {e}"))?;
    let info = &pj["info"];
    fs::create_dir_all(d.join("src")).map_err(err)?;
    let mut outs: HashMap<String, Value> = HashMap::new();
    for p in list(&pj, "passes") {
        for o in list(p, "outputs") {
            outs.insert(pystr(&o["id"]), p["name"].clone());
        }
    }
    let mut sorted: Vec<&Value> = list(&pj, "passes").iter().collect();
    sorted.sort_by(|a, b| s(a, "name").unwrap_or("").cmp(s(b, "name").unwrap_or("")));
    let (mut passes, mut slot) = (vec![], 0usize);
    let tail = Regex::new(r"([A-D])\s*$").unwrap();
    for p in sorted {
        let file = s(p, "file").unwrap_or("");
        fs::copy(srcd.join(file), d.join("src").join(file)).map_err(err)?;
        let mut q = Map::new();
        q.insert("name".into(), p["name"].clone());
        q.insert("type".into(), p["type"].clone());
        q.insert("file".into(), json!(format!("src/{file}")));
        if s(p, "type") == Some("buffer") {
            let letter = tail.captures(s(p, "name").unwrap_or("")).map(|m| m[1].to_string()).unwrap_or_else(|| ["A", "B", "C", "D"][slot.min(3)].to_string());
            q.insert("slot".into(), json!(letter));
            slot += 1;
        }
        let mut inputs: Vec<&Value> = list(p, "inputs").iter().collect();
        inputs.sort_by(|a, b| pynum(a.get("channel")).partial_cmp(&pynum(b.get("channel"))).unwrap_or(std::cmp::Ordering::Equal));
        let mut ins = vec![];
        for i in inputs {
            let mut e = Map::new();
            e.insert("channel".into(), i["channel"].clone());
            let sp = if truthy(i.get("sourcePass")) { Some(i["sourcePass"].clone()) } else { i.get("id").and_then(|x| outs.get(&pystr(x)).cloned()) };
            if let Some(sp) = sp.filter(|x| truthy(Some(x))) {
                e.insert("pass".into(), sp);
            } else if s(i, "type") == Some("keyboard") {
                e.insert("asset".into(), json!("keyboard"));
            } else {
                let fp = s(i, "filepath").unwrap_or("");
                let key: String = basename(fp).chars().take(8).collect();
                let sub = STOCK_SUBSTITUTES.iter().find(|x| x.0 == key).map(|x| x.1).unwrap_or("TODO-choose-an-engine-asset");
                e.insert("asset".into(), json!(sub));
                e.insert("substitutes".into(), json!(fp));
            }
            e.insert("filter".into(), i["filter"].clone());
            e.insert("wrap".into(), i["wrap"].clone());
            let vf = i.get("vflip");
            e.insert("vflip".into(), json!(vf == Some(&json!(true)) || vf == Some(&json!("true")) || (vf.is_some_and(Value::is_number) && pynum(vf) == Some(1.0))));
            ins.push(Value::Object(e));
        }
        if s(p, "type") != Some("common") {
            q.insert("inputs".into(), Value::Array(ins));
        }
        passes.push(Value::Object(q));
    }
    let slug = d.file_name().map(|x| x.to_string_lossy().into_owned()).unwrap_or_default();
    let sh = json!({
        "format": 1, "id": id.filter(|x| !x.is_empty()).map(str::to_string).unwrap_or(format!("org.pinstant.shader.{slug}")),
        "title": info["name"], "version": 1,
        "description": info.get("description").cloned().unwrap_or(json!("")),
        "source": {"author": info["username"], "url": pj["source"], "retrieved": retrieved.filter(|x| !x.is_empty()).unwrap_or("TODO"),
                   "shadertoy_id": info["id"], "fork_of": if truthy(info.get("parentid")) { info["parentid"].clone() } else { Value::Null },
                   "ai_disclosure": info.get("ai_disclosure").cloned().unwrap_or(json!(0))},
        "license": {"spdx": "TODO", "source_header": "TODO: quote the licence lines of the source",
                    "page_label": "TODO", "class": "TODO", "status": "incomplete",
                    "attribution": format!("{} by {}, {}", pystr(&info["name"]), pystr(&info["username"]), pystr(&pj["source"])), "text": "LICENSE.txt"},
        "render": {"width": 640, "height": 360, "upscale": "linear"},
        "time": {"wrap_s": 3600, "max_delta_s": 0.0667},
        "mouse": {"mode": "none"},
        "watchdog": {"frozen_s": 0, "reseed_s": 0, "nan": true, "slow_ms": 0},
        "passes": passes,
    });
    let mut extra = vec!["ATTRIBUTION.md".to_string()];
    for e in fs::read_dir(&srcd).map_err(err)? {
        let n = e.map_err(err)?.file_name().to_string_lossy().into_owned();
        if n.starts_with("shadertoy-") && n.ends_with(".json") {
            extra.push(n);
        }
    }
    for x in extra {
        if srcd.join(&x).is_file() {
            fs::copy(srcd.join(&x), d.join(&x)).map_err(err)?;
        }
    }
    fs::write(d.join("shader.json"), crate::pyjson::dumps_unicode(&sh, Some(2)) + "\n").map_err(err)?;
    println!("pin shader: wrote {}: fill in the licence block (TODO), add LICENSE.txt, then pin shader check", d.join("shader.json").display());
    Ok(())
}

fn parser(cmd: &str) -> Parser {
    let mut p = Parser::new(&format!("pin shader{}{cmd}", if cmd.is_empty() { "" } else { " " }));
    match cmd {
        "new" => {
            p.pos(Pos::new("dir", Nargs::Opt, Ty::Str, None));
            for (flag, dest) in [("--from-shadertoy", "from_shadertoy"), ("--id", "id"), ("--retrieved", "retrieved")] {
                p.opt(Opt::val(&[flag], dest, Ty::Str, None));
            }
        }
        "check" | "package" => {
            p.pos(Pos::new("dir", Nargs::Opt, Ty::Str, Some(".")));
            p.opt(Opt::flag(&["--release"], "release"));
            p.opt(Opt::flag(&["--optimize"], "optimize"));
        }
        "bundle" => {
            p.pos(Pos::new("dir", Nargs::Opt, Ty::Str, None));
            p.opt(Opt::val(&["-o", "--output"], "output", Ty::Str, None));
            p.opt(Opt::flag(&["--optimize"], "optimize"));
        }
        _ => {}
    }
    let help: Value = serde_json::from_str(include_str!("shadersaver_help.json")).unwrap();
    p.reference_help = help[cmd].as_str().map(str::to_string);
    p
}

pub fn main(argv: &[String]) -> i32 {
    let top = parser("");
    let cmd = argv.first().map(String::as_str).unwrap_or("");
    if cmd == "-h" || cmd == "--help" {
        print!("{}", top.help_text());
        return 0;
    }
    if cmd.is_empty() {
        eprint!("{}pin shader: error: the following arguments are required: cmd\n", top.usage());
        return 2;
    }
    if !["new", "check", "package", "bundle"].contains(&cmd) {
        let msg = if cmd.starts_with('-') {
            "the following arguments are required: cmd".to_string()
        } else {
            format!("argument cmd: invalid choice: {} (choose from {})", pyrepr(&json!(cmd)), crate::argp::choice_list(&["new", "check", "package", "bundle"], false))
        };
        eprint!("{}pin shader: error: {msg}\n", top.usage());
        return 2;
    }
    let p = parser(cmd);
    let a = match p.parse(&argv[1..], false) {
        Ok(Outcome::Args(a)) => a,
        Ok(Outcome::Help) => {
            print!("{}", p.help_text());
            return 0;
        }
        Err(crate::argp::Error(e)) => {
            // argparse reports arguments it does not know from the top-level parser
            let q = if e.starts_with("unrecognized arguments:") { &top } else { &p };
            eprint!("{}{}: error: {e}\n", q.usage(), q.prog);
            return 2;
        }
    };
    let required: &[(&str, &str)] = match cmd {
        "new" => &[("dir", "dir"), ("from_shadertoy", "--from-shadertoy")],
        "bundle" => &[("dir", "dir"), ("output", "-o/--output")],
        _ => &[],
    };
    let missing: Vec<&str> = required.iter().filter(|(dest, _)| a.get(dest).is_none()).map(|x| x.1).collect();
    if !missing.is_empty() {
        eprint!("{}{}: error: the following arguments are required: {}\n", p.usage(), p.prog, missing.join(", "));
        return 2;
    }
    let r = match cmd {
        "new" => cmd_new(a.get("dir").unwrap(), a.get("from_shadertoy").unwrap(), a.get("id"), a.get("retrieved")),
        "check" => abs(Path::new(a.get("dir").unwrap_or("."))).and_then(|d| check(&d, a.flag("release"), a.flag("optimize"), false).map(|_| ())),
        "package" => cmd_package(a.get("dir").unwrap_or("."), a.flag("release"), a.flag("optimize")),
        _ => cmd_bundle(a.get("dir").unwrap(), a.get("output").unwrap(), a.flag("optimize")),
    };
    match r {
        Ok(()) => 0,
        Err(e) => {
            eprintln!("pin shader: {e}");
            1
        }
    }
}
