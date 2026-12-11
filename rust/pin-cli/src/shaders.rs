// SPDX-License-Identifier: MIT
//! PGL capture decoder and self-checking C header generator.
use crate::project::{err, R};
use serde_json::{json, Value};
use std::{
    collections::{BTreeMap, BTreeSet},
    fs,
    path::Path,
};
const VARIANTS: [&str; 3] = ["TEX", "TEX_ATEST", "COLOR"];
const STAGES: [(&str, &str); 3] = [
    ("vs", "MESA_SHADER_VERTEX"),
    ("cs", "MESA_SHADER_VERTEX_BIN"),
    ("fs", "MESA_SHADER_FRAGMENT"),
];
const UNIF: [(&str, &str, &str); 7] = [
    ("QUNIFORM_CONSTANT", "PGL_U_CONSTANT", "data is the value"),
    (
        "QUNIFORM_VIEWPORT_X_SCALE",
        "PGL_U_VP_X_SCALE",
        "float: viewport.width/2 * 256",
    ),
    (
        "QUNIFORM_VIEWPORT_Y_SCALE",
        "PGL_U_VP_Y_SCALE",
        "float: viewport.height/2 * 256",
    ),
    (
        "QUNIFORM_VIEWPORT_Z_SCALE",
        "PGL_U_VP_Z_SCALE",
        "float: maxDepth - minDepth",
    ),
    (
        "QUNIFORM_VIEWPORT_Z_OFFSET",
        "PGL_U_VP_Z_OFFSET",
        "float: minDepth",
    ),
    (
        "QUNIFORM_TMU_CONFIG_P0",
        "PGL_U_TMU_P0",
        "texture state addr + (data & 0xffffff)",
    ),
    (
        "QUNIFORM_TMU_CONFIG_P1",
        "PGL_U_TMU_P1",
        "sampler state addr + (data & 0xffffff)",
    ),
];
fn num(s: &str) -> R<u64> {
    let s = s.trim();
    if let Some(s) = s.strip_prefix("0x") {
        u64::from_str_radix(s, 16).map_err(err)
    } else {
        s.parse().map_err(err)
    }
}
fn kv(t: &[&str]) -> Value {
    let mut v = json!({});
    for s in t {
        if let Some((a, b)) = s.split_once('=') {
            v[a] = json!(b);
        }
    }
    v
}
fn number(v: &Value, k: &str) -> R<u64> {
    if let Some(n) = v[k].as_u64() {
        Ok(n)
    } else {
        num(v[k]
            .as_str()
            .ok_or_else(|| format!("missing numeric field {k}"))?)
    }
}
fn string<'a>(v: &'a Value, k: &str) -> &'a str {
    v[k].as_str().unwrap_or("")
}
fn hex(s: &str) -> R<Vec<u8>> {
    if s.len() % 2 != 0 {
        return Err("invalid hex bytes".into());
    }
    (0..s.len())
        .step_by(2)
        .map(|i| u8::from_str_radix(&s[i..i + 2], 16).map_err(err))
        .collect()
}
fn hexstr(b: &[u8]) -> String {
    b.iter().map(|b| format!("{b:02x}")).collect()
}
fn safe(s: &str) -> String {
    let mut out = String::new();
    for c in s.chars() {
        match c {
            ' ' | '/' | '-' => out.push('_'),
            '[' | ']' | '(' | ')' | ':' | '.' | ',' | '=' | '>' | '#' | '&' | '*' | '"' | '+'
            | '\'' => {}
            _ => out.push(c.to_ascii_lowercase()),
        }
    }
    if !out.starts_with(|c: char| c.is_alphabetic()) {
        out.insert(0, '_');
    }
    out
}
#[derive(Default)]
struct Shader {
    prog: u64,
    qpu: Vec<u64>,
    unif: Vec<(String, u64)>,
    qcount: usize,
    ucount: usize,
    pd: Value,
    vs: Value,
    fs: Value,
}
#[derive(Default)]
struct Mesa {
    rev: String,
    pipelines: BTreeMap<String, BTreeMap<String, Shader>>,
    images: BTreeMap<u64, Value>,
    slices: BTreeMap<u64, Vec<Value>>,
    tex: BTreeMap<u64, Vec<u8>>,
    sampler: Option<Vec<u8>>,
    draws: BTreeMap<String, BTreeMap<String, Vec<(String, u64, u64)>>>,
}
fn mesa(path: &Path) -> R<Mesa> {
    let mut d = Mesa::default();
    let (mut pipe, mut stage, mut draw, mut stream) =
        (String::new(), String::new(), String::new(), String::new());
    let mut sh = Shader::default();
    for line in fs::read_to_string(path).map_err(err)?.lines() {
        let t: Vec<_> = line.split_whitespace().collect();
        if t.first() != Some(&"PGL") {
            continue;
        }
        let k = *t.get(1).ok_or("truncated PGL line")?;
        match k {
            "MESA_REV" => d.rev = t[2].into(),
            "PIPELINE_BEGIN" => {
                pipe = t[3].into();
                d.pipelines.entry(pipe.clone()).or_default();
            }
            "PIPELINE_END" => pipe.clear(),
            "SHADER_BEGIN" => {
                let v = kv(&t[2..]);
                stage = string(&v, "stage").into();
                sh = Shader {
                    prog: number(&v, "prog")?,
                    ..Default::default()
                };
            }
            "QPU_COUNT" => sh.qcount = num(t[2])? as usize,
            "UNIF_COUNT" => sh.ucount = num(t[2])? as usize,
            "QPU" => {
                if num(t[2])? as usize != sh.qpu.len() {
                    return Err("QPU sequence index mismatch".into());
                }
                sh.qpu.push(num(t[3])?);
            }
            "UNIF" => {
                if num(t[2])? as usize != sh.unif.len() {
                    return Err("uniform sequence index mismatch".into());
                }
                sh.unif.push((t[4].into(), num(t[5])?));
            }
            "PROG" => sh.pd = kv(&t[2..]),
            "VS" => sh.vs = kv(&t[2..]),
            "FS" => sh.fs = kv(&t[2..]),
            "SHADER_END" => {
                if sh.qcount != sh.qpu.len() || sh.ucount != sh.unif.len() {
                    return Err(format!(
                        "truncated shader block for {stage} prog {}",
                        sh.prog
                    ));
                }
                if !pipe.is_empty() {
                    d.pipelines
                        .entry(pipe.clone())
                        .or_default()
                        .insert(stage.clone(), std::mem::take(&mut sh));
                }
            }
            "IMAGE" => {
                let v = kv(&t[2..]);
                d.images.insert(number(&v, "fmt")?, v);
            }
            "SLICE" => {
                let v = kv(&t[2..]);
                d.slices.entry(number(&v, "fmt")?).or_default().push(v);
            }
            "TEXSTATE" => {
                let v = kv(&t[3..]);
                d.tex.insert(number(&v, "fmt")?, hex(string(&v, "bytes"))?);
            }
            "SAMPLER" => {
                if d.sampler.is_some() {
                    return Err("more than one sampler in the capture".into());
                }
                d.sampler = Some(hex(string(&kv(&t[3..]), "bytes"))?);
            }
            "DRAW_BEGIN" => {
                draw = t[3].into();
                d.draws.entry(draw.clone()).or_default();
            }
            "DRAW_END" => draw.clear(),
            "UNIFSTREAM" => {
                stream = string(&kv(&t[2..]), "stage").into();
                d.draws
                    .entry(draw.clone())
                    .or_default()
                    .insert(stream.clone(), vec![]);
            }
            "UNIFVAL" => {
                let v = kv(&t[4..]);
                d.draws
                    .entry(draw.clone())
                    .or_default()
                    .entry(stream.clone())
                    .or_default()
                    .push((t[3].into(), number(&v, "data")?, number(&v, "value")?));
            }
            _ => {}
        }
    }
    if d.rev.is_empty() {
        return Err(format!("no \"PGL MESA_REV\" line in {}", path.display()));
    }
    Ok(d)
}
type Dis = BTreeMap<(String, u64), Vec<(u64, String)>>;
fn disasm(path: &Path) -> R<Dis> {
    let mut out = Dis::new();
    let mut cur = None;
    let hdr = regex::Regex::new(r"^(MESA_SHADER_\w+) prog (\d+)/\d+ QPU:$").unwrap();
    let code = regex::Regex::new(r"^0x([0-9a-f]{16}) (.*)$").unwrap();
    let ws = regex::Regex::new(r"\s{2,}").unwrap();
    let sem = regex::Regex::new(r"\s+;").unwrap();
    for line in fs::read_to_string(path).map_err(err)?.lines() {
        if let Some(c) = hdr.captures(line) {
            let key = (c[1].to_string(), num(&c[2])?);
            out.insert(key.clone(), vec![]);
            cur = Some(key);
        } else if let Some(key) = &cur {
            if let Some(c) = code.captures(line) {
                out.get_mut(key).unwrap().push((
                    u64::from_str_radix(&c[1], 16).map_err(err)?,
                    ws.replace_all(&sem.replace_all(c[2].trim(), " ;"), " ")
                        .into(),
                ));
            } else {
                cur = None;
            }
        }
    }
    Ok(out)
}
type Fields = serde_json::Map<String, Value>;
type Packet = (String, Fields);
#[derive(Default)]
struct Record {
    main: Fields,
    attrs: Vec<Fields>,
}
#[derive(Default)]
struct Cl {
    bcl: Vec<Packet>,
    rcl: Vec<Packet>,
    generic: Vec<Packet>,
    records: Vec<Record>,
    buffers: BTreeMap<String, Vec<(u64, Vec<u32>)>>,
}
fn value(s: &str) -> R<Value> {
    let s = s.split("/*").next().unwrap_or("").trim();
    if s.starts_with('[') {
        return Ok(json!(["addr", s]));
    }
    if let Ok(v) = num(s) {
        return Ok(json!(v));
    }
    if let Ok(v) = s.parse::<i64>() {
        return Ok(json!(v));
    }
    Ok(json!(s.parse::<f64>().map_err(err)?))
}
fn cl_dump(path: &Path) -> R<Cl> {
    let text = fs::read_to_string(path).map_err(err)?;
    let lines: Vec<_> = text.lines().collect();
    let mut d = Cl::default();
    let mut lists: Vec<Vec<Packet>> = vec![];
    let (mut i, mut mode) = (0, 0);
    let address = regex::Regex::new(r"\[(.+)\+0x([0-9a-f]+)\]").unwrap();
    while i < lines.len() {
        let line = lines[i];
        if line.starts_with("@buffer ") {
            mode = 0;
        } else if line.starts_with("@format ctrllist") {
            lists.push(vec![]);
            mode = 1;
        } else if line.starts_with("@format binary") {
            let c = address
                .captures(line)
                .ok_or("invalid binary buffer address")?;
            let mut words = vec![];
            i += 1;
            while i < lines.len() && lines[i].starts_with("0x") {
                for w in lines[i].split_whitespace() {
                    words.push(num(w)? as u32);
                }
                i += 1;
            }
            d.buffers
                .entry(c[1].into())
                .or_default()
                .push((u64::from_str_radix(&c[2], 16).map_err(err)?, words));
            mode = 0;
            continue;
        } else if line.starts_with("@format shadrec_gl_main") {
            d.records.push(Record::default());
            mode = 2;
        } else if line.starts_with("@format shadrec_gl_attr") {
            d.records
                .last_mut()
                .ok_or("attribute without record")?
                .attrs
                .push(Fields::new());
            mode = 3;
        } else if line.starts_with('@') || line.trim().is_empty() {
            if mode == 2 || mode == 3 {
                mode = 0;
            }
        } else if mode != 0 {
            if mode >= 2 || line.starts_with("    ") {
                let (n, v) = line
                    .trim()
                    .split_once(": ")
                    .ok_or("invalid control list field")?;
                let f = match mode {
                    2 => &mut d.records.last_mut().unwrap().main,
                    3 => d.records.last_mut().unwrap().attrs.last_mut().unwrap(),
                    _ => {
                        &mut lists
                            .last_mut()
                            .unwrap()
                            .last_mut()
                            .ok_or("field without packet")?
                            .1
                    }
                };
                f.insert(n.into(), value(v)?);
            } else {
                lists
                    .last_mut()
                    .unwrap()
                    .push((line.trim().into(), Fields::new()));
            }
        }
        i += 1;
    }
    for list in lists {
        if list.iter().any(|(n, _)| n == "TILE_BINNING_MODE_CFG") {
            d.bcl = list;
        } else if list
            .iter()
            .any(|(n, _)| n == "TILE_RENDERING_MODE_CFG_COMMON")
        {
            d.rcl = list;
        } else if list.iter().any(|(n, _)| n == "BRANCH_IMPLICIT_TILE") {
            d.generic = list;
        }
    }
    if d.bcl.is_empty() || d.rcl.is_empty() || d.generic.is_empty() {
        return Err("could not find BCL/RCL/generic tile list in the CL dump".into());
    }
    Ok(d)
}
fn find_words(cl: &Cl, bytes: &[u8]) -> R<Vec<u64>> {
    let mut want: Vec<_> = bytes
        .chunks_exact(4)
        .map(|b| u32::from_le_bytes(b.try_into().unwrap()))
        .collect();
    while want.len() > 1 && want.last() == Some(&0) {
        want.pop();
    }
    let re = regex::Regex::new(r"_0x([0-9a-f]+)$").unwrap();
    let mut hits = vec![];
    for (n, chunks) in &cl.buffers {
        let c = re.captures(n).ok_or("buffer without base address")?;
        let base = u64::from_str_radix(&c[1], 16).map_err(err)?;
        for (off, words) in chunks {
            if words.len() < want.len() {
                continue;
            }
            for k in 0..=words.len() - want.len() {
                if words[k..k + want.len()] == want {
                    hits.push(base + off + 4 * k as u64);
                }
            }
        }
    }
    Ok(hits)
}
struct Decoded {
    name: String,
    val: Value,
    note: String,
    kind: String,
}
fn applies(n: roxmltree::Node) -> bool {
    n.attribute("min_ver")
        .and_then(|s| s.parse::<u32>().ok())
        .unwrap_or(0)
        <= 42
        && n.attribute("max_ver")
            .and_then(|s| s.parse::<u32>().ok())
            .unwrap_or(999)
            >= 42
}
fn decode(xml: &roxmltree::Document, name: &str, bytes: &[u8]) -> R<Vec<Decoded>> {
    let s = xml
        .descendants()
        .find(|n| n.has_tag_name("struct") && n.attribute("name") == Some(name) && applies(*n))
        .ok_or_else(|| format!("struct {name} not in v3d_packet.xml for V3D 42"))?;
    let mut fields = vec![];
    for f in s.descendants().filter(|n| n.has_tag_name("field")) {
        let st = f.attribute("start").ok_or("field start missing")?;
        let start = if let Some(b) = st.strip_suffix('b') {
            num(b)? * 8
        } else {
            num(st)?
        };
        let size = num(f.attribute("size").ok_or("field size missing")?)?;
        if size > 64 {
            return Err("XML field wider than 64 bits".into());
        }
        fields.push((f, start, size));
    }
    let mut out = vec![];
    for (f, start, size) in &fields {
        let name = f.attribute("name").unwrap_or("");
        let kind = f.attribute("type").unwrap_or("");
        let mut raw = 0u64;
        for bit in 0..*size {
            let at = start + bit;
            if let Some(b) = bytes.get((at / 8) as usize) {
                raw |= (((b >> (at % 8)) & 1) as u64) << bit;
            }
        }
        if kind == "address" {
            for (other, os, oz) in &fields {
                if other.attribute("name") != Some(name) && start <= os && *os < start + size {
                    let mask = if *oz == 64 {
                        u64::MAX
                    } else {
                        (1u64 << oz) - 1
                    };
                    raw &= !(mask << (*os - start));
                }
            }
        }
        let mut val = json!(raw);
        let mut note = String::new();
        let fixed = regex::Regex::new(r"^([us])(\d+)\.(\d+)$").unwrap();
        if let Some(c) = fixed.captures(kind) {
            let mut signed = raw as i128;
            if &c[1] == "s" && raw & (1u64 << (size - 1)) != 0 {
                signed -= 1i128 << size;
            }
            val = json!(signed as f64 / 2f64.powi(c[3].parse().map_err(err)?));
        } else {
            let en = xml.descendants().find(|n| {
                n.has_tag_name("enum") && n.attribute("name") == Some(kind) && applies(*n)
            });
            let source = en.unwrap_or(*f);
            if let Some(v) = source.descendants().find(|n| {
                n.has_tag_name("value")
                    && n.attribute("value").and_then(|s| num(s).ok()) == Some(raw)
            }) {
                note = v.attribute("name").unwrap_or("").into();
            } else if en.is_some() {
                note = "?".into();
            }
        }
        if f.attribute("minus_one") == Some("true") {
            val = json!(raw + 1);
        }
        out.push(Decoded {
            name: name.into(),
            val,
            note,
            kind: kind.into(),
        });
    }
    Ok(out)
}
fn general(f: f64) -> String {
    if f == 0.0 {
        return if f.is_sign_negative() {
            "-0".into()
        } else {
            "0".into()
        };
    }
    if !f.is_finite() {
        return f.to_string().to_lowercase();
    }
    let exp = f.abs().log10().floor() as i32;
    if exp < -4 || exp >= 6 {
        let s = format!("{f:.5e}");
        let (mant, e) = s.split_once('e').unwrap();
        let mant = mant.trim_end_matches('0').trim_end_matches('.');
        let e = e.parse::<i32>().unwrap();
        format!(
            "{mant}e{}{e:02}",
            if e < 0 { "-" } else { "+" },
            e = e.abs()
        )
    } else {
        let s = format!("{f:.digits$}", digits = (5 - exp).max(0) as usize);
        if s.contains('.') {
            s.trim_end_matches('0').trim_end_matches('.').into()
        } else {
            s
        }
    }
}
fn scalar(v: &Value) -> String {
    if v.is_f64() {
        general(v.as_f64().unwrap())
    } else {
        crate::pyjson::pystr(v)
    }
}
fn fmt_packet(n: &str, f: &Fields) -> String {
    let parts = f
        .iter()
        .filter(|(_, v)| !v.is_array())
        .map(|(k, v)| format!("{}={}", safe(k), scalar(v)))
        .collect::<Vec<_>>();
    if f.is_empty() {
        n.into()
    } else {
        format!("{n} {}", parts.join(", "))
    }
}
fn fmt_dec(fields: &[Decoded]) -> Vec<String> {
    fields
        .iter()
        .filter(|f| f.name != "Pad")
        .map(|f| {
            let shown = if f.val.is_f64() {
                general(f.val.as_f64().unwrap())
            } else if f.kind == "address" {
                format!("0x{:08x}", f.val.as_u64().unwrap_or(0))
            } else {
                scalar(&f.val)
            };
            format!(
                "{} = {shown}{}",
                safe(&f.name),
                if f.note.is_empty() {
                    String::new()
                } else {
                    format!(" ({})", f.note)
                }
            )
        })
        .collect()
}
fn initializer(fields: &Fields, indent: &str, attr: bool) -> Vec<String> {
    fields
        .iter()
        .map(|(name, v)| {
            if v.is_array() {
                return format!("{indent}/* .{}: address, filled in by pgl */", safe(name));
            }
            let mut c = if v.is_f64() {
                crate::pyjson::pyrepr(v) + "f"
            } else {
                scalar(v)
            };
            if attr && name == "Vec size" && *v == 4 {
                c = "0 /* vec4: 4 is encoded as 0 in this 2-bit field */".into();
            }
            if attr && name == "Maximum Index" {
                c +=
                    " /* PER DRAW: vertex buffer size / stride (v3dv: c_vb->size / attr.stride) */";
            }
            format!("{indent}.{} = {c},", safe(name))
        })
        .collect()
}
fn expected(name: &str, data: u64, tex: u64, sampler: u64) -> R<u64> {
    Ok(match name {
        "QUNIFORM_CONSTANT" => data,
        "QUNIFORM_VIEWPORT_X_SCALE" => (40960f32).to_bits() as u64,
        "QUNIFORM_VIEWPORT_Y_SCALE" => (30720f32).to_bits() as u64,
        "QUNIFORM_VIEWPORT_Z_SCALE" => 1f32.to_bits() as u64,
        "QUNIFORM_VIEWPORT_Z_OFFSET" => 0,
        "QUNIFORM_TMU_CONFIG_P0" => tex + (data & 0xffffff),
        "QUNIFORM_TMU_CONFIG_P1" => sampler + (data & 0xffffff),
        _ => return Err(format!("no formula for {name}")),
    })
}
fn notes(
    md: &Mesa,
    cl: &Cl,
    tex_dec: &[Decoded],
    samp_dec: &[Decoded],
    slices: &[Value],
    image: &Value,
    tex: u64,
    samp: u64,
    base: u64,
    ts: &[u8],
    draws: &[Vec<Packet>],
    tail: &[Packet],
) -> R<Vec<String>> {
    let mut dynamic: BTreeMap<u64, Vec<String>> = BTreeMap::new();
    dynamic.insert(47,vec![format!("   Captured: texture state @0x{tex:08x}, sampler state @0x{samp:08x} (= +32: v3dvx_descriptor_set.c")]);
    dynamic.insert(
        49,
        vec![format!(
            "   cl_aligned_packet_length(TEXTURE_SHADER_STATE, 32)); P0 = 0x{:08x}, P1 = 0x{:08x}.",
            tex + 15,
            samp + 5
        )],
    );
    dynamic.insert(
        52,
        vec![format!(
            "   pack_texture_shader_state_helper(); {} bytes packed, V3D42_TEXTURE_SHADER_STATE):",
            ts.len()
        )],
    );
    dynamic.insert(
        53,
        fmt_dec(tex_dec)
            .iter()
            .map(|s| format!("     {s}"))
            .collect(),
    );
    dynamic.insert(54, vec![format!("   raw: {}", hexstr(ts))]);
    dynamic.insert(61,vec![format!("   Here base = 0x{base:08x}. level_0_is_strictly_uif / level_0_xor_enable / level_0_ub_pad")]);
    dynamic.insert(
        85,
        vec![format!(
            "   Captured (image plane size {}, alignment {}; level 0 at base):",
            number(image, "plane_size")?,
            number(image, "alignment")?
        )],
    );
    let mut rows = vec![];
    let tiling = [
        "RASTER",
        "LINEARTILE",
        "UBLINEAR_1_COLUMN",
        "UBLINEAR_2_COLUMN",
        "UIF_NO_XOR",
        "UIF_XOR",
    ];
    for s in slices {
        let size = format!("{}x{}", number(s, "width")?, number(s, "height")?);
        let t = tiling
            .get(number(s, "tiling")? as usize)
            .ok_or("unknown tiling enum")?;
        rows.push(format!(
            "     {:<5}  {size:<5}  {t:<17}  {:6}  {:6}  {:8}  {:5}  {}",
            number(s, "level")?,
            number(s, "offset")?,
            number(s, "stride")?,
            number(s, "padded_height")?,
            number(s, "size")?,
            number(s, "ub_pad")?
        ));
    }
    dynamic.insert(87, rows);
    dynamic.insert(
        94,
        fmt_dec(samp_dec)
            .iter()
            .map(|s| format!("     {s}"))
            .collect(),
    );
    dynamic.insert(
        95,
        vec![format!("   raw: {}", hexstr(md.sampler.as_ref().unwrap()))],
    );
    dynamic.insert(
        103,
        draws[0]
            .iter()
            .map(|(n, f)| format!("     {}", fmt_packet(n, f)))
            .collect(),
    );
    let mut rows = vec![];
    for (i, name) in ["TEX_ATEST", "COLOR", "TEX_BLEND"].iter().enumerate() {
        rows.push(format!("   {name} draw re-emits only:"));
        rows.extend(
            draws[i + 1]
                .iter()
                .map(|(n, f)| format!("     {}", fmt_packet(n, f))),
        );
    }
    dynamic.insert(104, rows);
    dynamic.insert(
        105,
        vec![format!(
            "   then: {}",
            tail.iter()
                .map(|(n, _)| n.as_str())
                .collect::<Vec<_>>()
                .join(", ")
        )],
    );
    let mut rows = vec![];
    for name in [
        "TILE_RENDERING_MODE_CFG_COMMON",
        "TILE_RENDERING_MODE_CFG_ZS_CLEAR_VALUES",
    ] {
        let f = cl
            .rcl
            .iter()
            .find(|(n, _)| n == name)
            .map(|(_, f)| f)
            .ok_or("missing RCL packet")?;
        rows.push(format!("     {}", fmt_packet(name, f)));
    }
    dynamic.insert(181, rows);
    let empty = Fields::new();
    let clear = cl
        .rcl
        .iter()
        .find(|(n, _)| n == "CLEAR")
        .map(|(_, f)| f)
        .unwrap_or(&empty);
    dynamic.insert(183, vec![format!("     {}", fmt_packet("CLEAR", clear))]);
    dynamic.insert(
        195,
        cl.generic
            .iter()
            .map(|(n, f)| format!("     {}", fmt_packet(n, f)))
            .collect(),
    );
    let text: Value = serde_json::from_str(include_str!("shader_text.json")).unwrap();
    let mut out = vec![];
    for line in text["notes"].as_array().unwrap() {
        if let Some(s) = line["text"].as_str() {
            out.push(s.into());
        } else {
            let id = line["dynamic"].as_u64().unwrap();
            let lines = dynamic
                .get(&id)
                .ok_or_else(|| format!("unknown notes block {id}"))?;
            out.extend(lines.iter().map(|s| {
                if s.is_empty() {
                    "//".into()
                } else {
                    format!("// {s}")
                }
            }));
        }
    }
    Ok(out)
}
pub fn generate(dir: &Path, xml_path: &Path, out: &Path) -> R<()> {
    let md = mesa(&dir.join("pgl_mesa_dump.txt"))?;
    let dis = disasm(&dir.join("pgl_v3dv_shaders_dump.txt"))?;
    let cl = cl_dump(&dir.join("pgl_v3dv_cl_dump.txt"))?;
    let xml = fs::read_to_string(xml_path).map_err(err)?;
    let xml = roxmltree::Document::parse(&xml).map_err(err)?;
    let mut used = BTreeSet::new();
    for v in VARIANTS {
        let p = md
            .pipelines
            .get(v)
            .ok_or_else(|| format!("pipeline {v}: missing compiled stages in pgl_mesa_dump.txt"))?;
        for (_, stage) in STAGES {
            let s = p.get(stage).ok_or_else(|| {
                format!("pipeline {v}: missing compiled stages in pgl_mesa_dump.txt")
            })?;
            for (name, _) in &s.unif {
                if !UNIF.iter().any(|(n, _, _)| name == n) {
                    return Err(format!(
                        "{v} {stage} uses uniform type {name} which pgl does not map"
                    ));
                }
                used.insert(name.clone());
            }
        }
    }
    let ts = md
        .tex
        .get(&37)
        .ok_or("texture/sampler state of the RGBA8 texture missing")?;
    let sampler = md
        .sampler
        .as_ref()
        .ok_or("texture/sampler state of the RGBA8 texture missing")?;
    let hits = find_words(&cl, ts.get(..16).ok_or("short texture state")?)?;
    if hits.len() != 1 {
        return Err(format!(
            "could not locate the texture state in the dumped BOs ({})",
            crate::pyjson::pyrepr(&json!(hits))
        ));
    }
    let tex = hits[0];
    let hits = find_words(&cl, sampler.get(..24).ok_or("short sampler state")?)?;
    let near: Vec<_> = hits
        .iter()
        .filter(|h| tex < **h && **h < tex + 64)
        .collect();
    if near.len() != 1 {
        return Err(format!(
            "could not locate the sampler state next to the texture state ({})",
            crate::pyjson::pyrepr(&json!(hits))
        ));
    }
    let samp = *near[0];
    let tex_dec = decode(&xml, "Texture Shader State", ts)?;
    let samp_dec = decode(&xml, "Sampler State", sampler)?;
    let mut slices = md.slices.get(&37).ok_or("RGBA8 slices missing")?.clone();
    slices.sort_by_key(|s| number(s, "level").unwrap_or(0));
    let image = md.images.get(&37).ok_or("RGBA8 image missing")?;
    let base = u32::from_le_bytes(
        ts.get(..4)
            .ok_or("short texture state")?
            .try_into()
            .unwrap(),
    ) as u64
        & !0x3f;
    for draw in ["TEX", "TEX_ATEST", "COLOR", "TEX_BLEND"] {
        let variant = if draw == "TEX_BLEND" { "TEX" } else { draw };
        let streams = md.draws.get(draw).ok_or("missing draw uniforms")?;
        for (_, stage) in STAGES {
            let want = &md.pipelines[variant][stage].unif;
            let got = streams.get(stage).ok_or("missing stage uniform stream")?;
            if want.len() != got.len()
                || want
                    .iter()
                    .zip(got)
                    .any(|((n, d), (gn, gd, _))| n != gn || d != gd)
            {
                return Err(format!(
                    "draw {draw} {stage}: uniform stream does not follow the description list"
                ));
            }
            for (n, d, val) in got {
                let e = expected(n, *d, tex, samp)?;
                if e != *val {
                    return Err(format!("draw {draw} {stage}: {n} data 0x{d:x}: v3dv wrote 0x{val:08x}, formula gives 0x{e:08x}"));
                }
            }
        }
    }
    let (mut draws, mut tail, mut started) = (vec![], vec![], false);
    for (n, f) in &cl.bcl {
        if n == "START_TILE_BINNING" {
            started = true;
            continue;
        }
        if !started {
            continue;
        }
        tail.push((n.clone(), f.clone()));
        if n == "VERTEX_ARRAY_PRIMS" {
            draws.push(std::mem::take(&mut tail));
        }
    }
    if draws.len() != 4 || cl.records.len() != 4 {
        return Err(format!(
            "expected 4 draws/records in the CL dump, got {}/{}",
            draws.len(),
            cl.records.len()
        ));
    }
    for (i, (pk, rec)) in draws.iter().zip(&cl.records).enumerate() {
        let gl: Vec<_> = pk.iter().filter(|(n, _)| n == "GL_SHADER").collect();
        if gl.len() != 1
            || gl[0]
                .1
                .get("number of attribute arrays")
                .and_then(Value::as_u64)
                != Some(rec.attrs.len() as u64)
        {
            return Err(format!(
                "draw {i}: GL_SHADER attribute count does not match its record"
            ));
        }
    }
    let strip = |f: &Fields| {
        f.iter()
            .filter(|(_, v)| !v.is_array())
            .map(|(k, v)| (k.clone(), v.clone()))
            .collect::<Fields>()
    };
    if strip(&cl.records[3].main) != strip(&cl.records[0].main) {
        return Err("TEX_BLEND shader record differs from TEX".into());
    }
    for (i, v) in VARIANTS.iter().enumerate() {
        let r = &cl.records[i].main;
        let fs = &md.pipelines[*v]["MESA_SHADER_FRAGMENT"].fs;
        if r.get("Number of varyings in Fragment Shader")
            .and_then(Value::as_u64)
            != Some(number(fs, "num_inputs")?)
        {
            return Err(format!("{v}: varyings count mismatch"));
        }
        if r.get("Fragment shader does Z writes")
            .and_then(Value::as_u64)
            != Some(number(fs, "writes_z")?)
        {
            return Err(format!("{v}: writes_z mismatch"));
        }
    }
    let text: Value = serde_json::from_str(include_str!("shader_text.json")).unwrap();
    let mut o: Vec<String> = text["prefix"]
        .as_array()
        .unwrap()
        .iter()
        .map(|v| v.as_str().unwrap().replace("{rev}", &md.rev))
        .collect();
    o.extend(notes(
        &md, &cl, &tex_dec, &samp_dec, &slices, image, tex, samp, base, ts, &draws, &tail,
    )?);
    o.extend(
        [
            "",
            "#ifndef PGL_SHADERS_H",
            "#define PGL_SHADERS_H",
            "",
            "#include <stdint.h>",
            "#include \"v3d42_pack.h\"",
            "",
            "// Uniform stream entry types (the subset of Mesa's enum quniform_contents these",
            "// shaders use). Each shader stage reads its uniforms strictly in array order; build",
            "// one 32-bit word per entry (see the notes above for every formula).",
            "enum pgl_uniform_type {",
        ]
        .map(str::to_string),
    );
    for (n, p, c) in UNIF {
        if used.contains(n) {
            o.push(format!("    {:20} // {n}: {c}", format!("{p},")));
        }
    }
    o.extend(
        [
            "};",
            "",
            "struct pgl_uniform {",
            "    uint32_t type;   // enum pgl_uniform_type",
            "    uint32_t data;",
            "};",
            "",
            "// P0/P1 \"data\": low 24 bits are config bits OR-ed into the state address; the top",
            "// 8 bits are Mesa's texture/sampler unit index (v3d_unit_data_create()), not sent.",
            "#define PGL_U_DATA_BITS(d)  ((d) & 0xffffffu)",
            "",
        ]
        .map(str::to_string),
    );
    let mut names: BTreeMap<(String, String, String), (String, usize)> = BTreeMap::new();
    let address = regex::Regex::new(r"\+0x([0-9a-f]+)\]").unwrap();
    for (vi, v) in VARIANTS.iter().enumerate() {
        let lv = v.to_lowercase();
        let p = &md.pipelines[*v];
        let vs_src = if *v == "COLOR" {
            "pgl_color.vert"
        } else {
            "pgl_tex.vert"
        };
        let fs_src = match *v {
            "COLOR" => "pgl_color.frag",
            "TEX_ATEST" => "pgl_tex_atest.frag",
            _ => "pgl_tex.frag",
        };
        o.push(format!("// {}", "=".repeat(76)));
        o.push(format!("// Variant {v} ({vs_src} + {fs_src})"));
        o.push(format!("// {}", "=".repeat(76)));
        for (short, stage) in STAGES {
            let s = &p[stage];
            let texts = dis
                .get(&(stage.into(), s.prog))
                .ok_or_else(|| format!("no disassembly for {stage} prog {}", s.prog))?;
            if texts.iter().map(|(q, _)| *q).collect::<Vec<_>>() != s.qpu {
                return Err(format!(
                    "{v} {stage}: QPU words from the patch differ from V3D_DEBUG=qpu disassembly"
                ));
            }
            let arr = format!("pgl_{lv}_{short}_code");
            names.insert(
                (v.to_string(), short.into(), "code".into()),
                (arr.clone(), s.qpu.len()),
            );
            let extra = if short == "fs" {
                format!(
                    ", num_inputs {}, writes_z {} (from_fep {}), disable_ez {}, uses_center_w {}",
                    string(&s.fs, "num_inputs"),
                    string(&s.fs, "writes_z"),
                    string(&s.fs, "writes_z_from_fep"),
                    string(&s.fs, "disable_ez"),
                    string(&s.fs, "uses_center_w")
                )
            } else {
                format!(
                    ", vpm_input_size {}, vpm_output_size {}",
                    string(&s.vs, "vpm_input_size"),
                    string(&s.vs, "vpm_output_size")
                )
            };
            o.push(format!(
                "// {}: Mesa {stage} prog {}, threads {}, single_seg {}{extra}",
                short.to_uppercase(),
                s.prog,
                string(&s.pd, "threads"),
                string(&s.pd, "single_seg")
            ));
            o.push(format!("static const uint64_t {arr}[{}] = {{", s.qpu.len()));
            for (q, t) in texts {
                o.push(format!("    0x{q:016x}ull,  // {t}"));
            }
            o.extend(["};".into(), "".into()]);
        }
        for (short, stage) in STAGES {
            let s = &p[stage];
            let arr = format!("pgl_{lv}_{short}_unif");
            names.insert(
                (v.to_string(), short.into(), "unif".into()),
                (
                    if s.unif.is_empty() {
                        "0".into()
                    } else {
                        arr.clone()
                    },
                    s.unif.len(),
                ),
            );
            if s.unif.is_empty() {
                o.push(format!("// {} reads no uniforms", short.to_uppercase()));
                o.push("".into());
                continue;
            }
            o.push(format!(
                "static const struct pgl_uniform {arr}[{}] = {{",
                s.unif.len()
            ));
            for (k, (n, d)) in s.unif.iter().enumerate() {
                let note = match n.as_str() {
                    "QUNIFORM_CONSTANT" => {
                        if *d == 0xffffff84 {
                            "constant 0xffffff84: TLB config word for the FEP Z write (tlbu)".into()
                        } else if *d > 0xffff {
                            format!(
                                "constant 0x{d:08x} ({})",
                                general(f32::from_bits(*d as u32) as f64)
                            )
                        } else {
                            format!("constant {d}")
                        }
                    }
                    "QUNIFORM_TMU_CONFIG_P0" | "QUNIFORM_TMU_CONFIG_P1" => {
                        format!("{n} unit {}, bits 0x{:x}", d >> 24, d & 0xffffff)
                    }
                    _ => n.clone(),
                };
                let p = UNIF.iter().find(|(name, _, _)| n == name).unwrap().1;
                o.push(format!(
                    "    {{ {:18} 0x{d:08x} }},  // [{k}] {note}",
                    format!("{p},")
                ));
            }
            o.extend(["};".into(), "".into()]);
        }
        let rec = &cl.records[vi];
        o.extend([
            "// GL_SHADER_STATE_RECORD exactly as v3dv packed it for this pipeline (addresses"
                .into(),
            "// left out: default attribute values, code and uniform stream addresses).".into(),
            format!("static const struct V3D42_GL_SHADER_STATE_RECORD pgl_{lv}_shader_record = {{"),
        ]);
        o.extend(initializer(&rec.main, "    ", false));
        o.extend(["};".into(), "".into()]);
        let mut offs = vec![];
        let mut first = None;
        for a in &rec.attrs {
            let addr = a["Address"][1]
                .as_str()
                .ok_or("attribute address missing")?;
            let c = address.captures(addr).ok_or("invalid attribute address")?;
            let off = u64::from_str_radix(&c[1], 16).map_err(err)?;
            let base = *first.get_or_insert(off);
            offs.push(off.checked_sub(base).ok_or("negative attribute offset")?);
        }
        o.extend(["// GL_SHADER_STATE_ATTRIBUTE_RECORDs, in order (GL_SHADER_STATE \"number of".into(),format!("// attribute arrays\" = {}). .address = vertex buffer address + pgl_{lv}_attr_offset[i].",rec.attrs.len()),format!("static const struct V3D42_GL_SHADER_STATE_ATTRIBUTE_RECORD pgl_{lv}_attrs[{}] = {{",rec.attrs.len())]);
        for a in &rec.attrs {
            o.push("    {".into());
            o.extend(initializer(a, "        ", true));
            o.push("    },".into());
        }
        o.push("};".into());
        o.push(format!(
            "static const uint32_t pgl_{lv}_attr_offset[{}] = {{ {} }};",
            offs.len(),
            offs.iter()
                .map(u64::to_string)
                .collect::<Vec<_>>()
                .join(", ")
        ));
        o.push("".into());
    }
    o.push("enum pgl_variant {".into());
    for v in VARIANTS {
        o.push(format!("    PGL_VARIANT_{v},"));
    }
    o.extend(["    PGL_NUM_VARIANTS","};","","struct pgl_shader_variant {","    const char *name;","    const uint64_t *vs_code, *cs_code, *fs_code;          // CS = binning (coordinate) shader","    uint32_t vs_len, cs_len, fs_len;                      // in 64-bit instructions","    const struct pgl_uniform *vs_unif, *cs_unif, *fs_unif;","    uint32_t vs_unif_count, cs_unif_count, fs_unif_count;","    const struct V3D42_GL_SHADER_STATE_RECORD *record;","    const struct V3D42_GL_SHADER_STATE_ATTRIBUTE_RECORD *attrs;","    const uint32_t *attr_offset;","    uint32_t num_attrs;","};","","static const struct pgl_shader_variant pgl_variants[PGL_NUM_VARIANTS] = {"].map(str::to_string));
    for (vi, v) in VARIANTS.iter().enumerate() {
        let lv = v.to_lowercase();
        let g = |stage: &str, kind: &str| &names[&(v.to_string(), stage.into(), kind.into())];
        o.push(format!("    [PGL_VARIANT_{v}] = {{"));
        o.push(format!("        .name = \"{v}\","));
        for kind in ["code", "unif"] {
            if kind == "unif" {
                continue;
            }
            o.push(format!(
                "        .vs_code = {}, .cs_code = {}, .fs_code = {},",
                g("vs", kind).0,
                g("cs", kind).0,
                g("fs", kind).0
            ));
            o.push(format!(
                "        .vs_len = {}, .cs_len = {}, .fs_len = {},",
                g("vs", kind).1,
                g("cs", kind).1,
                g("fs", kind).1
            ));
        }
        o.push(format!(
            "        .vs_unif = {}, .cs_unif = {}, .fs_unif = {},",
            g("vs", "unif").0,
            g("cs", "unif").0,
            g("fs", "unif").0
        ));
        o.push(format!(
            "        .vs_unif_count = {}, .cs_unif_count = {}, .fs_unif_count = {},",
            g("vs", "unif").1,
            g("cs", "unif").1,
            g("fs", "unif").1
        ));
        o.push(format!("        .record = &pgl_{lv}_shader_record,"));
        o.push(format!("        .attrs = pgl_{lv}_attrs, .attr_offset = pgl_{lv}_attr_offset, .num_attrs = {},",cl.records[vi].attrs.len()));
        o.push("    },".into());
    }
    o.extend(["};".into(), "".into(), "#endif".into(), "".into()]);
    fs::write(out, o.join("\n")).map_err(err)?;
    println!("wrote {}", out.display());
    Ok(())
}
pub fn main(args: &[String]) -> i32 {
    if !args.is_empty() {
        eprintln!("pin: error: unrecognized arguments: {}", args.join(" "));
        return 2;
    }
    let run = (|| -> R<()> {
        let sdk = crate::project::sdk()?;
        let dir = sdk.join("tools").join("shaders").join("pgl");
        generate(
            &dir,
            &dir.join("v3d_packet.xml"),
            &sdk.join("runtime").join("v3d").join("pgl_shaders.h"),
        )
    })();
    match run {
        Ok(()) => 0,
        Err(e) => {
            eprintln!("gen_pgl_shaders.py: {e}");
            1
        }
    }
}
