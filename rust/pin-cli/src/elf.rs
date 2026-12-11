// SPDX-License-Identifier: MIT
//! Bounds-checked AArch64 static PIE validator.
use serde_json::{json, Value};
use std::{fs, path::Path};
fn u16_at(d: &[u8], o: usize) -> Result<u16, String> {
    Ok(u16::from_le_bytes(
        d.get(o..o + 2).ok_or("truncated ELF")?.try_into().unwrap(),
    ))
}
fn u32_at(d: &[u8], o: usize) -> Result<u32, String> {
    Ok(u32::from_le_bytes(
        d.get(o..o + 4).ok_or("truncated ELF")?.try_into().unwrap(),
    ))
}
fn u64_at(d: &[u8], o: usize) -> Result<u64, String> {
    Ok(u64::from_le_bytes(
        d.get(o..o + 8).ok_or("truncated ELF")?.try_into().unwrap(),
    ))
}
pub fn check(path: &Path, quiet: bool) -> Result<Value, String> {
    let d = fs::read(path).map_err(|e| e.to_string())?;
    let path = path.display();
    if d.get(..4) != Some(b"\x7fELF") {
        return Err(format!("{path}: not an ELF file"));
    }
    if d.get(4) != Some(&2) || d.get(5) != Some(&1) {
        return Err(format!("{path}: not ELF64 little-endian"));
    }
    let mut errors = vec![];
    let kind = u16_at(&d, 16)?;
    let machine = u16_at(&d, 18)?;
    let entry = u64_at(&d, 24)?;
    let phoff = u64_at(&d, 32)?;
    let phsize = u16_at(&d, 54)? as u64;
    let phnum = u16_at(&d, 56)? as u64;
    if machine != 183 {
        errors.push(format!("e_machine is {machine}, need 183 (AArch64)"));
    }
    if kind != 3 {
        errors.push(
            "not ET_DYN: must be linked as a static PIE (-pie, ldscripts/pinstant.ld)".into(),
        );
    }
    if phsize < 56 {
        return Err(format!("{path}: truncated ELF program header"));
    }
    let (mut loads, mut dynamic, mut note, mut interp) = (vec![], None, None, false);
    for i in 0..phnum {
        let o = usize::try_from(
            phoff
                .checked_add(i.checked_mul(phsize).ok_or("ELF overflow")?)
                .ok_or("ELF overflow")?,
        )
        .map_err(|e| e.to_string())?;
        let t = u32_at(&d, o)?;
        let off = u64_at(&d, o + 8)?;
        let addr = u64_at(&d, o + 16)?;
        let filesz = u64_at(&d, o + 32)?;
        let memsz = u64_at(&d, o + 40)?;
        if off.checked_add(filesz).is_none_or(|e| e > d.len() as u64) {
            return Err(format!("{path}: program segment extends beyond file"));
        }
        match t {
            1 => loads.push((addr, filesz, memsz, off)),
            2 => dynamic = Some((off, filesz)),
            3 => interp = true,
            4 => note = Some((off, filesz)),
            _ => {}
        }
    }
    if interp {
        errors.push("has PT_INTERP (a dynamic linker): link with --no-dynamic-linker".into());
    }
    if loads.is_empty() {
        errors.push("no PT_LOAD segments".into());
    }
    let image = loads
        .iter()
        .map(|(v, _, m, _)| v.saturating_add(*m))
        .max()
        .unwrap_or(0);
    let mut relocs = 0;
    let mut bad: Vec<(u32, u64)> = vec![];
    if let Some((off, size)) = dynamic {
        let mut tags = std::collections::HashMap::new();
        for k in (0..size).step_by(16) {
            let o = (off + k) as usize;
            let tag = u64_at(&d, o)?;
            let val = u64_at(&d, o + 8)?;
            if tag == 0 {
                break;
            }
            tags.entry(tag).or_insert(val);
        }
        if tags.contains_key(&1) {
            errors.push("DT_NEEDED present: shared libraries are not supported".into());
        }
        if tags.get(&2).copied().unwrap_or(0) != 0 {
            errors.push("PLT relocations present (DT_PLTRELSZ): link statically".into());
        }
        if tags.contains_key(&36) {
            errors.push("DT_RELR present: link with --pack-dyn-relocs=none".into());
        }
        if tags.contains_key(&17) {
            errors.push("DT_REL present: AArch64 uses RELA only".into());
        }
        if let (Some(rela), Some(size)) = (tags.get(&7), tags.get(&8).filter(|v| **v > 0)) {
            let ent = tags.get(&9).copied().unwrap_or(24);
            if ent < 24 {
                return Err(format!("{path}: invalid DT_RELAENT {ent}"));
            }
            if let Some((v, _, _, off)) = loads
                .iter()
                .find(|(v, n, _, _)| rela >= v && *rela < v.saturating_add(*n))
            {
                for k in (0..*size).step_by(usize::try_from(ent).map_err(|e| e.to_string())?) {
                    let info = u64_at(&d, (off + rela - v + k + 8) as usize)?;
                    let t = (info & 0xffffffff) as u32;
                    relocs += 1;
                    if t != 1027 {
                        if let Some((_, count)) = bad.iter_mut().find(|(typ, _)| *typ == t) {
                            *count += 1;
                        } else {
                            bad.push((t, 1));
                        }
                    }
                }
            } else {
                errors.push("DT_RELA points outside the file image".into());
            }
        }
    }
    for (t, n) in bad {
        errors.push(format!(
            "{n} relocation(s) of type {t} (only R_AARCH64_RELATIVE=1027 is allowed)"
        ));
    }
    let (mut abi, mut sdk) = (None, String::new());
    if let Some((off, size)) = note {
        let mut k = 0u64;
        while k + 12 <= size {
            let o = (off + k) as usize;
            let namesz = u32_at(&d, o)? as u64;
            let descsz = u32_at(&d, o + 4)? as u64;
            let typ = u32_at(&d, o + 8)?;
            let name_end = off + k + 12 + namesz;
            let name = d
                .get(o + 12..usize::try_from(name_end).map_err(|e| e.to_string())?)
                .ok_or("truncated ELF note")?;
            let desc = off + k + 12 + (namesz + 3 & !3);
            if name.strip_suffix(&[0]).unwrap_or(name) == b"Pinstant" && typ == 1 && descsz >= 32 {
                abi = Some(u32_at(&d, desc as usize)?);
                let bytes = d
                    .get(desc as usize + 16..desc as usize + 32)
                    .ok_or("truncated ELF note")?;
                let end = bytes
                    .iter()
                    .rposition(|b| *b != 0)
                    .map(|i| i + 1)
                    .unwrap_or(0);
                sdk = bytes[..end].iter().map(|b| *b as char).collect();
            }
            let next = desc - off + (descsz + 3 & !3);
            if next <= k {
                return Err("invalid ELF note length".into());
            }
            k = next;
        }
    }
    if abi.is_none() {
        errors.push(
            "no \"Pinstant\" ELF note (.note.pinstant): link libpin (crt0 + pin_note.c)".into(),
        );
    }
    if !errors.is_empty() {
        for e in errors {
            eprintln!("pin check: {path}: {e}");
        }
        return Err("ELF check failed".into());
    }
    let abi = abi.unwrap();
    if !quiet {
        println!("pin check: OK  AArch64 static PIE, {} PT_LOAD, image {image} bytes, entry 0x{entry:x}, {relocs} R_AARCH64_RELATIVE relocs, ABI v{abi}, SDK {sdk}",loads.len());
    }
    Ok(
        json!({"entry":entry,"image_bytes":image,"relocations":relocs,"abi_major":abi,"sdk_version":sdk,"segments":loads.len()}),
    )
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn truncated_file() {
        let dir = tempfile::tempdir().unwrap();
        let file = dir.path().join("bad.elf");
        fs::write(&file, b"\x7fELF\x02\x01").unwrap();
        assert!(check(&file, true).is_err());
    }
}
