// SPDX-License-Identifier: MIT
//! Native ABI guard. Clang remains the authority for the AArch64 layout.
use regex::Regex;
use serde_json::{json, Map, Value};
use std::{
    fs,
    path::{Path, PathBuf},
    process::Command,
};

fn re(s: &str) -> Regex {
    Regex::new(s).expect("constant regex")
}
fn text(p: &Path) -> Result<String, String> {
    fs::read_to_string(p).map_err(|e| format!("{}: {e}", p.display()))
}
fn sdk() -> PathBuf {
    std::env::var_os("ABI_CHECK_SDK")
        .map(PathBuf::from)
        .or_else(crate::ctl::sdk_root)
        .unwrap_or_else(|| PathBuf::from("."))
}
fn header(sdk: &Path) -> PathBuf {
    sdk.join("include/pinstant/pin_abi.h")
}
fn version_errors(sdk: &Path) -> Result<Vec<String>, String> {
    let ver = match fs::read_to_string(sdk.join("VERSION")) {
        Ok(v) => v.trim().to_string(),
        Err(_) => return Ok(vec!["no VERSION file".into()]),
    };
    let expr = re(r"^(\d+)\.(\d+)\.(\d+)(?:-rc(\d+))?$");
    let m = match expr.captures(&ver) {
        Some(m) => m,
        None => {
            return Ok(vec![format!(
                "VERSION \"{ver}\" is not MAJOR.MINOR.PATCH or MAJOR.MINOR.PATCH-rcN"
            )])
        }
    };
    let hdr = text(&header(sdk))?;
    let status = re(r"(?s)ABI v\d+ status:(.*?)\n \*\s*\n")
        .captures(&hdr)
        .map(|m| m[1].to_string())
        .unwrap_or_default();
    let draft = status.contains("DRAFT");
    let rc = re(r"\brc(\d+)")
        .captures_iter(&status)
        .filter_map(|m| m[1].parse::<u64>().ok())
        .max();
    let given_rc = m.get(4).map(|x| x.as_str());
    let mut errors = vec![];
    if draft && rc.is_none() {
        errors.push("pin_abi.h: \"ABI v1 status: DRAFT\" names no rc".into());
    } else if draft && given_rc.is_none() {
        let rc = rc.unwrap();
        errors.push(format!(
            "VERSION \"{ver}\" has no -rc{rc} but the ABI is a draft at rc{rc} (pin_abi.h)"
        ));
    } else if draft && given_rc.and_then(|s| s.parse::<u64>().ok()) != rc {
        errors.push(format!("VERSION \"{ver}\" says rc{} but the ABI status in pin_abi.h is at rc{}: bump VERSION and pin_version.h together with the ABI rc", given_rc.unwrap_or(""),rc.unwrap()));
    } else if !draft && given_rc.is_some() {
        errors.push(format!(
            "VERSION \"{ver}\" is an -rc but the ABI in pin_abi.h is no longer a draft"
        ));
    }
    let pv = match fs::read_to_string(sdk.join("include/pinstant/pin_version.h")) {
        Ok(v) => v,
        Err(_) => {
            errors.push("no include/pinstant/pin_version.h".into());
            return Ok(errors);
        }
    };
    for (name, want) in [
        ("PIN_SDK_VERSION", ver.as_str()),
        ("PIN_SDK_VERSION_MAJOR", &m[1]),
        ("PIN_SDK_VERSION_MINOR", &m[2]),
        ("PIN_SDK_VERSION_PATCH", &m[3]),
        ("PIN_SDK_VERSION_RC", given_rc.unwrap_or("0")),
    ] {
        let expr = re(&format!("#define\\s+{name}\\s+\"?([^\"\\s]*)"));
        let got = expr.captures(&pv).map(|m| m[1].to_string());
        if got.as_deref() != Some(want) {
            errors.push(format!(
                "pin_version.h: {name} is {}, VERSION says {want}",
                got.as_deref().unwrap_or("None")
            ));
        }
    }
    if ver.len() > 15 {
        errors.push(format!(
            "VERSION \"{ver}\" is longer than the 15 characters of the ELF note"
        ));
    }
    Ok(errors)
}
fn report_version(sdk: &Path) -> Result<i32, String> {
    let errors = version_errors(sdk)?;
    for e in &errors {
        println!("abi_check: version: ERROR: {e}");
    }
    if errors.is_empty() {
        println!(
            "abi_check: version: OK ({})",
            text(&sdk.join("VERSION"))?.trim()
        );
    }
    Ok(if errors.is_empty() { 0 } else { 1 })
}
fn clang() -> String {
    if let Some(dir) = std::env::var_os("PIN_LLVM") {
        return PathBuf::from(dir)
            .join(if cfg!(windows) { "clang.exe" } else { "clang" })
            .to_string_lossy()
            .into();
    }
    "clang".into()
}
pub fn current(sdk: &Path) -> Result<Value, String> {
    let hdr = text(&header(sdk))?;
    let mut names: Vec<String> = re(r"(?m)^struct\s+(pin_\w+)\s*\{")
        .captures_iter(&hdr)
        .map(|m| m[1].into())
        .collect();
    names.sort();
    names.dedup();
    let dir = tempfile::tempdir().map_err(|e| e.to_string())?;
    let file = dir.path().join("abi.c");
    let mut source = "#include <pinstant/pin_abi.h>\n".to_string();
    for (i, n) in names.iter().enumerate() {
        source += &format!("char _s{i}[sizeof(struct {n})];\n");
    }
    fs::write(&file, source).map_err(|e| e.to_string())?;
    let compile = |extra: &[&str]| -> Result<std::process::Output, String> {
        Command::new(clang())
            .args(["--target=aarch64-none-elf", "-ffreestanding", "-I"])
            .arg(sdk.join("include"))
            .args(extra)
            .arg(&file)
            .output()
            .map_err(|_| "abi_check: clang not found (pin doctor)".into())
    };
    let layout = compile(&["-fsyntax-only", "-Xclang", "-fdump-record-layouts"])?;
    if !layout.status.success() {
        return Err(format!(
            "abi_check: pin_abi.h does not compile:\n{}",
            String::from_utf8_lossy(&layout.stderr)
        ));
    }
    let mut structs = Map::new();
    for block in String::from_utf8_lossy(&layout.stdout)
        .split("*** Dumping AST Record Layout")
        .skip(1)
    {
        let lines: Vec<&str> = block.trim().lines().filter(|l| l.contains('|')).collect();
        if lines.is_empty() {
            continue;
        }
        let name = match re(r"^\s*0 \| struct (\w+)$").captures(lines[0]) {
            Some(m) => m[1].to_string(),
            None => continue,
        };
        if !names.contains(&name) {
            continue;
        }
        let (mut fields, mut size, mut align) = (vec![], None, None);
        for l in &lines[1..] {
            let (off, rest) = l.split_once('|').unwrap();
            if let Some(m) = re(r"\[sizeof=(\d+), align=(\d+)").captures(rest) {
                size = m[1].parse::<u64>().ok();
                align = m[2].parse::<u64>().ok();
                continue;
            }
            if !rest.starts_with("   ") || rest.starts_with("     ") {
                continue;
            }
            if let Some(m) = re(r"^(.*?)\s*(\w+)$").captures(rest.trim()) {
                fields.push(json!([
                    off.trim().parse::<u64>().map_err(|e| e.to_string())?,
                    m[1].trim(),
                    &m[2]
                ]));
            }
        }
        structs.insert(name, json!({"size":size,"align":align,"fields":fields}));
    }
    let macros = compile(&["-E", "-dM"])?;
    if !macros.status.success() {
        return Err(String::from_utf8_lossy(&macros.stderr).into());
    }
    let mut values = Map::new();
    for l in String::from_utf8_lossy(&macros.stdout).lines() {
        if let Some(m) = re(r"^#define (PIN_\w+) (.*)$").captures(l) {
            if &m[1] != "PIN_ABI_MINOR" {
                values.insert(
                    m[1].into(),
                    json!(m[2].split_whitespace().collect::<Vec<_>>().join(" ")),
                );
            }
        }
    }
    let number = |key: &str| -> Result<u64, String> {
        re(&format!("#define\\s+{key}\\s+(\\d+)"))
            .captures(&hdr)
            .ok_or_else(|| format!("missing {key}"))?[1]
            .parse()
            .map_err(|e: std::num::ParseIntError| e.to_string())
    };
    Ok(
        json!({"major":number("PIN_ABI_MAJOR")?,"minor":number("PIN_ABI_MINOR")?,"target":"aarch64-none-elf","structs":structs,"macros":values}),
    )
}
fn reserved(s: &Value) -> bool {
    s.as_str()
        .map(|s| s.starts_with("_reserved") || s.starts_with("_pad"))
        .unwrap_or(false)
}
pub fn compare(old: &Value, new: &Value) -> Vec<String> {
    let show = crate::pyjson::pystr;
    if new["major"] != old["major"] {
        return vec![format!("PIN_ABI_MAJOR changed {} -> {}: a new major needs its own header generation (the kernel keeps serving the old one); snapshot it separately",show(&old["major"]),show(&new["major"]))];
    }
    let mut errors = vec![];
    if new["minor"].as_u64() < old["minor"].as_u64() {
        errors.push(format!(
            "PIN_ABI_MINOR went down ({} -> {})",
            show(&old["minor"]),
            show(&new["minor"])
        ));
    }
    if let Some(structs) = old["structs"].as_object() {
        for (name, o) in structs {
            let n = &new["structs"][name];
            if n.is_null() {
                errors.push(format!("struct {name}: removed"));
                continue;
            }
            if name == "pin_abi" {
                if n["size"].as_u64() < o["size"].as_u64() {
                    errors.push(format!(
                        "struct {name}: shrank {} -> {}",
                        show(&o["size"]),
                        show(&n["size"])
                    ));
                }
            } else if n["size"] != o["size"] || n["align"] != o["align"] {
                errors.push(format!(
                    "struct {name}: size/align {}/{} -> {}/{}",
                    show(&o["size"]),
                    show(&o["align"]),
                    show(&n["size"]),
                    show(&n["align"])
                ));
            }
            let empty = vec![];
            let of = o["fields"].as_array().unwrap_or(&empty);
            let nf = n["fields"].as_array().unwrap_or(&empty);
            for f in of {
                if reserved(&f[2]) {
                    continue;
                }
                match nf.iter().find(|n| n[2] == f[2]) {
                    None => errors.push(format!(
                        "struct {name}: field {} removed or renamed",
                        show(&f[2])
                    )),
                    Some(n) if n[0] != f[0] || n[1] != f[1] => errors.push(format!(
                        "struct {name}.{}: {} @{} -> {} @{}",
                        show(&f[2]),
                        show(&f[1]),
                        show(&f[0]),
                        show(&n[1]),
                        show(&n[0])
                    )),
                    _ => {}
                }
            }
            for f in nf {
                if reserved(&f[2]) || of.iter().any(|o| !reserved(&o[2]) && o[2] == f[2]) {
                    continue;
                }
                let off = f[0].as_u64().unwrap_or(0);
                if name == "pin_abi" && off >= o["size"].as_u64().unwrap_or(0) {
                    continue;
                }
                let in_reserved = of.iter().enumerate().any(|(i, r)| {
                    reserved(&r[2])
                        && off >= r[0].as_u64().unwrap_or(0)
                        && off
                            < of.get(i + 1)
                                .map(|f| f[0].as_u64().unwrap_or(0))
                                .unwrap_or(o["size"].as_u64().unwrap_or(0))
                });
                if !in_reserved {
                    errors.push(format!(
                        "struct {name}: new field {} @{off} is not in reserved bytes",
                        show(&f[2])
                    ));
                }
            }
        }
    }
    if let Some(macros) = old["macros"].as_object() {
        for (k, v) in macros {
            let n = &new["macros"][k];
            if n.is_null() {
                errors.push(format!("macro {k} removed"));
            } else if n != v && !k.starts_with("PIN_ABI_ASSERT") {
                errors.push(format!("macro {k}: {} -> {}", show(v), show(n)));
            }
        }
    }
    errors
}
fn run(argv: &[String]) -> Result<i32, String> {
    let sdk = sdk();
    let cmd = argv.first().map(String::as_str).unwrap_or("check");
    if cmd == "version" {
        return report_version(&sdk);
    }
    let mut cur = current(&sdk)?;
    if cmd == "dump" {
        print!("{}", crate::pyjson::dumps(&cur, Some(1)));
        return Ok(0);
    }
    if cmd == "snapshot" {
        let name = argv
            .get(1)
            .ok_or("usage: abi_check.py snapshot NAME [--frozen]")?;
        if name.contains(['/', '\\']) || name == ".." {
            return Err("abi_check: snapshot NAME must be a file name".into());
        }
        cur["name"] = json!(name);
        cur["frozen"] = json!(argv.iter().any(|a| a == "--frozen"));
        let filename = format!("abi-{name}.json");
        fs::write(
            sdk.join("tools/abi-check").join(&filename),
            crate::pyjson::dumps(&cur, Some(1)) + "\n",
        )
        .map_err(|e| e.to_string())?;
        println!(
            "abi_check: wrote {filename} ({} structs, {} macros, table {} bytes, {})",
            cur["structs"].as_object().unwrap().len(),
            cur["macros"].as_object().unwrap().len(),
            cur["structs"]["pin_abi"]["size"],
            if cur["frozen"] == true {
                "FROZEN"
            } else {
                "draft"
            }
        );
        return Ok(0);
    }
    if cmd != "check" {
        return Err("usage: pin abi-check [check|dump|version|snapshot NAME [--frozen]]".into());
    }
    let mut bad = report_version(&sdk)?;
    let mut files: Vec<_> = fs::read_dir(sdk.join("tools/abi-check"))
        .map_err(|e| e.to_string())?
        .filter_map(Result::ok)
        .map(|e| e.path())
        .filter(|p| {
            p.file_name()
                .unwrap_or_default()
                .to_string_lossy()
                .starts_with("abi-")
                && p.extension().is_some_and(|x| x == "json")
        })
        .collect();
    files.sort();
    if files.is_empty() {
        println!("abi_check: no snapshots yet (abi_check.py snapshot 1.0 --frozen at the freeze)");
    }
    for path in files {
        let old: Value = serde_json::from_str(&text(&path)?).map_err(|e| e.to_string())?;
        let name = path.file_name().unwrap().to_string_lossy();
        if old["major"] != cur["major"] {
            println!(
                "abi_check: {name}: ABI major {} (served by its own header generation), skipped",
                old["major"]
            );
            continue;
        }
        let errors = compare(&old, &cur);
        let frozen = old["frozen"] == true;
        for e in &errors {
            println!(
                "abi_check: {name}: {}: {e}",
                if frozen {
                    "ERROR"
                } else {
                    "warning (draft snapshot)"
                }
            );
        }
        if !errors.is_empty() && frozen {
            bad = 1;
        }
        if errors.is_empty() {
            println!(
                "abi_check: {name}: OK ({}, ABI {}.{} -> {}.{})",
                if frozen { "frozen" } else { "draft" },
                old["major"],
                old["minor"],
                cur["major"],
                cur["minor"]
            );
        }
    }
    Ok(bad)
}
pub fn main(argv: &[String]) -> i32 {
    match run(argv) {
        Ok(code) => code,
        Err(e) => {
            eprintln!("{e}");
            1
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn reserved_and_growth() {
        let old = json!({"major":1,"minor":0,"structs":{"pin_abi":{"size":16,"align":8,"fields":[[0,"int","x"],[8,"int","_reserved"]]}},"macros":{"PIN_A":"1"}});
        let mut n = old.clone();
        n["structs"]["pin_abi"]["fields"] =
            json!([[0, "int", "x"], [8, "int", "y"], [16, "int", "new"]]);
        n["structs"]["pin_abi"]["size"] = json!(24);
        assert!(compare(&old, &n).is_empty());
        n["structs"]["pin_abi"]["fields"][0][0] = json!(4);
        assert!(!compare(&old, &n).is_empty());
    }
}
