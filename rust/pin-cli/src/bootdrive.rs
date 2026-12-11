// SPDX-License-Identifier: MIT
//! Boot media preparation. Formatting commands are printed, never executed.
use crate::argp::{Args, Nargs, Opt, Outcome, Parser, Pos, Ty};
use serde_json::{json, Value};
use std::{
    fs,
    io::{self, Read},
    path::{Component, Path, PathBuf},
    process::Command,
};
const FIRMWARE: [&str; 4] = [
    "start4.elf",
    "fixup4.dat",
    "bcm2711-rpi-400.dtb",
    "bcm2711-rpi-4-b.dtb",
];
const LABEL: &str = "PINSTANTSYS";
type R<T> = Result<T, String>;
fn templates() -> Value {
    serde_json::from_str(include_str!("boot_templates.json")).unwrap()
}
fn err(e: impl std::fmt::Display) -> String {
    e.to_string()
}
fn text(v: &Value, k: &str) -> String {
    v[k].as_str().unwrap_or("").into()
}
fn val<'a>(a: &'a Args, k: &str) -> &'a str {
    a.get(k).unwrap_or("")
}
fn absolute(p: &Path) -> R<PathBuf> {
    if p.is_absolute() {
        Ok(p.to_path_buf())
    } else {
        std::env::current_dir().map(|d| d.join(p)).map_err(err)
    }
}
fn hash(p: &Path) -> R<String> {
    crate::util::sha256_file(&p.to_string_lossy()).map_err(err)
}
fn write_json(path: &Path, v: &Value) -> R<()> {
    if let Some(p) = path.parent() {
        fs::create_dir_all(p).map_err(err)?;
    }
    fs::write(path, crate::pyjson::dumps(v, Some(2)) + "\n").map_err(err)
}
fn safe_rel(p: &str) -> bool {
    !p.is_empty()
        && !p.contains('\\')
        && !p.contains(':')
        && !Path::new(p).is_absolute()
        && p.split('/').all(|s| !s.is_empty() && s != "." && s != "..")
}
fn abi(s: &str) -> R<(u64, u64)> {
    let (a, b) = s
        .split_once('.')
        .ok_or("mkbootdrive: ABI must be MAJOR.MINOR")?;
    Ok((a.parse().map_err(err)?, b.parse().map_err(err)?))
}
pub fn parse_size(s: &str) -> R<u64> {
    let s = s.trim().to_ascii_uppercase();
    let s = s.trim_end_matches('B').trim_end_matches('I');
    let last = s.chars().last().unwrap_or(' ');
    let mult = match last {
        'K' => 1u64 << 10,
        'M' => 1 << 20,
        'G' => 1 << 30,
        'T' => 1 << 40,
        _ => 1,
    };
    let n = if mult > 1 { &s[..s.len() - 1] } else { s };
    let n = n.parse::<f64>().map_err(err)?;
    if !n.is_finite() || n < 0.0 || n * mult as f64 > u64::MAX as f64 {
        return Err("mkbootdrive: invalid size".into());
    }
    Ok((n * mult as f64) as u64)
}
pub fn make_bootimg(
    path: &Path,
    firmware: &Path,
    kernel: &Path,
    version: i64,
    name: Option<&str>,
    pak0: Option<&Path>,
) -> R<Value> {
    let mut files = vec![];
    for fw in FIRMWARE {
        let src = firmware.join(fw);
        if !src.is_file() {
            return Err(format!(
                "mkbootdrive: firmware file {} missing",
                src.display()
            ));
        }
        files.push((fw.into(), fs::read(src).map_err(err)?));
    }
    let mut initramfs = "";
    if let Some(pak) = pak0 {
        files.push(("pak0.pak".into(), fs::read(pak).map_err(err)?));
        initramfs = "initramfs pak0.pak 0x18000000\n";
    }
    let cfg = text(&templates(), "CONFIG")
        .replace("{kernel}", "kernel8.img")
        .replace("{initramfs}", initramfs)
        .into_bytes();
    files.extend([
        ("config.txt".into(), cfg.clone()),
        ("tryboot.txt".into(), cfg),
        ("cmdline.txt".into(), b"pinstant.boot=img\n".to_vec()),
        ("kernel8.img".into(), fs::read(kernel).map_err(err)?),
    ]);
    let image = crate::fat::boot_image(&files, "PINSTANTBT", 65536).map_err(err)?;
    if image.len() > 180 << 20 {
        return Err(format!(
            "mkbootdrive: {} is {} bytes; boot_ramdisk takes at most 180 MB",
            path.display(),
            image.len()
        ));
    }
    fs::write(path, &image).map_err(err)?;
    let j = json!({"id":"org.pinstant.os","version":version,"version_name":name.map(str::to_string).unwrap_or_else(||version.to_string()),"format":"boot.img","sha256":hash(path)?,"size":image.len(),"kernel_sha256":hash(kernel)?,"kernel_size":kernel.metadata().map_err(err)?.len(),"built":crate::util::now_s()});
    write_json(&path.with_extension("json"), &j)?;
    Ok(j)
}
fn files(root: &Path) -> R<Vec<PathBuf>> {
    fn visit(root: &Path, path: &Path, out: &mut Vec<PathBuf>) -> R<()> {
        let mut entries = fs::read_dir(path)
            .map_err(err)?
            .collect::<Result<Vec<_>, _>>()
            .map_err(err)?;
        entries.sort_by_key(|e| e.file_name());
        for e in entries {
            let ty = e.file_type().map_err(err)?;
            if ty.is_symlink() {
                return Err(format!(
                    "mkbootdrive: symlink refused: {}",
                    e.path().display()
                ));
            }
            if ty.is_dir() {
                visit(root, &e.path(), out)?;
            } else {
                out.push(e.path().strip_prefix(root).unwrap().to_path_buf());
            }
        }
        Ok(())
    }
    let mut out = vec![];
    visit(root, root, &mut out)?;
    Ok(out)
}
fn unpack_shell(pkg: &Path, dest: &Path) -> R<Value> {
    let mut archive = tar::Archive::new(
        zstd::stream::read::Decoder::new(fs::File::open(pkg).map_err(err)?).map_err(err)?,
    );
    let mut entries = vec![];
    for entry in archive.entries().map_err(err)? {
        let mut entry = entry.map_err(err)?;
        let name = entry.path().map_err(err)?.to_string_lossy().into_owned();
        if !entry.header().entry_type().is_file() {
            continue;
        }
        if !safe_rel(&name) {
            return Err(format!("mkbootdrive: {}: bad path {name}", pkg.display()));
        }
        let mut data = vec![];
        entry.read_to_end(&mut data).map_err(err)?;
        entries.push((name, data));
    }
    let m: Value = serde_json::from_slice(
        &entries
            .iter()
            .find(|(n, _)| n == "manifest.json")
            .ok_or("mkbootdrive: shell package has no manifest.json")?
            .1,
    )
    .map_err(err)?;
    if m["type"] != "shell" {
        return Err(format!(
            "mkbootdrive: {}: not a shell package (type {})",
            pkg.display(),
            crate::pyjson::pyrepr(&m["type"])
        ));
    }
    let id = m["id"]
        .as_str()
        .ok_or("mkbootdrive: shell manifest has no id")?;
    if !safe_rel(id) || id.contains('/') {
        return Err("mkbootdrive: invalid shell id".into());
    }
    let version = m["version"]
        .as_u64()
        .filter(|v| *v > 0)
        .ok_or("mkbootdrive: invalid shell version")?;
    let out = dest.join(id).join(version.to_string());
    fs::create_dir_all(&out).map_err(err)?;
    let mut want = m["files"].as_array().cloned().unwrap_or_default();
    let mut seen = std::collections::HashSet::new();
    for (name, data) in entries {
        if !seen.insert(name.clone()) {
            return Err(format!("mkbootdrive: duplicate archive path {name}"));
        }
        let path = out.join(&name);
        fs::create_dir_all(path.parent().unwrap()).map_err(err)?;
        fs::write(&path, &data).map_err(err)?;
        if name != "manifest.json" {
            let pos = want.iter().position(|f| f["path"] == name).ok_or_else(|| {
                format!(
                    "mkbootdrive: {}: {name} does not match its manifest",
                    pkg.display()
                )
            })?;
            let spec = want.remove(pos);
            if spec["size"] != data.len() as u64 || spec["sha256"] != hash(&path)? {
                return Err(format!(
                    "mkbootdrive: {}: {name} does not match its manifest",
                    pkg.display()
                ));
            }
        }
    }
    if !want.is_empty() {
        let mut missing: Vec<_> = want.iter().map(|f| f["path"].clone()).collect();
        missing.sort_by_key(crate::pyjson::pystr);
        return Err(format!(
            "mkbootdrive: {}: missing files {}",
            pkg.display(),
            crate::pyjson::pyrepr(&json!(missing))
        ));
    }
    Ok(m)
}
fn check_core(out: &Path) -> R<()> {
    let mut bad = vec![];
    fn directories(root: &Path, dir: &Path, bad: &mut Vec<String>) -> R<()> {
        for e in fs::read_dir(dir).map_err(err)? {
            let e = e.map_err(err)?;
            if e.file_type().map_err(err)?.is_dir() {
                let p = e.path();
                let rel = p
                    .strip_prefix(root)
                    .map_err(err)?
                    .to_string_lossy()
                    .replace('\\', "/")
                    + "/";
                if ["system/shells/", "system/config/", "pinstant/"]
                    .iter()
                    .any(|prefix| rel.starts_with(prefix))
                {
                    bad.push(rel);
                }
                directories(root, &p, bad)?;
            }
        }
        Ok(())
    }
    directories(out, out, &mut bad)?;
    for rel in files(out)? {
        let p = rel.to_string_lossy().replace('\\', "/");
        if [
            "system/shell.json",
            "system/stores.json",
            "system/remote.json",
        ]
        .contains(&p.as_str())
            || ["system/shells/", "system/config/", "pinstant/"]
                .iter()
                .any(|s| p.starts_with(s))
            || rel
                .file_name()
                .unwrap_or_default()
                .to_string_lossy()
                .eq_ignore_ascii_case("pak0.pak")
        {
            bad.push(p);
        }
    }
    for need in [
        "core.json",
        "config.txt",
        "tryboot.txt",
        "os/current/kernel8.img",
        "os/current/os.json",
        "start4.elf",
        "LICENCE.broadcom",
    ] {
        if !out.join(need).is_file() {
            bad.push(format!("missing {need}"));
        }
    }
    if !bad.is_empty() {
        return Err(format!(
            "mkbootdrive: not a valid core image: {}",
            crate::pyjson::pyrepr(&json!(bad))
        ));
    }
    Ok(())
}
fn replace_output(out: &Path, sources: &[&Path]) -> R<()> {
    if !out.exists() {
        fs::create_dir_all(out).map_err(err)?;
        return Ok(());
    }
    let resolved = fs::canonicalize(out).map_err(err)?;
    if resolved
        .components()
        .filter(|c| matches!(c, Component::Normal(_)))
        .count()
        < 2
    {
        return Err("mkbootdrive: refusing to replace a root or top-level folder".into());
    }
    let cwd = fs::canonicalize(std::env::current_dir().map_err(err)?).map_err(err)?;
    if cwd.starts_with(&resolved)
        || sources
            .iter()
            .any(|p| fs::canonicalize(p).is_ok_and(|p| p.starts_with(&resolved)))
    {
        return Err(
            "mkbootdrive: output must not contain the working directory or input files".into(),
        );
    }
    // The resolved absolute deletion target is exactly the caller's named
    // output folder; source/cwd ancestors were checked above.
    fs::remove_dir_all(&resolved).map_err(err)?;
    fs::create_dir_all(out).map_err(err)
}
fn stage(a: &Args, out: &Path, quiet: bool) -> R<()> {
    let core = a.flag("core");
    let firmware = Path::new(val(a, "firmware"));
    let kernel = Path::new(val(a, "kernel"));
    let version = a.int("os_version").unwrap_or(1);
    let name = a
        .get("os_version_name")
        .map(str::to_string)
        .unwrap_or_else(|| version.to_string());
    if core
        && (!a.list("shell_pkg").is_empty()
            || a.get("shell").is_some()
            || a.get("pak0").is_some()
            || val(a, "remote") == "on"
            || a.flag("dormant"))
    {
        return Err("mkbootdrive: --core takes no --shell-pkg/--shell/--pak0/--remote on/--dormant (a core image has no dashboard, store list, remote tools or Quake data)".into());
    }
    if core && version < 1 {
        return Err("mkbootdrive: --core needs --os-version >= 1".into());
    }
    // Check every required input before replacing an old staged tree.
    for fw in FIRMWARE {
        let p = firmware.join(fw);
        if !p.is_file() {
            return Err(format!(
                "mkbootdrive: firmware file {} missing",
                p.display()
            ));
        }
    }
    if !kernel.is_file() {
        return Err(format!("mkbootdrive: kernel {} missing", kernel.display()));
    }
    if core {
        for lic in ["LICENCE.broadcom", "COPYING.linux"] {
            let path = firmware.join(lic);
            if !path.is_file() {
                return Err(format!("mkbootdrive: {} missing: a core image must carry the firmware licences (raspberrypi/firmware boot/LICENCE.broadcom and COPYING.linux)",path.display()));
            }
        }
    }
    replace_output(out, &[firmware, kernel])?;
    for fw in FIRMWARE {
        fs::copy(
            firmware.join(fw),
            out.join(format!(
                "{fw}{}",
                if a.flag("dormant") && fw == "start4.elf" {
                    ".off"
                } else {
                    ""
                }
            )),
        )
        .map_err(err)?;
    }
    for lic in ["LICENCE.broadcom", "COPYING.linux"] {
        if firmware.join(lic).is_file() {
            fs::copy(firmware.join(lic), out.join(lic)).map_err(err)?;
        }
    }
    let mut initramfs = "";
    if let Some(pak) = a.get("pak0") {
        fs::copy(pak, out.join("pak0.pak")).map_err(err)?;
        initramfs="# Quake shareware data (id1/pak0.pak) loaded into RAM at 384 MB for the kernel\ninitramfs pak0.pak 0x18000000\n";
    }
    let template = templates();
    let rd = if a.flag("bootimg") {
        text(&template, "RAMDISK")
    } else {
        String::new()
    };
    for (file, kernel) in [
        ("config.txt", "os/current/kernel8.img"),
        ("tryboot.txt", "os/next/kernel8.img"),
    ] {
        fs::write(
            out.join(file),
            rd.clone()
                + &text(&template, "CONFIG")
                    .replace("{kernel}", kernel)
                    .replace("{initramfs}", initramfs),
        )
        .map_err(err)?;
    }
    if a.flag("bootimg") {
        make_bootimg(
            &out.join("boot.img"),
            firmware,
            kernel,
            version,
            Some(&name),
            a.get("pak0").map(Path::new),
        )?;
    }
    fs::create_dir_all(out.join("os/current")).map_err(err)?;
    fs::copy(kernel, out.join("os/current/kernel8.img")).map_err(err)?;
    write_json(
        &out.join("os/current/os.json"),
        &json!({"id":"org.pinstant.os","version":version,"version_name":name,"sha256":hash(kernel)?,"size":kernel.metadata().map_err(err)?.len(),"installed":crate::util::now_s()}),
    )?;
    if core {
        for d in ["os/next", "os/previous", "system"] {
            fs::create_dir_all(out.join(d)).map_err(err)?;
        }
        let (major, minor) = abi(a.get("abi").unwrap_or("1.0"))?;
        let channel = a.get("channel").unwrap_or("dev");
        write_json(
            &out.join("core.json"),
            &json!({"format":1,"os":{"id":"org.pinstant.os","version":version,"version_name":name},"channel":channel,"abi":{"major":major,"minor":minor},"built":chrono::Utc::now().format("%Y-%m-%dT%H:%M:%SZ").to_string()}),
        )?;
        let readme = text(&template, "CORE_README")
            .replace("{version_name}", &name)
            .replace("{version}", &version.to_string())
            .replace("{channel}", channel)
            .replace("{store}", &text(&template, "DEFAULT_STORE"))
            .replace("{source}", &text(&template, "CORE_SOURCE"));
        fs::write(out.join("README.txt"), readme.replace('\n', "\r\n")).map_err(err)?;
        check_core(out)?;
        if !quiet {
            println!("mkbootdrive: staged CORE image {} (os {version} \"{name}\", {channel}; no dashboard: installed from {} on first boot)",out.display(),text(&template,"DEFAULT_STORE"));
        }
        return Ok(());
    }
    for d in ["os/next", "os/previous", "system/config", "system/shells"] {
        fs::create_dir_all(out.join(d)).map_err(err)?;
    }
    let mut shells = vec![];
    for pkg in a.list("shell_pkg") {
        shells.push(unpack_shell(Path::new(&pkg), &out.join("system/shells"))?);
    }
    let sid = a
        .get("shell")
        .map(str::to_string)
        .or_else(|| {
            shells
                .last()
                .and_then(|m| m["id"].as_str().map(str::to_string))
        })
        .unwrap_or("builtin".into());
    write_json(
        &out.join("system/shell.json"),
        &json!({"shell":sid,"version":"latest","pinned":false}),
    )?;
    write_json(
        &out.join("system/stores.json"),
        &json!([{"id":"","name":"Pinstant store","url":a.get("store").unwrap_or(crate::publish::PUBLIC),"enabled":true,"added":crate::util::now_s(),"account":null}]),
    )?;
    write_json(
        &out.join("system/remote.json"),
        &json!({"enabled":val(a,"remote")=="on","port":7800,"lan_only":true,"tokens":[]}),
    )?;
    fs::write(
        out.join("system/update.log"),
        format!(
            "{} mkbootdrive: created (os {version}, shell {sid}, remote {}{})\n",
            chrono::Utc::now().format("%Y-%m-%dT%H:%M:%SZ"),
            a.get("remote").unwrap_or("off"),
            if a.flag("dormant") { ", dormant" } else { "" }
        ),
    )
    .map_err(err)?;
    if !quiet {
        println!(
            "mkbootdrive: staged {} (shell {sid}; {} shell package(s); {})",
            out.display(),
            shells.len(),
            if a.flag("dormant") {
                "DORMANT (netboots)"
            } else {
                "bootable"
            }
        );
    }
    Ok(())
}
fn sd_image(a: &Args) -> R<()> {
    let total = parse_size(a.get("size").unwrap_or("8G"))? / 512;
    let p1 = parse_size(a.get("size_sys").unwrap_or("2048M"))? / 512;
    let p2s = 8192 + p1;
    let p2n = total.checked_sub(p2s).unwrap_or(0) / 8192 * 8192;
    if p2n < (256 << 20) / 512 {
        return Err(format!(
            "mkbootdrive: --size {} leaves no room for games after a {} system partition",
            a.get("size").unwrap_or("8G"),
            a.get("size_sys").unwrap_or("2048M")
        ));
    }
    if p2n > (32u64 << 30) / 512 {
        return Err("mkbootdrive: images over ~34 GB are not supported (FAT32 games partition); the console can erase a bigger card to exFAT".into());
    }
    let temp = tempfile::tempdir().map_err(err)?;
    let tree = if let Some(p) = a.get("tree") {
        PathBuf::from(p)
    } else {
        if a.get("firmware").is_none() || a.get("kernel").is_none() || a.get("os_version").is_none()
        {
            return Err("mkbootdrive: sd-image needs --tree DIR, or --firmware --kernel --os-version (a core image)".into());
        }
        let mut core = a.clone();
        core.set("core", "1");
        let tree = temp.path().join("core");
        stage(&core, &tree, false)?;
        tree
    };
    if !tree.join("config.txt").is_file() || !tree.join("start4.elf").is_file() {
        return Err(format!(
            "mkbootdrive: {} is not a staged tree (config.txt, start4.elf)",
            tree.display()
        ));
    }
    let out = absolute(Path::new(val(a, "out")))?;
    if out.exists() && out.is_dir() {
        return Err("mkbootdrive: image output must be a file".into());
    }
    let mut f = fs::OpenOptions::new()
        .read(true)
        .write(true)
        .create(true)
        .truncate(true)
        .open(&out)
        .map_err(err)?;
    f.set_len((p2s + p2n) * 512).map_err(err)?;
    let p1 = u32::try_from(p1).map_err(err)?;
    let p2s = u32::try_from(p2s).map_err(err)?;
    let p2n = u32::try_from(p2n).map_err(err)?;
    crate::fat::write_mbr(&mut f, &[(12, 8192, p1, true), (12, p2s, p2n, false)]).map_err(err)?;
    let used = crate::fat::build_fat32(&mut f, 8192, p1, LABEL, Some(&tree), 8, 0x50494e53)
        .map_err(err)?;
    crate::fat::build_fat32(&mut f, p2s, p2n, "PINSTANT", None, 8, 0x50494e47).map_err(err)?;
    f.sync_all().map_err(err)?;
    println!(
        "mkbootdrive: {}: {} MB image; p1 {LABEL} {} MB ({} KB used), p2 PINSTANT {} MB",
        out.display(),
        (p2s as u64 + p2n as u64) >> 11,
        p1 >> 11,
        used * 4,
        p2n >> 11
    );
    Ok(())
}
fn ps(script: &str) -> R<(bool, String, String)> {
    if !cfg!(windows) {
        return Err("mkbootdrive: Windows PowerShell disk operations require Windows".into());
    }
    let out = Command::new("powershell")
        .args(["-NoProfile", "-Command", script])
        .output()
        .map_err(err)?;
    Ok((
        out.status.success(),
        String::from_utf8_lossy(&out.stdout).trim().to_string(),
        String::from_utf8_lossy(&out.stderr).trim().to_string(),
    ))
}
fn format_cmd(cmd: &str, a: &Args) -> R<()> {
    let disk = a.int("disk").unwrap();
    let size = a.int("size").unwrap();
    let name = val(a, "name").replace('\'', "''");
    let sys_mb = parse_size(a.get("size_sys").unwrap_or("2048M"))? >> 20;
    if cmd == "sd-format-cmd" && size < (sys_mb << 20) as i64 + (1 << 30) {
        return Err(format!("mkbootdrive: a {size} byte card has no room for a {sys_mb} MB system partition and games"));
    }
    let templates: Value = serde_json::from_str(include_str!("boot_commands.json")).unwrap();
    let key = if cmd == "format-cmd" {
        "cmd_format_cmd"
    } else {
        "cmd_sd_format_cmd"
    };
    println!(
        "{}",
        templates[key]
            .as_str()
            .unwrap()
            .replace("{n}", &disk.to_string())
            .replace("{a.name}", &name)
            .replace("{a.size}", &size.to_string())
            .replace("{LABEL}", LABEL)
            .replace("{sys_mb}", &sys_mb.to_string())
            .replace(
                "{games_fs}",
                if size > (32i64 << 30) + (512 << 20) {
                    "exFAT"
                } else {
                    "FAT32"
                }
            )
    );
    Ok(())
}
fn check_disk(a: &Args) -> R<()> {
    let disk = a.int("disk").unwrap();
    let (rc,out,error)=ps(&format!("Get-Disk -Number {disk} | Select-Object Number,FriendlyName,BusType,Size,IsBoot,IsSystem | ConvertTo-Json"))?;
    if !rc || out.is_empty() {
        return Err(format!("mkbootdrive: Get-Disk {disk} failed: {error}"));
    }
    let d: Value = serde_json::from_str(&out).map_err(err)?;
    let bus = if d["BusType"] == 7 {
        "USB".into()
    } else {
        crate::pyjson::pystr(&d["BusType"])
    };
    let ok = d["FriendlyName"] == val(a, "name")
        && bus == "USB"
        && d["Size"].as_i64() == a.int("size")
        && !crate::pyjson::truthy(d.get("IsBoot"))
        && !crate::pyjson::truthy(d.get("IsSystem"));
    println!(
        "disk {disk}: {} bus={bus} size={} boot={} system={} -> {}",
        crate::pyjson::pyrepr(&d["FriendlyName"]),
        d["Size"],
        crate::pyjson::pystr(&d["IsBoot"]),
        crate::pyjson::pystr(&d["IsSystem"]),
        if ok { "MATCHES" } else { "DOES NOT MATCH" }
    );
    if ok {
        Ok(())
    } else {
        Err("mkbootdrive: disk does not match".into())
    }
}
fn drive_command(cmd: &str, a: &Args) -> R<()> {
    let letter = val(a, "drive").trim_end_matches([':', '\\', '/']);
    if letter.len() != 1 || !letter.as_bytes()[0].is_ascii_alphabetic() {
        return Err("mkbootdrive: drive must be a single drive letter".into());
    }
    let letter = letter.to_ascii_uppercase();
    if cmd == "eject" {
        let (_,out,error)=ps(&format!("$s = New-Object -ComObject Shell.Application; Write-VolumeCache -DriveLetter {letter}; $s.Namespace(17).ParseName('{letter}:').InvokeVerb('Eject'); for ($i = 0; $i -lt 20 -and (Get-Volume -DriveLetter {letter} -ErrorAction SilentlyContinue); $i++) {{ Start-Sleep 1 }}; if (Get-Volume -DriveLetter {letter} -ErrorAction SilentlyContinue) {{ 'still there' }} else {{ 'ejected' }}"))?;
        println!(
            "mkbootdrive: {letter}: {}",
            if out.is_empty() { &error } else { &out }
        );
        return if out == "ejected" {
            Ok(())
        } else {
            Err("mkbootdrive: eject failed".into())
        };
    }
    let (_, label, _) = ps(&format!(
        "(Get-Volume -DriveLetter {letter}).FileSystemLabel"
    ))?;
    if label.to_uppercase() != LABEL {
        return Err(format!(
            "mkbootdrive: {letter}: is labelled {}, not {} - refusing",
            crate::pyjson::pyrepr(&json!(label)),
            crate::pyjson::pyrepr(&json!(LABEL))
        ));
    }
    let root = PathBuf::from(format!("{letter}:\\"));
    if cmd == "write" {
        let src = absolute(Path::new(val(a, "out")))?;
        if src.starts_with(&root) {
            return Err("mkbootdrive: source is on the destination drive".into());
        }
        crate::build::copy_tree(&src, &root)?;
        fn verify(src: &Path, dst: &Path) -> R<()> {
            for e in fs::read_dir(src).map_err(err)? {
                let e = e.map_err(err)?;
                if e.path().is_dir() {
                    verify(&e.path(), &dst.join(e.file_name()))?;
                } else if hash(&e.path())? != hash(&dst.join(e.file_name()))? {
                    return Err(format!(
                        "mkbootdrive: verify FAILED: {}",
                        dst.join(e.file_name()).display()
                    ));
                }
            }
            Ok(())
        }
        verify(&src, &root)?;
        println!(
            "mkbootdrive: wrote and verified {} -> {}",
            val(a, "out"),
            root.display()
        );
    } else {
        let start = root.join("start4.elf");
        let off = root.join("start4.elf.off");
        if cmd == "arm" && off.is_file() {
            fs::rename(off, &start).map_err(err)?;
        } else if cmd == "disarm" && start.is_file() {
            fs::rename(&start, off).map_err(err)?;
        }
        println!(
            "mkbootdrive: {} is {}",
            root.display(),
            if start.is_file() {
                "BOOTABLE"
            } else {
                "dormant (netboots)"
            }
        );
    }
    Ok(())
}
fn os_package(a: &Args) -> R<()> {
    let sdk = crate::project::sdk()?;
    let st = absolute(Path::new(val(a, "out")))?;
    let kernel = absolute(Path::new(val(a, "kernel")))?;
    if kernel.starts_with(&st) || sdk.starts_with(&st) {
        return Err("mkbootdrive: staging folder contains an input".into());
    }
    if st.exists() {
        fs::remove_dir_all(&st).map_err(err)?;
    }
    fs::create_dir_all(st.join("media")).map_err(err)?;
    fs::copy(&kernel, st.join("kernel8.img")).map_err(err)?;
    let parts = val(a, "abi")
        .split('.')
        .map(str::parse::<u32>)
        .collect::<Result<Vec<_>, _>>()
        .map_err(err)?;
    if parts.len() != 2 {
        return Err("ABI must be MAJOR.MINOR".into());
    }
    let version = a.int("version").unwrap();
    let mut osj = json!({"id":"org.pinstant.os","version":version,"version_name":a.get("version_name").map(str::to_string).unwrap_or(format!("os.{version}")),"abi":{"major":parts[0],"minor":parts[1]},"sha256":hash(&kernel)?,"size":kernel.metadata().map_err(err)?.len(),"built":chrono::Utc::now().timestamp()});
    if let Some(notes) = a.get("notes") {
        osj["notes"] = json!(notes);
    }
    if !a.flag("no_ca_bundle") {
        let ca = a
            .get("ca_bundle")
            .map(PathBuf::from)
            .unwrap_or(sdk.join("runtime/libpinhttp/ca/cacert.pem"));
        let head = fs::read_to_string(&ca).map_err(err)?;
        let re = regex::Regex::new(r"as of: \w{3} (\w{3}) +(\d+) [\d:]+ (\d{4})").unwrap();
        let c=re.captures(&head).ok_or_else(||format!("mkbootdrive: {}: no \"Certificate data from Mozilla as of\" date (not a curl bundle?)",ca.display()))?;
        let mon = "JanFebMarAprMayJunJulAugSepOctNovDec"
            .find(&c[1])
            .ok_or("invalid CA bundle month")?
            / 3
            + 1;
        let date = format!(
            "{}-{mon:02}-{:02}",
            &c[3],
            c[2].parse::<u32>().map_err(err)?
        );
        fs::create_dir_all(st.join("certs")).map_err(err)?;
        fs::copy(&ca, st.join("certs/cacert.pem")).map_err(err)?;
        fs::copy(
            sdk.join("runtime/libpinhttp/ca/README.md"),
            st.join("certs/README.md"),
        )
        .map_err(err)?;
        osj["ca_bundle"] = json!({"path":"certs/cacert.pem","date":date,"sha256":hash(&ca)?,"size":ca.metadata().map_err(err)?.len(),"license":"MPL-2.0"});
    }
    write_json(&st.join("os.json"), &osj)?;
    let art = a
        .get("art")
        .map(PathBuf::from)
        .unwrap_or(sdk.join("tools/mkbootdrive/os-art"));
    fs::create_dir_all(&art).map_err(err)?;
    crate::art::make(
        &sdk,
        &art,
        "Pinstant OS",
        "Pinstant",
        "org.pinstant.os",
        None,
        false,
    )?;
    let mut media = json!({});
    for key in ["icon", "hero", "logo", "card", "cover"] {
        let name = format!("{key}.png");
        if art.join(&name).is_file() {
            fs::copy(art.join(&name), st.join("media").join(&name)).map_err(err)?;
            media[key] = json!(format!("media/{name}"));
        }
    }
    let m = json!({"id":"org.pinstant.os","type":"os","title":"Pinstant OS","version":version,"version_name":osj["version_name"],"channel":val(a,"channel"),"creator":{"id":"pinstant","name":"Pinstant"},"category":"System","age_rating":{"system":"PEGI","value":3},"description":a.get("notes").unwrap_or("The Pinstant console operating system (kernel)."),"license":"GPL-2.0-only","links":a.get("source_url").map(|u|vec![json!({"type":"source","url":u})]).unwrap_or_default(),"abi":{"major":parts[0],"minor":parts[1]},"sdk_version":crate::project::version()?,"media":media});
    write_json(&st.join("manifest.json"), &m)?;
    let (pkg, _) = crate::package::build(&st, Some(Path::new(val(a, "dist"))), false)?;
    println!("mkbootdrive: OS package {}", pkg.display());
    Ok(())
}
fn parser(cmd: &str) -> (Parser, Vec<&'static str>) {
    let mut p = Parser::new(&format!(
        "mkbootdrive{}",
        if cmd.is_empty() {
            String::new()
        } else {
            format!(" {cmd}")
        }
    ));
    let mut required = vec![];
    let pos = |p: &mut Parser, n| {
        p.pos(Pos::new(n, Nargs::One, Ty::Str, None));
    };
    let option = |p: &mut Parser, n, d, default| {
        p.opt(Opt::val(&[n], d, Ty::Str, default));
    };
    match cmd {
        "check-disk" | "format-cmd" | "sd-format-cmd" => {
            p.pos(Pos::new("disk", Nargs::One, Ty::Int, None));
            option(&mut p, "--name", "name", None);
            p.opt(Opt::val(&["--size"], "size", Ty::Int, None));
            required.extend(["name", "size"]);
            if cmd == "sd-format-cmd" {
                option(&mut p, "--size-sys", "size_sys", Some("2048M"));
            }
        }
        "write" => {
            pos(&mut p, "out");
            pos(&mut p, "drive");
        }
        "arm" | "disarm" | "eject" => {
            pos(&mut p, "drive");
        }
        "os-package" => {
            pos(&mut p, "out");
            for (n, d) in [
                ("--kernel", "kernel"),
                ("--version-name", "version_name"),
                ("--abi", "abi"),
                ("--notes", "notes"),
                ("--art", "art"),
                ("--source-url", "source_url"),
                ("--ca-bundle", "ca_bundle"),
            ] {
                option(&mut p, n, d, None);
            }
            p.opt(Opt::val(&["--version"], "version", Ty::Int, None));
            required.extend(["kernel", "version", "abi"]);
            p.opt(
                Opt::val(&["--channel"], "channel", Ty::Str, Some("dev"))
                    .choices(&["stable", "dev"]),
            );
            option(&mut p, "--dist", "dist", Some("dist"));
            p.opt(Opt::flag(&["--no-ca-bundle"], "no_ca_bundle"));
        }
        "bootimg" | "stage" | "sd-image" | "core-zip" => {
            if cmd != "core-zip" {
                pos(&mut p, "out");
            }
            option(&mut p, "--firmware", "firmware", None);
            option(&mut p, "--kernel", "kernel", None);
            option(&mut p, "--os-version-name", "os_version_name", None);
            p.opt(Opt::val(
                &["--os-version"],
                "os_version",
                Ty::Int,
                if cmd == "sd-image" || cmd == "core-zip" {
                    None
                } else {
                    Some("1")
                },
            ));
            if cmd != "sd-image" {
                required.extend(["firmware", "kernel"]);
            }
            if cmd == "core-zip" {
                required.push("os_version");
                option(&mut p, "--dist", "dist", Some("dist"));
            }
            if cmd == "stage" || cmd == "bootimg" {
                option(&mut p, "--pak0", "pak0", None);
            }
            if cmd != "bootimg" {
                p.opt(
                    Opt::val(&["--channel"], "channel", Ty::Str, Some("dev"))
                        .choices(&["stable", "dev"]),
                );
                option(&mut p, "--abi", "abi", Some("1.0"));
                option(&mut p, "--store", "store", Some(crate::publish::PUBLIC));
            }
            if cmd == "stage" {
                option(&mut p, "--shell-pkg", "shell_pkg", None);
                option(&mut p, "--shell", "shell", None);
                p.opt(
                    Opt::val(&["--remote"], "remote", Ty::Str, Some("off")).choices(&["on", "off"]),
                );
                for (name, dest) in [
                    ("--dormant", "dormant"),
                    ("--core", "core"),
                    ("--bootimg", "bootimg"),
                ] {
                    p.opt(Opt::flag(&[name], dest));
                }
            }
            if cmd == "sd-image" {
                option(&mut p, "--size", "size", Some("8G"));
                option(&mut p, "--size-sys", "size_sys", Some("2048M"));
                option(&mut p, "--tree", "tree", None);
            }
        }
        _ => {}
    }
    let help: Value = serde_json::from_str(include_str!("boot_help.json")).unwrap();
    p.reference_help = help[cmd].as_str().map(str::to_string);
    (p, required)
}
pub fn main(argv: &[String]) -> i32 {
    let cmd = argv.first().map(String::as_str).unwrap_or("");
    let root = parser("").0;
    if cmd == "--help" || cmd == "-h" {
        print!("{}", root.help_text());
        return 0;
    }
    if ![
        "bootimg",
        "stage",
        "sd-image",
        "core-zip",
        "check-disk",
        "format-cmd",
        "sd-format-cmd",
        "write",
        "arm",
        "disarm",
        "eject",
        "os-package",
    ]
    .contains(&cmd)
    {
        eprintln!("mkbootdrive: native subcommand {cmd:?} is not ported yet (use PIN_PY=1)");
        return 2;
    }
    let (p, required) = parser(cmd);
    let mut a = match p.parse(&argv[1..], false) {
        Ok(Outcome::Args(a)) => a,
        Ok(Outcome::Help) => {
            print!("{}", p.help_text());
            return 0;
        }
        Err(crate::argp::Error(e)) => {
            eprint!("{}{}: error: {e}\n", p.usage(), p.prog);
            return 2;
        }
    };
    for key in required {
        if a.get(key).is_none() {
            eprint!(
                "{}{}: error: the following arguments are required: --{}\n",
                p.usage(),
                p.prog,
                key.replace('_', "-")
            );
            return 2;
        }
    }
    let shell_pkgs: Vec<_> = argv
        .windows(2)
        .filter(|pair| pair[0] == "--shell-pkg")
        .map(|pair| pair[1].clone())
        .collect();
    if !shell_pkgs.is_empty() {
        a.vals.insert("shell_pkg".into(), shell_pkgs);
    }
    let run = || -> R<()> {
        match cmd {
            "format-cmd" | "sd-format-cmd" => format_cmd(cmd, &a),
            "check-disk" => check_disk(&a),
            "write" | "arm" | "disarm" | "eject" => drive_command(cmd, &a),
            "os-package" => os_package(&a),
            "bootimg" => {
                let out = absolute(Path::new(val(&a, "out")))?;
                let j = make_bootimg(
                    &out,
                    Path::new(val(&a, "firmware")),
                    Path::new(val(&a, "kernel")),
                    a.int("os_version").unwrap_or(1),
                    a.get("os_version_name"),
                    a.get("pak0").map(Path::new),
                )?;
                println!(
                    "mkbootdrive: {} {} bytes, sha256 {} (os {})",
                    val(&a, "out"),
                    j["size"],
                    text(&j, "sha256"),
                    j["version"]
                );
                Ok(())
            }
            "stage" => stage(&a, &absolute(Path::new(val(&a, "out")))?, false),
            "sd-image" => sd_image(&a),
            "core-zip" => {
                let mut a = a.clone();
                a.set("core", "1");
                let dir = tempfile::tempdir().map_err(err)?;
                let tree = dir.path().join("core");
                stage(&a, &tree, false)?;
                let dist = absolute(Path::new(a.get("dist").unwrap_or("dist")))?;
                fs::create_dir_all(&dist).map_err(err)?;
                let out = dist.join(format!("core-{}.zip", a.int("os_version").unwrap_or(1)));
                let f = fs::File::create(&out).map_err(err)?;
                let mut zip = zip::ZipWriter::new(f);
                let options = zip::write::SimpleFileOptions::default()
                    .compression_method(zip::CompressionMethod::Deflated)
                    .compression_level(Some(9));
                fn add(
                    zip: &mut zip::ZipWriter<fs::File>,
                    tree: &Path,
                    path: &Path,
                    opts: zip::write::SimpleFileOptions,
                ) -> R<()> {
                    let mut entries = fs::read_dir(path)
                        .map_err(err)?
                        .collect::<Result<Vec<_>, _>>()
                        .map_err(err)?;
                    entries.sort_by_key(|e| e.file_name());
                    for e in entries {
                        let name = e
                            .path()
                            .strip_prefix(tree)
                            .unwrap()
                            .to_string_lossy()
                            .replace('\\', "/");
                        if e.file_type().map_err(err)?.is_dir() {
                            zip.add_directory(name + "/", opts).map_err(err)?;
                            add(zip, tree, &e.path(), opts)?;
                        } else {
                            zip.start_file(name, opts).map_err(err)?;
                            io::copy(&mut fs::File::open(e.path()).map_err(err)?, zip)
                                .map_err(err)?;
                        }
                    }
                    Ok(())
                }
                add(&mut zip, &tree, &tree, options)?;
                zip.finish().map_err(err)?;
                println!(
                    "mkbootdrive: {}: {} bytes, sha256 {}",
                    out.display(),
                    out.metadata().map_err(err)?.len(),
                    hash(&out)?
                );
                Ok(())
            }
            _ => unreachable!(),
        }
    };
    match run() {
        Ok(()) => 0,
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
    fn sizes() {
        assert_eq!(parse_size("8G").unwrap(), 8 << 30);
        assert_eq!(parse_size("2GiB").unwrap(), 2 << 30);
        assert!(parse_size("-1G").is_err());
    }
    #[test]
    fn paths() {
        assert!(safe_rel("folder/file"));
        for p in ["../secret", "C:/secret", "/secret", "a\\b", "a/./b"] {
            assert!(!safe_rel(p));
        }
    }
}
