// SPDX-License-Identifier: MIT
//! Native freestanding C/C++/Rust build driver; no host linker enters an app.
use crate::project::{self, err, strings, strval, R};
use serde_json::{json, Value};
use std::{
    fs,
    path::{Path, PathBuf},
    process::{Command, Stdio},
    time::{SystemTime, UNIX_EPOCH},
};
pub struct Toolchain {
    pub cc: PathBuf,
    pub ld: PathBuf,
    pub ar: PathBuf,
    pub include: PathBuf,
    pub verbose: bool,
}
fn response_text(args: &[String]) -> R<String> {
    let mut text = String::new();
    for arg in args {
        if arg.contains('\0') {
            return Err("NUL in tool argument".into());
        }
        text.push('"');
        for ch in arg.chars() {
            if ch == '\\' || ch == '"' {
                text.push('\\');
            }
            text.push(ch);
        }
        text.push_str("\"\n");
    }
    Ok(text)
}
fn needs_response_file(exe: &Path, args: &[String], windows: bool) -> bool {
    // Conservative upper bound for Windows argv quoting and UTF-16 expansion.
    windows
        && exe.as_os_str().to_string_lossy().encode_utf16().count()
            + 3
            + args
                .iter()
                .map(|s| s.encode_utf16().count() * 2 + 3)
                .sum::<usize>()
            > 24000
}
pub fn find(name: &str) -> Option<PathBuf> {
    let mut dirs = vec![];
    if let Some(p) = std::env::var_os("PIN_LLVM") {
        dirs.push(PathBuf::from(p));
    }
    if let Some(path) = std::env::var_os("PATH") {
        if cfg!(windows) {
            // Match shutil.which/os.pathsep even when one unrelated PATH entry
            // contains an unmatched quote; split_paths would swallow the rest.
            dirs.extend(
                path.to_string_lossy()
                    .split(';')
                    .filter(|s| !s.is_empty())
                    .map(|s| PathBuf::from(s.trim_matches('"'))),
            );
        } else {
            dirs.extend(std::env::split_paths(&path));
        }
    }
    if cfg!(windows) {
        dirs.push(PathBuf::from("C:/Program Files/LLVM/bin"));
    } else {
        dirs.extend(
            [
                "/opt/homebrew/opt/llvm/bin",
                "/usr/local/opt/llvm/bin",
                "/usr/lib/llvm-18/bin",
                "/usr/lib/llvm-17/bin",
            ]
            .map(PathBuf::from),
        );
    }
    for dir in &dirs {
        for suffix in if cfg!(windows) {
            vec![".exe", ""]
        } else {
            vec![""]
        } {
            let p = dir.join(format!("{name}{suffix}"));
            if p.is_file() {
                return Some(p);
            }
        }
    }
    for v in (14..=20).rev() {
        for dir in &dirs {
            let p = dir.join(format!("{name}-{v}"));
            if p.is_file() {
                return Some(p);
            }
        }
    }
    None
}
impl Toolchain {
    pub fn new(verbose: bool) -> R<Self> {
        let tools = ["clang", "ld.lld", "llvm-ar"];
        let found: Vec<_> = tools.iter().map(|s| find(s)).collect();
        let missing: Vec<_> = tools
            .iter()
            .zip(&found)
            .filter(|(_, p)| p.is_none())
            .map(|(s, _)| *s)
            .collect();
        if !missing.is_empty() {
            return Err(format!("LLVM tools not found: {}. Install LLVM (https://github.com/llvm/llvm-project/releases; Windows: winget install LLVM.LLVM; Debian/Ubuntu: apt install clang lld llvm; macOS: brew install llvm lld) or set PIN_LLVM.",missing.join(", ")));
        }
        let cc = found[0].clone().unwrap();
        let resource = Command::new(&cc)
            .arg("-print-resource-dir")
            .output()
            .map_err(err)?;
        let include =
            PathBuf::from(String::from_utf8_lossy(&resource.stdout).trim()).join("include");
        Ok(Self {
            cc,
            ld: found[1].clone().unwrap(),
            ar: found[2].clone().unwrap(),
            include,
            verbose,
        })
    }
    pub fn version(&self) -> R<String> {
        let output = Command::new(&self.cc)
            .arg("--version")
            .output()
            .map_err(err)?;
        Ok(String::from_utf8_lossy(&output.stdout)
            .lines()
            .next()
            .unwrap_or("")
            .into())
    }
    pub fn base(&self) -> R<Vec<String>> {
        let sdk = project::sdk()?;
        Ok(vec![
            "--target=aarch64-none-elf".into(),
            "-mcpu=cortex-a72".into(),
            "-fPIE".into(),
            "-fvisibility=hidden".into(),
            "-nostdinc".into(),
            "-isystem".into(),
            self.include.display().to_string(),
            "-isystem".into(),
            sdk.join("runtime/libc/include").display().to_string(),
            "-I".into(),
            sdk.join("include").display().to_string(),
            "-ffunction-sections".into(),
            "-fdata-sections".into(),
            "-fno-math-errno".into(),
            "-g0".into(),
        ])
    }
    pub fn run(&self, exe: &Path, args: &[String]) -> R<()> {
        if self.verbose {
            println!("  $ {} {}", exe.display(), args.join(" "));
        }
        let status = if needs_response_file(exe, args, cfg!(windows)) {
            let dir = tempfile::Builder::new()
                .prefix("pinstant-rsp-")
                .tempdir()
                .map_err(err)?;
            let rsp = dir.path().join("args.rsp");
            fs::write(&rsp, response_text(args)?).map_err(err)?;
            Command::new(exe)
                .arg("--rsp-quoting=posix")
                .arg(format!("@{}", rsp.display()))
                .status()
        } else {
            Command::new(exe).args(args).status()
        }
        .map_err(err)?;
        if !status.success() {
            return Err(format!(
                "command failed: {} (exit {})",
                exe.file_name().unwrap_or_default().to_string_lossy(),
                status.code().unwrap_or(1)
            ));
        }
        Ok(())
    }
    pub fn compile(
        &self,
        src: &Path,
        obj: &Path,
        flags: &[String],
        hdr: SystemTime,
        cxx_std: &str,
    ) -> R<bool> {
        let mut fl = vec![];
        if ["cpp", "cc", "cxx", "c++"].contains(
            &src.extension()
                .unwrap_or_default()
                .to_string_lossy()
                .to_ascii_lowercase()
                .as_str(),
        ) {
            fl.extend([
                format!("-std={cxx_std}"),
                "-fno-exceptions".into(),
                "-fno-rtti".into(),
                "-isystem".into(),
                project::sdk()?.join("include/c++").display().to_string(),
            ]);
        }
        fl.extend_from_slice(flags);
        fl.extend([
            "-c".into(),
            src.display().to_string(),
            "-o".into(),
            obj.display().to_string(),
        ]);
        let cache = obj.with_extension("o.cmd.json");
        let command = serde_json::to_string(&(self.cc.display().to_string(), &fl)).map_err(err)?;
        if obj.is_file()
            && modified(obj) >= modified(src).max(hdr)
            && fs::read_to_string(&cache).ok().as_deref() == Some(command.as_str())
        {
            return Ok(false);
        }
        fs::create_dir_all(obj.parent().unwrap()).map_err(err)?;
        println!("  cc  {}", project::rel(src, None));
        // Remove the old success stamp first: a failed compiler can truncate
        // its output while leaving it newer than its dependencies.
        let _ = fs::remove_file(&cache);
        self.run(&self.cc, &fl)?;
        fs::write(cache, command).map_err(err)?;
        Ok(true)
    }
}
pub fn modified(path: &Path) -> SystemTime {
    path.metadata()
        .and_then(|m| m.modified())
        .unwrap_or(UNIX_EPOCH)
}
pub fn newest(paths: &[PathBuf]) -> SystemTime {
    paths
        .iter()
        .map(|p| modified(p))
        .max()
        .unwrap_or(UNIX_EPOCH)
}
pub fn glob_paths(root: &Path, pattern: &str) -> R<Vec<PathBuf>> {
    let pattern = if Path::new(pattern).is_absolute() {
        pattern.to_string()
    } else {
        root.join(pattern).to_string_lossy().to_string()
    }
    .replace('\\', "/");
    let mut paths = glob::glob(&pattern)
        .map_err(err)?
        .collect::<Result<Vec<_>, _>>()
        .map_err(err)?;
    paths.sort();
    Ok(paths)
}
pub fn sdk_headers() -> R<Vec<PathBuf>> {
    let sdk = project::sdk()?;
    let mut out = glob_paths(&sdk, "include/**/*.h")?;
    out.extend(glob_paths(&sdk, "runtime/**/*.h")?);
    Ok(out)
}
pub fn sdk_libs(tc: &Toolchain, force: bool) -> R<()> {
    let sdk = project::sdk()?;
    let definitions = project::templates();
    let mut headers = sdk_headers()?;
    headers.push(sdk.join("tools/pin.py"));
    let hdr = newest(&headers);
    let out = sdk.join("lib/aarch64");
    fs::create_dir_all(&out).map_err(err)?;
    for (name, spec) in definitions["LIBS"].as_object().unwrap() {
        let mut sources = vec![];
        for pattern in spec[0].as_array().unwrap() {
            sources.extend(glob_paths(&sdk, pattern.as_str().unwrap())?);
        }
        sources.sort();
        let archive = out.join(format!("lib{name}.a"));
        let objdir = sdk.join("build/sdk").join(name);
        let mut flags = tc.base()?;
        flags.extend(spec[1].as_array().unwrap().iter().map(|f| {
            let f = f.as_str().unwrap();
            if f.starts_with("runtime") {
                sdk.join(f).display().to_string()
            } else {
                f.into()
            }
        }));
        let mut changed = force || !archive.is_file();
        let mut objects = vec![];
        for source in sources {
            let obj = objdir.join(format!(
                "{}.o",
                source.file_name().unwrap().to_string_lossy()
            ));
            changed |= tc.compile(&source, &obj, &flags, hdr, "c++17")?;
            objects.push(obj);
        }
        if changed || newest(&objects) > modified(&archive) {
            if archive.exists() {
                fs::remove_file(&archive).map_err(err)?;
            }
            println!("  ar  lib/aarch64/lib{name}.a");
            let mut args = vec!["rcs".into(), archive.display().to_string()];
            args.extend(objects.iter().map(|p| p.display().to_string()));
            tc.run(&tc.ar, &args)?;
        }
    }
    Ok(())
}
pub fn copy_tree(src: &Path, dest: &Path) -> R<()> {
    fs::create_dir_all(dest).map_err(err)?;
    let mut entries = fs::read_dir(src)
        .map_err(err)?
        .collect::<Result<Vec<_>, _>>()
        .map_err(err)?;
    entries.sort_by_key(|e| e.file_name());
    for e in entries {
        let ty = e.file_type().map_err(err)?;
        if ty.is_symlink() {
            return Err(format!("symlink refused: {}", e.path().display()));
        }
        if ty.is_dir() {
            copy_tree(&e.path(), &dest.join(e.file_name()))?;
        } else {
            fs::copy(e.path(), dest.join(e.file_name())).map_err(err)?;
        }
    }
    Ok(())
}
fn package_dir(dir: &Path) -> R<PathBuf> {
    let pkg = dir.join("build/pkg");
    if pkg.exists() {
        let resolved = fs::canonicalize(&pkg).map_err(err)?;
        let root = fs::canonicalize(dir).map_err(err)?;
        if !resolved.starts_with(&root) || resolved == root {
            return Err("build/pkg resolves outside the project".into());
        }
        fs::remove_dir_all(&resolved).map_err(err)?;
    }
    fs::create_dir_all(&pkg).map_err(err)?;
    Ok(pkg)
}
pub fn stage(dir: &Path, proj: &Value, elf: Option<&Path>) -> R<()> {
    let pkg = package_dir(dir)?;
    if let Some(elf) = elf {
        fs::copy(elf, pkg.join("game.elf")).map_err(err)?;
    }
    for item in proj["build"]["data"]
        .as_array()
        .map(Vec::as_slice)
        .unwrap_or(&[])
    {
        let from = strval(item, "from", "");
        let to = strval(item, "to", ".");
        if to != "." && !crate::package::safe_rel(to.trim_end_matches('/')) {
            return Err(format!(
                "build.data: \"to\" escapes the package: {}",
                crate::pyjson::pyrepr(item)
            ));
        }
        let src = dir.join(from);
        let dst = pkg.join(to);
        if src.is_dir() {
            copy_tree(&src, &dst)?;
        } else if src.is_file() {
            let basename = src.file_name().unwrap().to_string_lossy();
            if to.ends_with(basename.as_ref()) {
                fs::create_dir_all(dst.parent().unwrap()).map_err(err)?;
                fs::copy(&src, &dst).map_err(err)?;
            } else {
                fs::create_dir_all(&dst).map_err(err)?;
                fs::copy(&src, dst.join(src.file_name().unwrap())).map_err(err)?;
            }
        } else {
            return Err(format!("build.data: \"{from}\" not found"));
        }
    }
    let mut media = dir.join(strval(&proj["build"], "media_dir", "media"));
    let selected = proj["_art"]
        .as_str()
        .or_else(|| proj["build"]["default_art"].as_str());
    let mut append = None;
    if let Some(name) = selected.filter(|n| !["", "original", "default"].contains(n)) {
        let variant = &proj["build"]["media_variants"][name];
        if !variant.is_object() {
            let variants = proj["build"]["media_variants"]
                .as_object()
                .map(|m| m.keys().cloned().collect::<Vec<_>>())
                .unwrap_or_default();
            return Err(format!(
                "--art {name}: no build.media_variants.{name} in pin.json (have: original{}{})",
                if variants.is_empty() { "" } else { ", " },
                variants.join(", ")
            ));
        }
        let mut generated = true;
        let command = strings(variant, "generate");
        if !command.is_empty() {
            println!("  art ({name}): {}", command.join(" "));
            let status = Command::new(&command[0])
                .args(&command[1..])
                .current_dir(dir)
                .status()
                .map_err(err)?;
            if !status.success() {
                if proj["_art"].is_string() {
                    return Err(format!("--art {name}: generator failed"));
                }
                println!("pin: WARNING: default art \"{name}\" could not be made; using the original art (pass --art {name} to make this an error, --art original to silence it)");
                generated = false;
            }
        }
        if generated {
            println!("  art: {name}");
            media = dir.join(
                variant["dir"]
                    .as_str()
                    .map(str::to_string)
                    .unwrap_or_else(|| format!("media-{name}")),
            );
            append = variant["description_append"].as_str().map(str::to_string);
        }
    }
    if media.is_dir() {
        copy_tree(&media, &pkg.join("media"))?;
    }
    let sdk = project::sdk()?;
    let extra = strings(&proj["build"], "licenses");
    if elf.is_some() || !extra.is_empty() {
        fs::create_dir_all(pkg.join("licenses")).map_err(err)?;
    }
    if elf.is_some() {
        fs::copy(sdk.join("LICENSE"), pkg.join("licenses/pinstant-sdk.txt")).map_err(err)?;
        if strings(&proj["build"], "libs")
            .iter()
            .any(|s| s == "pgl-gles")
        {
            fs::copy(
                sdk.join("runtime/pgl-gles/MESA-LICENSE.rst"),
                pkg.join("licenses/mesa-gles.txt"),
            )
            .map_err(err)?;
            fs::copy(
                sdk.join("prebuilt/pgl-gles/debian-gcc-11-copyright.txt"),
                pkg.join("licenses/libstdc++-gcc-runtime.txt"),
            )
            .map_err(err)?;
        }
        if strings(&proj["build"], "libs")
            .iter()
            .any(|s| s == "pinhttp" || s == "pinmm")
        {
            fs::copy(
                sdk.join("runtime/mbedtls/LICENSE"),
                pkg.join("licenses/mbedtls.txt"),
            )
            .map_err(err)?;
            fs::copy(
                sdk.join("runtime/libpinhttp/ca/README.md"),
                pkg.join("licenses/ca-roots-MPL-2.0.txt"),
            )
            .map_err(err)?;
        }
    }
    for extra in extra {
        let src = dir.join(extra);
        fs::copy(&src, pkg.join("licenses").join(src.file_name().unwrap())).map_err(err)?;
    }
    crate::libraries::stage_licenses(proj, &pkg)?;
    let mut m = proj["manifest"].clone();
    let (major, minor) = project::abi()?;
    if elf.is_some() {
        m["entry"] = json!("game.elf");
        m["sdk_api"] = json!(major);
        let min = proj["build"]
            .get("abi_min_minor")
            .map(Value::as_u64)
            .unwrap_or(Some(minor as u64))
            .ok_or_else(|| format!("build.abi_min_minor must be an integer 0..{minor}"))?;
        if min > minor as u64 {
            return Err(format!("build.abi_min_minor must be an integer 0..{minor}"));
        }
        m["abi"] = json!({"major":major,"minor":min});
    } else {
        for k in ["entry", "sdk_api", "abi"] {
            m.as_object_mut().unwrap().shift_remove(k);
        }
    }
    let minimum = proj["sdk_min"]
        .as_str()
        .filter(|s| !s.trim().is_empty())
        .or_else(|| proj["sdk"].as_str().filter(|s| !s.trim().is_empty()))
        .map(|s| s.trim().to_string())
        .unwrap_or(project::version()?);
    m["sdk_min"] = json!(minimum);
    m["sdk_version"] = m["sdk_min"].clone();
    m["sdk_built"] = json!(project::built()?);
    // Previews (mirrors tools/pin.py preview_features): features the project declares, without
    // those that have left preview (Vulkan, in rc16). No SDK library is a preview now.
    let mut previews: Vec<String> = vec![];
    if let Some(items) = proj["manifest"]["preview"].as_array() {
        for item in items {
            let name = item.as_str().map(str::to_string).unwrap_or_else(|| item.to_string());
            if name != "vulkan" && !previews.contains(&name) {
                previews.push(name);
            }
        }
    }
    if let Some(map) = m.as_object_mut() {
        if previews.is_empty() {
            map.remove("preview");
        } else {
            map.insert("preview".into(), json!(previews));
        }
    }
    if m.get("media").is_none() {
        m["media"] = project::templates()["DEFAULT_MEDIA"].clone();
    }
    if let Some(append) = append {
        m["description"] =
            json!(strval(&m, "description", "").trim_end().to_string() + "\n\n" + &append);
    }
    m.as_object_mut().unwrap().shift_remove("files");
    fs::write(
        pkg.join("manifest.json"),
        crate::pyjson::dumps_unicode(&m, Some(2)) + "\n",
    )
    .map_err(err)?;
    let errors = crate::package::validate(&m, Some(&pkg));
    if !errors.is_empty() {
        for e in errors {
            eprintln!("pin: {e}");
        }
        return Err("manifest is not valid (fix pin.json \"manifest\")".into());
    }
    let kind = if elf.is_none() {
        format!(
            "engine-run {}, format {}",
            if m.get("type").and_then(Value::as_str) == Some("app") { "screensaver" } else { "game" },
            strval(&m["requires"], "format", "")
        )
    } else {
        format!(
            "{}, sdk_api {}, ABI {}.{}",
            strval(&m, "type", "game"),
            m["sdk_api"],
            m["abi"]["major"],
            m["abi"]["minor"]
        )
    };
    println!(
        "pin: staged build/pkg/ ({} v{}, {kind}, SDK {}, needs SDK {})",
        strval(&m, "id", ""),
        m["version"],
        strval(&m, "sdk_built", ""),
        strval(&m, "sdk_min", "")
    );
    Ok(())
}
fn rust_crate(dir: &Path, b: &Value, verbose: bool) -> R<Vec<PathBuf>> {
    let cargo=find("cargo").ok_or("cargo not found: install Rust (https://rustup.rs), then: rustup target add aarch64-unknown-none")?;
    let crate_dir = project::abs(&dir.join(strval(b, "cargo", ".")))?;
    if !crate_dir.join("Cargo.toml").is_file() {
        return Err(format!(
            "build.cargo: no Cargo.toml in {}",
            crate_dir.display()
        ));
    }
    let mut rustflags = vec![
        "-C".into(),
        "relocation-model=pie".into(),
        "-C".into(),
        "target-cpu=cortex-a72".into(),
    ];
    rustflags.extend(strings(b, "rustflags"));
    let mut args = vec![
        "build".into(),
        "--release".into(),
        "--target".into(),
        "aarch64-unknown-none".into(),
        "--message-format=json-render-diagnostics".into(),
    ];
    args.extend(strings(b, "cargo_args"));
    println!(
        "  cargo {}",
        if strval(b, "cargo", ".") == "." {
            crate_dir
                .file_name()
                .unwrap_or_default()
                .to_string_lossy()
                .into_owned()
        } else {
            strval(b, "cargo", ".").to_string()
        }
    );
    if verbose {
        println!("  $ {} {}", cargo.display(), args.join(" "));
    }
    let output = Command::new(cargo)
        .args(args)
        .current_dir(&crate_dir)
        .env("CARGO_TARGET_DIR", dir.join("build/cargo"))
        .env("RUSTFLAGS", rustflags.join(" "))
        .env("CARGO_PROFILE_RELEASE_PANIC", "abort")
        .env_remove("CARGO_ENCODED_RUSTFLAGS")
        .stderr(Stdio::inherit())
        .output()
        .map_err(err)?;
    if !output.status.success() {
        return Err(format!("cargo build failed (exit {}); \"can't find crate for `core`\" means: rustup target add aarch64-unknown-none",output.status.code().unwrap_or(1)));
    }
    let mut libs = vec![];
    for line in String::from_utf8_lossy(&output.stdout).lines() {
        if let Ok(msg) = serde_json::from_str::<Value>(line) {
            if msg["reason"] == "compiler-artifact"
                && strings(&msg["target"], "crate_types")
                    .iter()
                    .any(|s| s == "staticlib")
            {
                libs = strings(&msg, "filenames")
                    .into_iter()
                    .filter(|p| p.ends_with(".a"))
                    .map(PathBuf::from)
                    .collect();
            }
        }
    }
    libs.pop().map(|p|vec![p]).ok_or("cargo built no staticlib: set crate-type = [\"staticlib\"] in [lib] of Cargo.toml (docs/rust.md)".into())
}
// Use the exact same hash-pinned static archive as the Python tool.
fn ensure_gles(sdk: &Path) -> R<()> {
    use std::io::{Read, Write};
    let base = sdk.join("prebuilt/pgl-gles");
    let prov: Value = serde_json::from_slice(&fs::read(base.join("provenance.json")).map_err(err)?)
        .map_err(err)?;
    let lib = &prov["library"];
    let expected = lib["sha256"].as_str().ok_or("missing GLES hash")?;
    let size = lib["bytes"].as_u64().ok_or("missing GLES size")?;
    let dir = sdk.join("lib/aarch64");
    let archive = dir.join("libpgl-gles.a");
    if archive.is_file()
        && crate::util::sha256_file(&archive.to_string_lossy()).map_err(err)? == expected
    {
        return Ok(());
    }
    let zst = fs::read(base.join("aarch64/libpgl-gles.a.zst")).map_err(err)?;
    if crate::util::sha256_hex(&zst)
        != lib["zst_sha256"]
            .as_str()
            .ok_or("missing GLES compressed hash")?
    {
        return Err("bad GLES archive hash, restore prebuilt/pgl-gles".into());
    }
    let mut data = Vec::new();
    zstd::stream::read::Decoder::new(&zst[..])
        .map_err(err)?
        .take(size.saturating_add(1))
        .read_to_end(&mut data)
        .map_err(err)?;
    if data.len() as u64 != size || crate::util::sha256_hex(&data) != expected {
        return Err("bad GLES library hash, restore prebuilt/pgl-gles".into());
    }
    fs::create_dir_all(&dir).map_err(err)?;
    let mut tmp = tempfile::NamedTempFile::new_in(&dir).map_err(err)?;
    tmp.write_all(&data).map_err(err)?;
    tmp.persist(archive).map_err(err)?;
    println!("  unpack lib/aarch64/libpgl-gles.a");
    Ok(())
}
pub fn project(
    dir: &Path,
    art: Option<&str>,
    locked: bool,
    verbose: bool,
) -> R<(Value, Option<Value>)> {
    let mut proj = project::load(dir)?;
    project::sdk_check(&proj)?;
    if strings(&proj["build"], "libs").iter().any(|s| s == "pinvulkan") {
        // Vulkan projects (unpacking and checking the shipped driver, the manifest's driver
        // record) are built by the Python reference tool for now.
        return Err("this project uses Vulkan (build.libs \"pinvulkan\"), which the native pin does not build yet: run the Python reference tool (PIN_PY=1 pin ..., or python tools/pin.py ...). See docs/vulkan.md".into());
    }
    if let Some(art) = art {
        proj["_art"] = json!(art);
    }
    // also a data-only screensaver run by an engine ("type": "app" + "requires"): docs/shader-savers.md
    if ["game", "app"].contains(&strval(&proj["manifest"], "type", "game"))
        && proj["manifest"].get("requires").is_some()
    {
        println!(
            "pin: {} is an engine-run game (format \"{}\"): nothing to compile",
            strval(&proj["manifest"], "id", ""),
            strval(&proj["manifest"]["requires"], "format", "")
        );
        stage(dir, &proj, None)?;
        return Ok((proj, None));
    }
    let tc = Toolchain::new(verbose)?;
    sdk_libs(&tc, false)?;
    let lock = crate::libraries::resolve(dir, &proj, None, locked, false, false)?;
    let dep_built = crate::libraries::build(&tc, dir, &proj, &lock)?;
    crate::libraries::effective_abi(&mut proj, &lock);
    let dep_packages: Vec<_> = dep_built.iter().map(|b| b.package.clone()).collect();
    let dep_lgpl = crate::libraries::license_report(&proj, &dep_packages, false)?;
    let sdk = project::sdk()?;
    let b = &proj["build"];
    let mut sources = vec![];
    let patterns = b
        .get("sources")
        .map(|_| strings(b, "sources"))
        .unwrap_or_else(|| {
            if b["lang"] == "rust" {
                vec![]
            } else {
                vec!["src/*.c".into()]
            }
        });
    for pat in patterns {
        let matches = glob_paths(dir, &pat)?;
        if matches.is_empty() {
            return Err(format!("build.sources: \"{pat}\" matches nothing"));
        }
        sources.extend(matches);
    }
    let mut flags = tc.base()?;
    flags.push("-O2".into());
    for inc in strings(b, "include") {
        flags.extend(["-I".into(), dir.join(inc).display().to_string()]);
    }
    let mut dep_inc = vec![];
    for library in &dep_built {
        for inc in &library.public_includes {
            if !dep_inc.contains(inc) {
                dep_inc.push(inc.clone());
                flags.extend(["-isystem".into(), inc.display().to_string()]);
            }
        }
        for define in &library.public_defines {
            let flag = format!("-D{define}");
            if !flags.contains(&flag) {
                flags.push(flag);
            }
        }
    }
    flags.extend(
        strings(b, "defines")
            .into_iter()
            .map(|s| "-D".to_string() + &s),
    );
    flags.extend(strings(b, "cflags"));
    flags.extend([
        "-DPINSTANT=1".into(),
        format!("-DPIN_GAME_ID=\"{}\"", strval(&proj["manifest"], "id", "")),
    ]);
    let out = dir.join("build");
    let objdir = out.join("obj");
    let mut headers = sdk_headers()?;
    headers.extend(glob_paths(dir, "**/*.h")?);
    headers.extend(glob_paths(dir, "**/*.hpp")?);
    headers.push(dir.join("pin.json"));
    let hdr = newest(&headers);
    let mut objects = vec![];
    for src in sources {
        let rel = project::rel(&src, Some(dir))
            .replace(':', "")
            .replace(['/', '\\'], "_")
            .replace("..", "up");
        let obj = objdir.join(rel + ".o");
        tc.compile(&src, &obj, &flags, hdr, strval(b, "cxx_std", "c++17"))?;
        objects.push(obj);
    }
    let note = objdir.join("_pin_note.o");
    let mut note_flags = tc.base()?;
    note_flags.extend([
        "-O2".into(),
        format!(
            "-DPIN_STACK_SIZE={}",
            b["stack_size"].as_u64().unwrap_or(1 << 20)
        ),
    ]);
    if let Some(min) = b.get("abi_min_minor") {
        note_flags.push(format!("-DPIN_ABI_MIN_MINOR={min}"));
    }
    tc.compile(
        &sdk.join("runtime/libpin/pin_note.c"),
        &note,
        &note_flags,
        hdr,
        "c++17",
    )?;
    if !dep_inc.is_empty() {
        std::env::set_var(
            "PIN_DEPS_INCLUDE",
            std::env::join_paths(&dep_inc).map_err(err)?,
        );
    }
    let mut libraries = if b["lang"] == "rust" {
        rust_crate(dir, b, verbose)?
    } else {
        vec![]
    };
    libraries.extend(dep_built.iter().map(|b| b.archive.clone()));
    let requested = strings(b, "libs");
    if requested.iter().any(|s| s == "pgl-gles") {
        if requested.iter().any(|s| s == "pgl" || s == "pinvulkan") {
            return Err(
                "choose one graphics library: pgl-gles cannot be linked with pgl or pinvulkan"
                    .into(),
            );
        }
        ensure_gles(&sdk)?;
    }
    let definitions = project::templates();
    let mut linked: Vec<String> = vec![];
    for name in [
        "pinui", "pinshell", "pinmm", "pinhttp", "pinsys", "pgl", "pgl-gles",
    ] {
        if requested.iter().any(|s| s == name) {
            for lib in definitions["LIB_LINK"][name].as_array().unwrap() {
                let lib = lib.as_str().unwrap().to_string();
                if !linked.contains(&lib) {
                    linked.push(lib);
                }
            }
        }
    }
    let unknown: Vec<_> = requested
        .iter()
        .filter(|s| definitions["LIB_LINK"].get(s.as_str()).is_none())
        .cloned()
        .collect();
    if !unknown.is_empty() {
        return Err(format!(
            "build.libs: unknown SDK libraries {} (known: pgl, pgl-gles, pinhttp, pinmm, pinshell, pinsys, pinui)",
            crate::pyjson::pyrepr(&json!(unknown))
        ));
    }
    linked.extend(["pin".into(), "c".into(), "m".into()]);
    libraries.extend(
        linked
            .iter()
            .map(|s| sdk.join("lib/aarch64").join(format!("lib{s}.a"))),
    );
    let elf = out.join("game.elf");
    println!("  ld  build/game.elf");
    let mut args = [
        "-pie",
        "--no-dynamic-linker",
        "-z",
        "max-page-size=4096",
        "-z",
        "norelro",
        "--pack-dyn-relocs=none",
        "--gc-sections",
        "--hash-style=sysv",
        "-nostdlib",
        "-T",
    ]
    .map(str::to_string)
    .to_vec();
    args.extend([
        sdk.join("ldscripts/pinstant.ld").display().to_string(),
        "-e".into(),
        "_pin_start".into(),
        "-Map".into(),
        out.join("game.map").display().to_string(),
        "-o".into(),
        elf.display().to_string(),
    ]);
    args.extend(objects.iter().map(|p| p.display().to_string()));
    args.extend([note.display().to_string(), "--start-group".into()]);
    args.extend(libraries.iter().map(|p| p.display().to_string()));
    args.push("--end-group".into());
    args.extend(strings(b, "ldflags"));
    let mut objs = objects.clone();
    objs.push(note.clone());
    let info = json!({"built":dep_built.iter().map(|b| json!({"p":b.package,"meta":b.meta,"dir":b.directory,"archive":b.archive})).collect::<Vec<_>>(),"lgpl":dep_lgpl,"link":{"objs":objs,"sdk":project::version()?,"sdk_libs":linked.iter().map(|s|format!("lib{s}.a")).collect::<Vec<_>>(),"ldflags":strings(b,"ldflags")}});
    proj["_libs"] = info;
    tc.run(&tc.ld, &args)?;
    let facts = crate::elf::check(&elf, false)?;
    stage(dir, &proj, Some(&elf))?;
    Ok((proj, Some(facts)))
}

#[cfg(test)]
mod response_tests {
    use super::*;
    #[test]
    fn llvm_response_quotes_and_limits() {
        assert_eq!(
            response_text(&["".into(), "a b".into(), "C:\\a\\".into(), "a\"b".into()]).unwrap(),
            "\"\"\n\"a b\"\n\"C:\\\\a\\\\\"\n\"a\\\"b\"\n"
        );
        assert!(response_text(&["a\0b".into()]).is_err());
        assert!(needs_response_file(
            Path::new("clang"),
            &["é".repeat(15000)],
            true
        ));
        assert!(!needs_response_file(
            Path::new("clang"),
            &["x".repeat(50000)],
            false
        ));
        assert!(!needs_response_file(
            Path::new("clang"),
            &["tiny".into()],
            true
        ));
    }
    #[test]
    fn actual_llvm_response_matches_direct_arguments() {
        let Some(cc) = find("clang") else {
            return;
        };
        let dir = tempfile::tempdir().unwrap();
        let src = dir.path().join("spaces é.c");
        fs::write(&src, "TEXT\n").unwrap();
        let args = vec![
            "-E".into(),
            "-P".into(),
            "-x".into(),
            "c".into(),
            "-DTEXT=\"space é back\\\\slash quote\\\"end\"".into(),
            src.display().to_string(),
        ];
        let direct = Command::new(&cc).args(&args).output().unwrap();
        let rsp = dir.path().join("args.rsp");
        fs::write(&rsp, response_text(&args).unwrap()).unwrap();
        let saved = Command::new(&cc)
            .arg("--rsp-quoting=posix")
            .arg(format!("@{}", rsp.display()))
            .output()
            .unwrap();
        assert!(direct.status.success() && saved.status.success());
        assert_eq!(direct.stdout, saved.stdout);
    }
}
