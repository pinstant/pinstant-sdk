// SPDX-License-Identifier: MIT
//! Project scaffolding, manifests and placeholder art.
use crate::argp::{Args, Nargs, Opt, Outcome, Parser, Pos, Ty};
use serde_json::{json, Value};
use std::{
    fs,
    path::{Path, PathBuf},
    process::Command,
};
pub type R<T> = Result<T, String>;
pub fn err(e: impl std::fmt::Display) -> String {
    e.to_string()
}
pub fn templates() -> Value {
    serde_json::from_str(include_str!("project_templates.json")).unwrap()
}
pub fn sdk() -> R<PathBuf> {
    crate::ctl::sdk_root().ok_or("pin: SDK not found (set PINSTANT_SDK)".into())
}
pub fn version() -> R<String> {
    Ok(fs::read_to_string(sdk()?.join("VERSION"))
        .map_err(err)?
        .trim()
        .into())
}
pub fn build_meta() -> String {
    let sdk = match sdk() {
        Ok(s) => s,
        Err(_) => return String::new(),
    };
    let git = |args: &[&str]| {
        Command::new("git")
            .arg("-C")
            .arg(&sdk)
            .args(args)
            .output()
            .ok()
            .filter(|o| o.status.success())
            .map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string())
    };
    let own_repository = git(&["rev-parse", "--show-toplevel"])
        .and_then(|top| fs::canonicalize(top).ok())
        .zip(fs::canonicalize(&sdk).ok())
        .is_some_and(|(top, root)| top == root);
    if own_repository {
        if let (Some(n), Some(h)) = (
            git(&["rev-list", "--count", "HEAD"]),
            git(&["rev-parse", "--short=7", "HEAD"]),
        ) {
            if n.parse::<u64>().is_ok() && !h.is_empty() {
                return format!("+{n}.{h}");
            }
        }
    }
    fs::read_to_string(sdk.join("BUILD_INFO"))
        .ok()
        .map(|s| s.trim().to_string())
        .filter(|s| regex::Regex::new(r"^\+[0-9A-Za-z.]+$").unwrap().is_match(s))
        .unwrap_or_default()
}
pub fn built() -> R<String> {
    Ok(version()? + &build_meta())
}
pub fn abi() -> R<(u32, u32)> {
    let hdr = fs::read_to_string(sdk()?.join("include/pinstant/pin_abi.h")).map_err(err)?;
    let get = |key| -> R<u32> {
        regex::Regex::new(&format!(r"#define\s+{key}\s+(\d+)"))
            .unwrap()
            .captures(&hdr)
            .ok_or_else(|| format!("missing {key}"))?[1]
            .parse()
            .map_err(err)
    };
    Ok((get("PIN_ABI_MAJOR")?, get("PIN_ABI_MINOR")?))
}
pub fn abs(p: &Path) -> R<PathBuf> {
    std::path::absolute(p).map_err(err)
}
pub fn rel(path: &Path, start: Option<&Path>) -> String {
    let cwd = std::env::current_dir().unwrap_or_default();
    pathdiff::diff_paths(path, start.unwrap_or(&cwd))
        .unwrap_or_else(|| path.to_path_buf())
        .display()
        .to_string()
}
pub fn load(dir: &Path) -> R<Value> {
    let path = dir.join("pin.json");
    if !path.is_file() {
        return Err(format!(
            "{}: no pin.json (create a project with \"pin new <id>\")",
            dir.display()
        ));
    }
    let proj: Value = serde_json::from_slice(&fs::read(path).map_err(err)?)
        .map_err(|e| format!("pin.json: {e}"))?;
    if !proj["manifest"].is_object() || !proj["build"].is_object() {
        return Err("pin.json needs \"manifest\" and \"build\" objects (docs/packaging.md)".into());
    }
    Ok(proj)
}
pub fn save(dir: &Path, proj: &Value, unicode: bool) -> R<()> {
    let data = if unicode {
        crate::pyjson::dumps_unicode(proj, Some(2))
    } else {
        crate::pyjson::dumps(proj, Some(2))
    };
    fs::write(dir.join("pin.json"), data + "\n").map_err(err)
}
pub fn sdk_check(proj: &Value) -> R<()> {
    let want = proj["sdk_min"]
        .as_str()
        .filter(|s| !s.trim().is_empty())
        .or_else(|| proj["sdk"].as_str())
        .unwrap_or("")
        .trim();
    if want.is_empty() {
        return Ok(());
    }
    let re = regex::Regex::new(r"^(\d+)\.(\d+)\.(\d+)(?:-rc(\d+))?$").unwrap();
    let key = |s: &str| -> Option<[u64; 4]> {
        let c = re.captures(s)?;
        Some([
            c[1].parse().ok()?,
            c[2].parse().ok()?,
            c[3].parse().ok()?,
            c.get(4)
                .map(|m| m.as_str().parse().ok())
                .unwrap_or(Some(1 << 30))?,
        ])
    };
    let have = version()?;
    if let Some(w) = key(want) {
        if let Some(h) = key(&have) {
            let older = if want.contains("-rc") {
                h < w
            } else {
                h[..3] < w[..3]
            };
            if older {
                eprintln!("pin: warning: project needs SDK {want} or newer, this is SDK {have} (update the SDK, or run \"pin vendor\" in the project to pin the SDK it builds with)");
            }
        }
    } else {
        eprintln!("pin: warning: pin.json \"sdk_min\" \"{want}\" is not a version like 1.0.0 or 1.0.0-rc10");
    }
    Ok(())
}
pub fn strings(v: &Value, key: &str) -> Vec<String> {
    v[key]
        .as_array()
        .map(|a| {
            a.iter()
                .filter_map(Value::as_str)
                .map(str::to_string)
                .collect()
        })
        .unwrap_or_default()
}
pub fn strval<'a>(v: &'a Value, key: &str, default: &'a str) -> &'a str {
    v[key].as_str().unwrap_or(default)
}
fn title(s: &str) -> String {
    let mut start = true;
    let mut out = String::new();
    for c in s.chars() {
        if c.is_alphabetic() {
            if start {
                out.extend(c.to_uppercase());
            } else {
                out.extend(c.to_lowercase());
            }
            start = false;
        } else {
            out.push(c);
            start = true;
        }
    }
    out
}
pub fn art(dir: &Path, force: bool) -> R<()> {
    let mut proj = load(dir)?;
    let media = dir.join(strval(&proj["build"], "media_dir", "media"));
    let m = &proj["manifest"];
    let wrote = crate::art::make(
        &sdk()?,
        &media,
        strval(m, "title", ""),
        strval(&m["creator"], "name", ""),
        strval(m, "id", ""),
        None,
        force,
    )?;
    for p in &wrote {
        println!(
            "pin: wrote placeholder {}",
            p.file_name().unwrap_or_default().to_string_lossy()
        );
    }
    if wrote.is_empty() {
        println!("pin: all art present (use pin art --force to regenerate placeholders)");
    }
    let default = templates()["DEFAULT_MEDIA"].clone();
    let mut new = serde_json::Map::new();
    for (k, v) in default.as_object().unwrap() {
        let old = proj["manifest"]["media"][k]
            .as_str()
            .filter(|p| dir.join(p).is_file())
            .or_else(|| {
                if k == "card" {
                    proj["manifest"]["media"]["banner"]
                        .as_str()
                        .filter(|p| dir.join(p).is_file())
                } else {
                    None
                }
            });
        new.insert(k.clone(), old.map(|s| json!(s)).unwrap_or(v.clone()));
    }
    if proj["manifest"]["media"] != Value::Object(new.clone()) {
        proj["manifest"]["media"] = Value::Object(new);
        save(dir, &proj, true)?;
        println!("pin: pin.json manifest.media now lists icon, hero, logo, card, cover");
    }
    if proj["manifest"]["type"] == "engine" {
        let mut changed = false;
        let media_dir = strval(&proj["build"], "media_dir", "media").to_string();
        if let Some(provides) = proj["manifest"]["provides"].as_array_mut() {
            for e in provides {
                if e["kind"] != "system" || !e["system"].is_object() {
                    continue;
                }
                let format = strval(e, "format", "system").to_string();
                let title = strval(&e["system"], "name", &format.to_uppercase()).to_string();
                let maker = strval(&e["system"], "maker", "").to_string();
                let output = dir.join(&media_dir).join("systems").join(&format);
                let wrote = crate::art::make(
                    &sdk()?,
                    &output,
                    &title,
                    &maker,
                    &format!("system:{format}"),
                    Some(&["icon", "hero", "logo", "card"]),
                    force,
                )?;
                for p in wrote {
                    println!(
                        "pin: wrote placeholder systems/{format}/{}",
                        p.file_name().unwrap_or_default().to_string_lossy()
                    );
                }
                let mut new = serde_json::Map::new();
                for k in ["icon", "hero", "logo", "card"] {
                    new.insert(
                        k.into(),
                        e["system"]["media"][k]
                            .as_str()
                            .filter(|p| dir.join(p).is_file())
                            .map(|p| json!(p))
                            .unwrap_or_else(|| json!(format!("media/systems/{format}/{k}.png"))),
                    );
                }
                if e["system"]["media"] != Value::Object(new.clone()) {
                    e["system"]["media"] = Value::Object(new);
                    changed = true;
                }
            }
        }
        if changed {
            save(dir, &proj, true)?;
        }
    }
    Ok(())
}
/// `pin new`: the GRAPHICS entry (project_templates.json, mirrors tools/pin.py) for
/// `--template 3d`, None for 2d. Fails on a `--graphics` that does not apply or is not
/// ready; call it before anything is written.
fn new_graphics(a: &Args) -> R<Option<Value>> {
    let name = a.get("graphics");
    if a.get("template").unwrap_or("2d") != "3d" {
        if name.is_some() {
            return Err("--graphics only applies to --template 3d (the 2d template is a CPU framebuffer); add --template 3d".into());
        }
        return Ok(None);
    }
    let definitions = templates();
    let default = definitions["DEFAULT_GRAPHICS"].as_str().unwrap();
    let gfx = definitions["GRAPHICS"][name.unwrap_or(default)].clone();
    if gfx["ready"] != json!(true) {
        return Err(format!(
            "{} project scaffolding is not ready yet; use --graphics {default} for now",
            gfx["label"].as_str().unwrap_or("this")
        ));
    }
    if a.get("lang") == Some("rust") && gfx["rust"].is_null() {
        return Err(format!(
            "{} has no Rust starter yet; use --lang c or cpp, or --graphics {default}",
            gfx["label"].as_str().unwrap_or("this")
        ));
    }
    Ok(Some(gfx))
}
fn rust_project(dir: &Path, id: &str, title_text: &str, gfx: Option<&Value>, kind: &str) -> R<()> {
    let mut name: String = id
        .rsplit('.')
        .next()
        .unwrap_or("")
        .to_lowercase()
        .chars()
        .map(|c| {
            if c.is_ascii_alphanumeric() || "_-".contains(c) {
                c
            } else {
                '-'
            }
        })
        .collect();
    if name.is_empty() || name.starts_with(|c: char| c.is_ascii_digit()) {
        name = "game-".to_string() + &name;
    }
    let relative = rel(&sdk()?.join("rust"), Some(dir)).replace('\\', "/");
    let mut deps = format!("pinstant = {{ path = \"{relative}/pinstant\" }}\n");
    for dep in gfx
        .and_then(|g| g["rust_deps"].as_array())
        .into_iter()
        .flatten()
    {
        let dep = dep.as_str().unwrap();
        deps += &format!("{dep} = {{ path = \"{relative}/{dep}\" }}\n");
    }
    fs::write(dir.join("Cargo.toml"),format!("[package]\nname = \"{name}\"\nversion = \"0.1.0\"\nedition = \"2021\"\npublish = false\n\n[lib]\ncrate-type = [\"staticlib\"]\npath = \"src/lib.rs\"\n\n[dependencies]\n{deps}\n[profile.release]\npanic = \"abort\"\nopt-level = 3\nlto = true\ncodegen-units = 1\n\n[profile.dev]\npanic = \"abort\"\n")).map_err(err)?;
    let tpl = if kind == "engine" {
        fs::read_to_string(sdk()?.join("templates/engine/lib.rs")).map_err(err)?
    } else {
        templates()[gfx
            .and_then(|g| g["rust"].as_str())
            .unwrap_or("RUST_TEMPLATE_2D")]
        .as_str()
        .unwrap()
        .to_string()
    };
    fs::write(
        dir.join("src/lib.rs"),
        tpl.replace("\r\n", "\n")
            .replace("{title}", &title_text.replace('"', "'")),
    )
    .map_err(err)
}
fn new(a: &Args) -> R<()> {
    let id = a.get("id").unwrap();
    if id.len() > 64
        || !regex::Regex::new(r"^[a-z0-9]([a-z0-9-]*[a-z0-9])?(\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)+$")
            .unwrap()
            .is_match(id)
    {
        return Err("id must be reverse-DNS: lowercase [a-z0-9-] parts joined by dots, e.g. com.example.mygame".into());
    }
    let last = id.rsplit('.').next().unwrap();
    let dir = abs(Path::new(a.get("target").unwrap_or(last)))?;
    if dir.join("pin.json").exists() {
        return Err(format!("{} already has a pin.json", dir.display()));
    }
    let title_text = a
        .get("title")
        .map(str::to_string)
        .unwrap_or_else(|| title(&last.replace('-', " ")));
    let creator = if id.matches('.').count() >= 2 {
        id.split('.').nth(1).unwrap()
    } else {
        id.split('.').next().unwrap()
    };
    let creator_name = title(creator);
    let kind = a.get("kind").unwrap_or("game");
    let gfx = new_graphics(a)?; // before anything is written
    let libs = gfx.as_ref().map_or(json!([]), |g| g["libs"].clone());
    let lang = a.get("lang").unwrap_or("c");
    let mut proj = json!({"sdk_min":version()?,"manifest":{"id":id,"title":title_text,"version":1,"version_name":if kind=="engine-game"{"1.0"}else{"0.1.0"},"creator":{"id":creator,"name":creator_name},"category":"Arcade","age_rating":{"system":"PEGI","value":3},"description":format!("{title_text} for Pinstant."),"license":"Proprietary","links":[],"media":templates()["DEFAULT_MEDIA"]},"build":{"sources":["src/*.c"],"include":["src"],"libs":libs,"defines":[],"cflags":["-Wall"],"stack_size":1048576,"data":[]}});
    let tags: Vec<_> = a
        .get("tags")
        .unwrap_or("")
        .split(',')
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .collect();
    if a.get("tags").is_some() || kind == "engine-game" {
        proj["manifest"]["tags"] = json!(tags);
    }
    if kind == "engine-game" {
        let format = a.get("format").ok_or(
            "pin new --kind engine-game needs --format <format id> (e.g. --format doom-wad)",
        )?;
        if !regex::Regex::new(r"^[a-z0-9-]{1,32}$")
            .unwrap()
            .is_match(format)
        {
            return Err("--format must match [a-z0-9-]{1,32}".into());
        }
        fs::create_dir_all(dir.join("content")).map_err(err)?;
        let name = if let Some(src) = a.get("content") {
            let src = abs(Path::new(src))?;
            if !src.is_file() {
                return Err(format!(
                    "--content {}: no such file",
                    a.get("content").unwrap()
                ));
            }
            let name = src.file_name().unwrap().to_string_lossy().to_string();
            fs::copy(&src, dir.join("content").join(&name)).map_err(err)?;
            name
        } else {
            let name = format!(
                "game.{}",
                a.get("ext").unwrap_or("bin").trim_start_matches('.')
            );
            fs::write(dir.join("content").join(&name),format!("Placeholder: replace content/{name} with the game file for format \"{format}\"\nand list every file the engine needs in pin.json manifest.content (main file first).\n")).map_err(err)?;
            name
        };
        proj["manifest"]["requires"] = json!({"format":format});
        proj["manifest"]["content"] = json!([format!("content/{name}")]);
        proj["build"] = json!({"data":[{"from":"content","to":"content"}]});
        save(&dir, &proj, false)?;
        fs::write(dir.join(".gitignore"), "build/\ndist/\n").map_err(err)?;
        art(&dir, false)?;
        println!("pin: created {} (runs on an engine for \"{format}\")\n  next: put the game files in content/, list them in pin.json manifest.content, then: cd {} && pin package",dir.display(),rel(&dir,None));
        return Ok(());
    }
    fs::create_dir_all(dir.join("src")).map_err(err)?;
    if kind == "engine" {
        let format = a.get("format").unwrap_or(last);
        if !regex::Regex::new(r"^[a-z0-9-]{1,32}$")
            .unwrap()
            .is_match(format)
        {
            return Err(format!(
                "format id \"{format}\" must match [a-z0-9-]{{1,32}}; pass --format"
            ));
        }
        let ext = format!(
            ".{}",
            a.get("ext")
                .unwrap_or_else(|| format.split('-').next().unwrap())
                .chars()
                .take(15)
                .collect::<String>()
                .trim_start_matches('.')
        );
        let name = a
            .get("system_name")
            .map(str::to_string)
            .unwrap_or_else(|| format.to_uppercase());
        let format_kind = a.get("format_kind").unwrap_or("system");
        let mut provides = json!({"format":format,"name":name.chars().take(31).collect::<String>(),"kind":format_kind,"extensions":[ext],"format_api":1});
        if format_kind == "system" {
            let mut media = serde_json::Map::new();
            for k in ["icon", "hero", "logo", "card"] {
                media.insert(k.into(), json!(format!("media/systems/{format}/{k}.png")));
            }
            provides["system"] = json!({"name":name,"maker":"TODO maker","year":1980,"generation":2,"description":"TODO: a short history of the system.","media":media});
        }
        proj["manifest"]["type"] = json!("engine");
        proj["manifest"]["category"] = json!("Engines");
        proj["manifest"]["description"] = json!(format!(
            "{title_text}: a Pinstant engine for \"{format}\" games."
        ));
        proj["manifest"]["provides"] = json!([provides]);
        proj["build"]["libs"] = json!([]);
    }
    if lang == "cpp" {
        proj["build"]["lang"] = json!("cpp");
        proj["build"]["sources"] = json!(["src/*.cpp"]);
    } else if lang == "rust" {
        proj["build"] = json!({"lang":"rust","cargo":".","libs":proj["build"]["libs"],"stack_size":1048576,"data":[]});
    }
    save(&dir, &proj, false)?;
    if lang == "rust" {
        rust_project(&dir, id, &title_text, gfx.as_ref(), kind)?;
    } else {
        let tpl = if kind == "engine" {
            fs::read_to_string(sdk()?.join("templates/engine/main.c")).map_err(err)?
        } else if let Some(file) = gfx.as_ref().and_then(|g| g["c_template"].as_array()) {
            // the C starter is a file: templates/<dir>/<name> (mirrors tools/pin.py 'c_template')
            fs::read_to_string(
                sdk()?
                    .join("templates")
                    .join(file[0].as_str().unwrap_or(""))
                    .join(file[1].as_str().unwrap_or("")),
            )
            .map_err(err)?
        } else {
            templates()[gfx
                .as_ref()
                .and_then(|g| g["c"].as_str())
                .unwrap_or("TEMPLATE_2D")]
            .as_str()
            .unwrap()
            .to_string()
        };
        fs::write(
            dir.join(if lang == "cpp" {
                "src/main.cpp"
            } else {
                "src/main.c"
            }),
            tpl.replace("\r\n", "\n").replace("{title}", &title_text),
        )
        .map_err(err)?;
    }
    fs::write(
        dir.join(".gitignore"),
        format!(
            "build/\ndist/\n{}",
            if lang == "rust" { "target/\n" } else { "" }
        ),
    )
    .map_err(err)?;
    art(&dir, false)?;
    println!(
        "pin: created {}\n  next: cd {} && pin build",
        dir.display(),
        rel(&dir, None)
    );
    if kind != "engine" {
        // "preview": the API is a preview (none is now); "note": a sentence for this API.
        for key in ["preview", "note"] {
            if let Some(note) = gfx.as_ref().and_then(|g| g[key].as_str()) {
                println!("pin: note: {note}");
            }
        }
    }
    Ok(())
}
pub fn publish(argv: &[String]) -> i32 {
    let mut dir = ".".to_string();
    let mut art = None;
    let mut store = None;
    let mut channel = "dev".to_string();
    let mut extra = vec![];
    let mut i = 0;
    while i < argv.len() {
        let s = &argv[i];
        if ["--art", "--store", "--channel"].contains(&s.as_str()) {
            if i + 1 == argv.len() {
                eprintln!("pin publish: error: argument {s}: expected one argument");
                return 2;
            }
            let value = argv[i + 1].clone();
            match s.as_str() {
                "--art" => art = Some(value),
                "--store" => store = Some(value),
                _ => channel = value,
            };
            i += 2;
        } else if s == "--help" || s == "-h" {
            let help: Value = serde_json::from_str(include_str!("project_help.json")).unwrap();
            print!("{}", help["publish"].as_str().unwrap_or(""));
            return 0;
        } else if s.starts_with('-') {
            extra.push(s.clone());
            if !s.contains('=') && i + 1 < argv.len() && !argv[i + 1].starts_with('-') {
                i += 1;
                extra.push(argv[i].clone());
            }
            i += 1;
        } else {
            dir = s.clone();
            i += 1;
        }
    }
    let result = (|| -> R<()> {
        if !["dev", "release"].contains(&channel.as_str()) {
            return Err("--channel must be dev or release".into());
        }
        let dir = abs(Path::new(&dir))?;
        let (proj, _) = crate::build::project(&dir, art.as_deref(), false, false)?;
        if proj["_libs"].is_object() {
            let deps = proj["_libs"]["built"]
                .as_array()
                .unwrap()
                .iter()
                .map(|b| b["p"].clone())
                .collect::<Vec<_>>();
            crate::libraries::license_report(&proj, &deps, true)?;
        }
        let (pkg, m) =
            crate::package::build(&dir.join("build/pkg"), Some(&dir.join("dist")), false)?;
        let (mut label, mut url, mut token) = crate::stores::resolve(store.as_deref())?;
        for (i, s) in extra.iter().enumerate() {
            if s == "--server" && i + 1 < extra.len() {
                label = "from --server".into();
                url = extra[i + 1].trim_end_matches('/').into();
                token = None;
            } else if let Some(v) = s.strip_prefix("--server=") {
                label = "from --server".into();
                url = v.trim_end_matches('/').into();
                token = None;
            }
        }
        let url = match url.as_str() {
            "public" => crate::publish::PUBLIC,
            _ => &url,
        }
        .to_string();
        std::env::set_var("PINPUB_SERVER", &url);
        if let Some(token) = token {
            std::env::set_var("PINPUB_TOKEN", token);
        }
        println!(
            "pin: publishing to store \"{label}\" ({url}), channel: {}",
            if channel == "release" {
                "RELEASE"
            } else {
                "dev"
            }
        );
        if channel == "release" {
            println!("pin: RELEASE channel: every console gets it once approved. Agents: only with the user's go (docs/for-ai-agents.md).");
        }
        let pubcall = |args: Vec<String>, check: bool| -> R<i32> {
            println!("  $ pinpub {}", args.join(" "));
            let mut full = args.clone();
            full.extend(extra.clone());
            let rc = crate::publish::main(&full);
            if check && rc != 0 {
                return Err(format!("pinpub {} failed (exit {rc})", args[0]));
            }
            Ok(rc)
        };
        let mut meta = vec![
            "--from".into(),
            dir.join("build/pkg/manifest.json").display().to_string(),
        ];
        let selected = art
            .as_deref()
            .or_else(|| proj["build"]["default_art"].as_str());
        if let Some(name) = selected {
            if let Some(note) = proj["build"]["media_variants"][name]["license_note"].as_str() {
                meta.extend(["--license-note".into(), note.into()]);
            }
        }
        let mut update = vec!["game".into(), "update".into()];
        update.extend(meta.clone());
        if pubcall(update, false)? != 0 {
            let mut create = vec!["game".into(), "create".into()];
            create.extend(meta);
            pubcall(create, true)?;
        }
        pubcall(
            vec![
                "publish".into(),
                pkg.display().to_string(),
                "--channel".into(),
                channel.clone(),
            ],
            true,
        )?;
        let id = strval(&m, "id", "");
        let mut shots = crate::build::glob_paths(&dir, "store/screenshots/*.png")?;
        shots.extend(crate::build::glob_paths(&dir, "store/screenshots/*.jpg")?);
        shots.sort();
        if !shots.is_empty() {
            pubcall(
                vec!["media".into(), "clear-screenshots".into(), id.into()],
                true,
            )?;
            for shot in shots {
                pubcall(
                    vec![
                        "media".into(),
                        "upload".into(),
                        id.into(),
                        "screenshot".into(),
                        shot.display().to_string(),
                    ],
                    true,
                )?;
            }
        }
        for ext in ["mp4", "webm"] {
            let video = dir.join(format!("store/video.{ext}"));
            if video.is_file() {
                pubcall(
                    vec![
                        "media".into(),
                        "upload".into(),
                        id.into(),
                        "video".into(),
                        video.display().to_string(),
                    ],
                    true,
                )?;
            }
        }
        println!(
            "pin: published {id} v{} (check: pinpub status {id})",
            m["version"]
        );
        Ok(())
    })();
    match result {
        Ok(()) => 0,
        Err(e) => {
            eprintln!("pin: error: {e}");
            1
        }
    }
}
fn vendor(a: &crate::argp::Args) -> R<()> {
    let root = abs(Path::new(a.get("dir").unwrap_or(".")))?;
    let dst = root.join("pinstant-sdk");
    let sdk = sdk()?;
    if sdk.starts_with(&dst) || dst == sdk {
        return Err("vendor destination contains the source SDK".into());
    }
    if dst.exists() {
        fs::remove_dir_all(&dst).map_err(err)?;
    }
    fn copy(src: &Path, dst: &Path) -> R<()> {
        fs::create_dir_all(dst).map_err(err)?;
        for e in fs::read_dir(src).map_err(err)? {
            let e = e.map_err(err)?;
            let n = e.file_name();
            if ["__pycache__", "pinpub-cache"].contains(&n.to_string_lossy().as_ref()) {
                continue;
            }
            let p = e.path();
            if p.is_dir() {
                copy(&p, &dst.join(n))?;
            } else {
                fs::copy(p, dst.join(n)).map_err(err)?;
            }
        }
        Ok(())
    }
    for sub in [
        "include",
        "runtime",
        "ldscripts",
        "tools",
        "docs",
        "templates",
    ] {
        copy(&sdk.join(sub), &dst.join(sub))?;
    }
    for f in [
        "VERSION",
        "LICENSE",
        "README.md",
        "CHANGELOG.md",
        "THIRD_PARTY.md",
    ] {
        fs::copy(sdk.join(f), dst.join(f)).map_err(err)?;
    }
    if root.join("pin.json").is_file()
        && strings(&load(&root)?["build"], "libs")
            .iter()
            .any(|s| s == "pgl-gles")
    {
        copy(
            &sdk.join("prebuilt/pgl-gles"),
            &dst.join("prebuilt/pgl-gles"),
        )?;
    }
    // The Vulkan library goes along only with projects that use it (mirrors tools/pin.py).
    if root.join("pin.json").is_file() && sdk.join("prebuilt/pinvulkan").is_dir() {
        let uses = load(&root)?["build"]["libs"]
            .as_array()
            .map(|l| l.iter().any(|s| s == "pinvulkan"))
            .unwrap_or(false);
        if uses {
            copy(&sdk.join("prebuilt/pinvulkan"), &dst.join("prebuilt/pinvulkan"))?;
        }
    }
    fs::write(dst.join("BUILD_INFO"), build_meta() + "\n").map_err(err)?;
    println!(
        "pin: SDK {} copied to {}; build with \"{} build\"",
        built()?,
        dst.display(),
        Path::new("pinstant-sdk").join("tools/pin").display()
    );
    if a.flag("libs") {
        crate::libraries::vendor(&root, &load(&root)?)?;
    }
    Ok(())
}
fn doctor() -> R<()> {
    use std::process::Command;
    let (major, minor) = abi()?;
    println!(
        "Pinstant SDK {} at {}  (ABI v{major}.{minor})",
        built()?,
        sdk()?.display()
    );
    println!("runtime     native Rust (Python optional: PIN_PY=1)");
    let mut ok = true;
    for n in ["clang", "ld.lld", "llvm-ar"] {
        let p = crate::build::find(n);
        ok &= p.is_some();
        println!(
            "{n:11} {}",
            p.map(|p| p.display().to_string())
                .unwrap_or("MISSING".into())
        );
    }
    if ok {
        println!(
            "clang       {}",
            crate::build::Toolchain::new(false)?.version()?
        );
    }
    println!("zstd        built-in Rust zstd\npinpub      built-in native publisher");
    for n in ["cargo", "rustc"] {
        let v = crate::build::find(n)
            .and_then(|p| Command::new(p).arg("--version").output().ok())
            .map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string())
            .unwrap_or_else(|| {
                if n == "cargo" {
                    "not found (optional: Rust games, https://rustup.rs)".into()
                } else {
                    "not found".into()
                }
            });
        println!("{n:11} {v}");
    }
    if let Some(rustup) = crate::build::find("rustup") {
        let installed = Command::new(rustup)
            .args(["target", "list", "--installed"])
            .output()
            .map_err(err)?;
        let has = String::from_utf8_lossy(&installed.stdout)
            .split_whitespace()
            .any(|t| t == "aarch64-unknown-none");
        println!(
            "rust target aarch64-unknown-none {}",
            if has {
                "installed"
            } else {
                "MISSING (rustup target add aarch64-unknown-none)"
            }
        );
    }
    println!("doctor: {}", if ok { "OK" } else { "problems found" });
    if ok {
        Ok(())
    } else {
        Err("required toolchain tools missing".into())
    }
}
fn parser(cmd: &str) -> Parser {
    let mut p = Parser::new(&format!(
        "pin{}",
        if cmd.is_empty() {
            String::new()
        } else {
            format!(" {cmd}")
        }
    ));
    match cmd {
        "new" => {
            p.pos(Pos::new("id", Nargs::One, Ty::Str, None));
            p.pos(Pos::new("target", Nargs::Opt, Ty::Str, None));
            for (n, d) in [
                ("--title", "title"),
                ("--format", "format"),
                ("--ext", "ext"),
                ("--content", "content"),
                ("--system-name", "system_name"),
                ("--tags", "tags"),
            ] {
                p.opt(Opt::val(&[n], d, Ty::Str, None));
            }
            p.opt(
                Opt::val(&["--template"], "template", Ty::Str, Some("2d")).choices(&["2d", "3d"]),
            );
            p.opt(
                Opt::val(&["--graphics"], "graphics", Ty::Str, None)
                    .choices(&["opengl", "gles", "vulkan"]),
            );
            p.opt(Opt::val(&["--lang"], "lang", Ty::Str, Some("c")).choices(&["c", "cpp", "rust"]));
            p.opt(
                Opt::val(&["--kind"], "kind", Ty::Str, Some("game")).choices(&[
                    "game",
                    "engine",
                    "engine-game",
                ]),
            );
            p.opt(
                Opt::val(&["--format-kind"], "format_kind", Ty::Str, Some("system"))
                    .choices(&["system", "runtime"]),
            );
        }
        "art" | "vendor" => {
            p.pos(Pos::new("dir", Nargs::Opt, Ty::Str, Some(".")));
            if cmd == "art" {
                p.opt(Opt::flag(&["--force"], "force"));
            } else {
                p.opt(Opt::flag(&["--libs"], "libs"));
            }
        }
        "stores" => {
            p.pos(Pos::new("action", Nargs::One, Ty::Str, None).choices(&[
                "list", "info", "add", "remove", "default", "login", "logout",
            ]));
            p.pos(Pos::new("name", Nargs::Opt, Ty::Str, Some("pinstant")));
            p.pos(Pos::new("url", Nargs::Opt, Ty::Str, None));
            p.opt(Opt::val(&["--token"], "token", Ty::Str, None));
            p.opt(Opt::flag(&["--force"], "force"));
        }
        "check" => {
            p.pos(Pos::new("elf", Nargs::One, Ty::Str, None));
        }
        "build" | "package" => {
            p.pos(Pos::new("dir", Nargs::Opt, Ty::Str, Some(".")));
            p.opt(Opt::val(&["--art"], "art", Ty::Str, None));
            p.opt(Opt::flag(&["--locked"], "locked"));
        }
        "run" => {
            p.pos(Pos::new("dir", Nargs::Opt, Ty::Str, Some(".")));
            for (n, d) in [("--art", "art"), ("--card", "card"), ("--to", "to")] {
                p.opt(Opt::val(&[n], d, Ty::Str, None));
            }
        }
        "sdk" => {
            p.opt(Opt::flag(&["--force"], "force"));
        }
        "add" | "remove" | "update" | "libs" => {
            p.opt(Opt::val(&["--dir"], "dir", Ty::Str, Some(".")));
            match cmd {
                "add" => {
                    p.pos(Pos::new("specs", Nargs::Plus, Ty::Str, None));
                    for (flag, n) in [("--features", "features"), ("--path", "path")] {
                        p.opt(Opt::val(&[flag], n, Ty::Str, None));
                    }
                    p.opt(Opt::flag(&["--no-default-features"], "no_default_features"));
                }
                "remove" => {
                    p.pos(Pos::new("names", Nargs::Plus, Ty::Str, None));
                }
                "update" => {
                    p.pos(Pos::new("names", Nargs::Star, Ty::Str, None));
                }
                _ => {
                    p.opt(Opt::flag(&["--tree"], "tree"));
                }
            }
        }
        "search" => {
            p.pos(Pos::new("words", Nargs::Star, Ty::Str, None));
        }
        "info" => {
            p.pos(Pos::new("name", Nargs::One, Ty::Str, None));
        }
        "lib" => {
            p.pos(
                Pos::new("sub", Nargs::One, Ty::Str, None)
                    .choices(&["new", "build", "test", "package"]),
            );
            p.pos(Pos::new("name", Nargs::Opt, Ty::Str, None));
            p.pos(Pos::new("dir", Nargs::Opt, Ty::Str, Some(".")));
        }
        _ => {}
    }
    let help: Value = serde_json::from_str(include_str!("project_help.json")).unwrap();
    p.reference_help = help[cmd].as_str().map(str::to_string);
    p
}
pub fn try_main(argv: &[String]) -> Option<i32> {
    if argv == ["--version"] {
        return Some(match built() {
            Ok(v) => {
                println!("pin (Pinstant SDK) {v}");
                0
            }
            Err(e) => {
                eprintln!("pin: error: {e}");
                1
            }
        });
    }
    if argv.first().is_some_and(|s| s == "shader") {
        // pin shader new/check/package/bundle: shader screensaver packages
        return Some(crate::shadersaver::main(&argv[1..]));
    }
    let mut argv = argv;
    let mut verbose = false;
    while argv.first().is_some_and(|s| s == "-v" || s == "--verbose") {
        verbose = true;
        argv = &argv[1..];
    }
    let cmd = argv.first().map(String::as_str).unwrap_or("");
    if cmd == "--help" || cmd == "-h" {
        print!("{}", parser("").help_text());
        return Some(0);
    }
    if cmd.is_empty() {
        eprint!(
            "{}pin: error: the following arguments are required: cmd\n",
            parser("").usage()
        );
        return Some(2);
    }
    if ![
        "new", "art", "check", "build", "package", "run", "sdk", "add", "remove", "update", "libs",
        "vendor", "doctor", "stores", "search", "info", "lib", "shaders",
    ]
    .contains(&cmd)
    {
        if cmd == "publish" {
            return None;
        }
        let choices = crate::argp::choice_list(
            &[
                "doctor", "new", "build", "package", "art", "vendor", "run", "publish", "stores",
                "check", "sdk", "shaders", "add", "remove", "update", "libs", "search", "info",
                "lib",
            ],
            false,
        );
        eprint!(
            "{}pin: error: argument cmd: invalid choice: {} (choose from {choices})\n",
            parser("").usage(),
            crate::pyjson::pyrepr(&json!(cmd))
        );
        return Some(2);
    }
    let p = parser(cmd);
    let a = match p.parse(&argv[1..], false) {
        Ok(Outcome::Args(a)) => a,
        Ok(Outcome::Help) => {
            print!("{}", p.help_text());
            return Some(0);
        }
        Err(crate::argp::Error(e)) => {
            let p = if e.starts_with("unrecognized arguments:") {
                parser("")
            } else {
                p
            };
            eprint!("{}{}: error: {e}\n", p.usage(), p.prog);
            return Some(2);
        }
    };
    let result = match cmd {
        "stores" => crate::stores::run(&a),
        "doctor" => doctor(),
        "shaders" => {
            return Some(crate::shaders::main(&[]));
        }
        "vendor" => vendor(&a),
        "add" | "remove" | "update" | "libs" | "search" | "info" | "lib" => {
            crate::libraries::command(cmd, &a, verbose)
        }
        "new" => new(&a),
        "art" => {
            abs(Path::new(a.get("dir").unwrap_or("."))).and_then(|dir| art(&dir, a.flag("force")))
        }
        "check" => crate::elf::check(Path::new(a.get("elf").unwrap()), false).map(|_| ()),
        "sdk" => crate::build::Toolchain::new(verbose)
            .and_then(|tc| crate::build::sdk_libs(&tc, a.flag("force"))),
        "build" | "package" | "run" => (|| -> R<()> {
            let dir = abs(Path::new(a.get("dir").unwrap_or(".")))?;
            let (proj, _) = crate::build::project(&dir, a.get("art"), a.flag("locked"), verbose)?;
            if cmd != "build" {
                if let Some(built) = proj["_libs"]["built"].as_array() {
                    let packages = built.iter().map(|b| b["p"].clone()).collect::<Vec<_>>();
                    crate::libraries::license_report(&proj, &packages, true)?;
                }
                let (package, _) =
                    crate::package::build(&dir.join("build/pkg"), Some(&dir.join("dist")), false)?;
                if cmd == "run" {
                    let dest = if let Some(dest) = a.get("to") {
                        PathBuf::from(dest)
                    } else if let Some(card) = a.get("card") {
                        Path::new(card).join("pinstant/inbox")
                    } else {
                        return Err("pin run needs --card <drive or mount point> or --to <folder> (see docs/getting-started.md)".into());
                    };
                    fs::create_dir_all(&dest).map_err(err)?;
                    fs::copy(&package, dest.join(package.file_name().unwrap())).map_err(err)?;
                    println!(
                        "pin: copied {} -> {}",
                        package.file_name().unwrap().to_string_lossy(),
                        dest.display()
                    );
                    println!("pin: put the card in the console; the dashboard offers to install packages from the inbox.");
                }
            }
            Ok(())
        })(),
        _ => unreachable!(),
    };
    Some(match result {
        Ok(()) => 0,
        Err(e) => {
            eprintln!("pin: error: {e}");
            1
        }
    })
}
