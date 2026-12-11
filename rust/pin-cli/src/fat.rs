// SPDX-License-Identifier: MIT
//! Reproducible FAT12/16 boot RAM disk and FAT32 SD image writers.
use std::{
    collections::HashSet,
    fs,
    io::{self, Seek, SeekFrom, Write},
    path::{Path, PathBuf},
};
const DATE: u16 = ((2026 - 1980) << 9) | (1 << 5) | 1;
fn p16(b: &mut [u8], at: usize, v: u16) {
    b[at..at + 2].copy_from_slice(&v.to_le_bytes());
}
fn p32(b: &mut [u8], at: usize, v: u32) {
    b[at..at + 4].copy_from_slice(&v.to_le_bytes());
}
fn invalid(s: impl Into<String>) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidInput, s.into())
}
fn label(s: &str) -> [u8; 11] {
    let mut out = [b' '; 11];
    for (i, b) in s.to_ascii_uppercase().bytes().take(11).enumerate() {
        out[i] = b;
    }
    out
}
fn short(name: &str, used: &mut HashSet<[u8; 11]>, small: bool) -> io::Result<[u8; 11]> {
    let upper = name.to_uppercase();
    let (base, ext) = upper.rsplit_once('.').unwrap_or((&upper, ""));
    let valid = |s: &str, n| {
        s.len() <= n
            && s.bytes()
                .all(|b| b.is_ascii_alphanumeric() || b"_-".contains(&b))
    };
    let entry = |a: &str, b: &str| {
        let mut s = [b' '; 11];
        for (i, c) in a.bytes().take(8).enumerate() {
            s[i] = c;
        }
        for (i, c) in b.bytes().take(3).enumerate() {
            s[i + 8] = c;
        }
        s
    };
    let original = entry(base, ext);
    if !base.is_empty() && valid(base, 8) && valid(ext, 3) && used.insert(original) {
        return Ok(original);
    }
    let mut b: String = base.chars().filter(char::is_ascii_alphanumeric).collect();
    if b.is_empty() {
        b = "FILE".into();
    }
    if small {
        b.truncate(6);
    }
    let e: String = ext
        .chars()
        .filter(char::is_ascii_alphanumeric)
        .take(3)
        .collect();
    for n in 1..1_000_000 {
        let tail = format!("~{n}");
        let chars = 8usize.saturating_sub(tail.len());
        let name = if small {
            format!("{b}{tail}").chars().take(8).collect::<String>()
        } else {
            b.chars().take(chars).collect::<String>() + &tail
        };
        let s = entry(&name, &e);
        if used.insert(s) {
            return Ok(s);
        }
    }
    Err(invalid("fatimg: exhausted short names"))
}
fn needs_lfn(name: &str) -> bool {
    let (base, ext) = name.rsplit_once('.').unwrap_or((name, ""));
    name != name.to_uppercase()
        || name.matches('.').count() > 1
        || base.len() > 8
        || ext.len() > 3
        || !name.is_ascii()
}
fn lfn(name: &str, s: &[u8; 11]) -> Vec<u8> {
    let sum = s
        .iter()
        .fold(0u8, |sum, b| sum.rotate_right(1).wrapping_add(*b));
    let mut units: Vec<u16> = name.encode_utf16().collect();
    units.push(0);
    while units.len() % 13 != 0 {
        units.push(0xffff);
    }
    let chunks: Vec<_> = units.chunks(13).collect();
    let mut out = vec![];
    for (n, part) in chunks.iter().enumerate().rev() {
        let mut e = [0u8; 32];
        e[0] = (n + 1) as u8 | if n + 1 == chunks.len() { 0x40 } else { 0 };
        e[11] = 15;
        e[13] = sum;
        for (i, u) in part.iter().enumerate() {
            let off = if i < 5 {
                1 + i * 2
            } else if i < 11 {
                14 + (i - 5) * 2
            } else {
                28 + (i - 11) * 2
            };
            p16(&mut e, off, *u);
        }
        out.extend_from_slice(&e);
    }
    out
}
fn dir_entry(name: &[u8; 11], attr: u8, first: u32, size: u32) -> [u8; 32] {
    let mut e = [0; 32];
    e[..11].copy_from_slice(name);
    e[11] = attr;
    p16(&mut e, 16, DATE);
    p16(&mut e, 18, DATE);
    p16(&mut e, 20, (first >> 16) as u16);
    p16(&mut e, 24, DATE);
    p16(&mut e, 26, first as u16);
    p32(&mut e, 28, size);
    e
}
pub fn boot_image(files: &[(String, Vec<u8>)], volume: &str, slack: usize) -> io::Result<Vec<u8>> {
    if files.len() > 60 {
        return Err(invalid("fatimg: too many files for the root folder"));
    }
    let mut clusters = files
        .iter()
        .map(|(_, d)| d.len().div_ceil(4096).max(1))
        .sum::<usize>()
        + slack.div_ceil(4096);
    let fat16 = clusters >= 4085 - 16;
    if fat16 {
        clusters = clusters.max(4085 + 16);
        if clusters > 65524 {
            return Err(invalid(
                "fatimg: image too large for FAT16 with 4 KB clusters",
            ));
        }
    }
    let fat_bytes = if fat16 {
        (clusters + 2) * 2
    } else {
        ((clusters + 2) * 3).div_ceil(2)
    };
    let fat_sectors = fat_bytes.div_ceil(512);
    let first_data = 4 + 2 * fat_sectors + 32;
    let total = first_data + clusters * 8;
    let mut image = vec![0u8; total * 512];
    image[..3].copy_from_slice(&[0xeb, 0x3c, 0x90]);
    image[3..11].copy_from_slice(b"PINSTANT");
    p16(&mut image, 11, 512);
    image[13] = 8;
    p16(&mut image, 14, 4);
    image[16] = 2;
    p16(&mut image, 17, 512);
    p16(&mut image, 19, if total < 65536 { total as u16 } else { 0 });
    image[21] = 0xf8;
    p16(&mut image, 22, fat_sectors as u16);
    p16(&mut image, 24, 32);
    p16(&mut image, 26, 64);
    p32(
        &mut image,
        32,
        if total >= 65536 { total as u32 } else { 0 },
    );
    image[36] = 0x80;
    image[38] = 0x29;
    p32(&mut image, 39, 0x50494e53);
    image[43..54].copy_from_slice(&label(volume));
    image[54..62].copy_from_slice(if fat16 { b"FAT16   " } else { b"FAT12   " });
    image[510..512].copy_from_slice(&[0x55, 0xaa]);
    let mut fat = vec![0u16; clusters + 2];
    fat[0] = if fat16 { 0xfff8 } else { 0xff8 };
    fat[1] = if fat16 { 0xffff } else { 0xfff };
    let eoc = fat[1];
    let mut root = label(volume).to_vec();
    root.push(8);
    root.extend_from_slice(&[0; 20]);
    let mut used = HashSet::new();
    let mut cluster = 2;
    for (name, data) in files {
        if name.contains(['/', '\\']) || name.len() > 255 {
            return Err(invalid(
                "fatimg: root files need a single name <=255 characters",
            ));
        }
        let n = data.len().div_ceil(4096);
        let first = if n > 0 { cluster } else { 0 };
        for k in 0..n {
            fat[cluster + k] = if k + 1 < n {
                (cluster + k + 1) as u16
            } else {
                eoc
            };
        }
        if !data.is_empty() {
            let off = (first_data + (cluster - 2) * 8) * 512;
            image[off..off + data.len()].copy_from_slice(data);
        }
        cluster += n;
        let s = short(name, &mut used, true)?;
        if needs_lfn(name) {
            root.extend(lfn(name, &s));
        }
        root.extend_from_slice(&dir_entry(&s, 0x20, first as u32, data.len() as u32));
    }
    if root.len() > 512 * 32 {
        return Err(invalid("fatimg: root folder full"));
    }
    let mut fb = vec![];
    if fat16 {
        for v in fat {
            fb.extend_from_slice(&v.to_le_bytes());
        }
    } else {
        for pair in fat.chunks(2) {
            let a = pair[0];
            let b = *pair.get(1).unwrap_or(&0);
            fb.extend_from_slice(&[a as u8, ((a >> 8) | ((b & 15) << 4)) as u8, (b >> 4) as u8]);
        }
    }
    for k in 0..2 {
        let off = (4 + k * fat_sectors) * 512;
        image[off..off + fb.len()].copy_from_slice(&fb);
    }
    let off = (4 + 2 * fat_sectors) * 512;
    image[off..off + root.len()].copy_from_slice(&root);
    Ok(image)
}
pub fn write_mbr(out: &mut fs::File, parts: &[(u8, u32, u32, bool)]) -> io::Result<()> {
    if parts.len() > 4 {
        return Err(invalid("fat32img: at most four MBR partitions"));
    }
    let mut b = [0u8; 512];
    for (i, (kind, start, len, active)) in parts.iter().enumerate() {
        let p = 446 + i * 16;
        b[p] = if *active { 0x80 } else { 0 };
        b[p + 1..p + 4].copy_from_slice(&[0xfe, 0xff, 0xff]);
        b[p + 4] = *kind;
        b[p + 5..p + 8].copy_from_slice(&[0xfe, 0xff, 0xff]);
        p32(&mut b, p + 8, *start);
        p32(&mut b, p + 12, *len);
    }
    b[510..512].copy_from_slice(&[0x55, 0xaa]);
    out.seek(SeekFrom::Start(0))?;
    out.write_all(&b)
}
struct Node {
    name: String,
    path: Option<PathBuf>,
    directory: bool,
    children: Vec<Node>,
    size: u64,
    first: u32,
    count: u32,
}
fn scan(path: Option<&Path>, name: String) -> io::Result<Node> {
    let mut node = Node {
        name,
        path: path.map(Path::to_path_buf),
        directory: true,
        children: vec![],
        size: 0,
        first: 0,
        count: 0,
    };
    if let Some(path) = path {
        let mut entries = fs::read_dir(path)?.collect::<Result<Vec<_>, _>>()?;
        entries.sort_by_key(|e| e.file_name());
        for e in entries {
            let ty = e.file_type()?;
            if ty.is_symlink() {
                return Err(invalid(format!(
                    "fat32img: symlinks are not supported: {}",
                    e.path().display()
                )));
            }
            let name = e.file_name().to_string_lossy().into_owned();
            if ty.is_dir() {
                node.children.push(scan(Some(&e.path()), name)?);
            } else {
                let size = e.metadata()?.len();
                if size > u32::MAX as u64 {
                    return Err(invalid("fat32img: FAT32 files must be <=4 GiB"));
                }
                node.children.push(Node {
                    name,
                    path: Some(e.path()),
                    directory: false,
                    children: vec![],
                    size,
                    first: 0,
                    count: 0,
                });
            }
        }
    }
    Ok(node)
}
fn dir_len(node: &Node, root: bool) -> usize {
    (if root { 1 } else { 2 }
        + node
            .children
            .iter()
            .map(|c| {
                1 + if needs_lfn(&c.name) {
                    (c.name.encode_utf16().count() + 1).div_ceil(13)
                } else {
                    0
                }
            })
            .sum::<usize>())
        * 32
}
fn place(node: &mut Node, root: bool, cs: u32, next: &mut u32, chains: &mut Vec<(u32, u32)>) {
    node.count = (dir_len(node, root) as u32).div_ceil(cs).max(1);
    node.first = *next;
    *next += node.count;
    chains.push((node.first, node.count));
    for c in &mut node.children {
        if c.directory {
            place(c, false, cs, next, chains);
        } else if c.size > 0 {
            c.count = c.size.div_ceil(cs as u64) as u32;
            c.first = *next;
            *next += c.count;
            chains.push((c.first, c.count));
        }
    }
}
fn write_tree(
    out: &mut fs::File,
    node: &Node,
    parent: u32,
    root: bool,
    label_text: &str,
    first_data: u32,
    spc: u32,
) -> io::Result<()> {
    let mut data = vec![];
    if root {
        data.extend_from_slice(&label(label_text));
        data.push(8);
        data.extend_from_slice(&[0; 20]);
    } else {
        data.extend_from_slice(&dir_entry(b".          ", 16, node.first, 0));
        data.extend_from_slice(&dir_entry(
            b"..         ",
            16,
            if parent == 2 { 0 } else { parent },
            0,
        ));
    }
    let mut used = HashSet::new();
    for c in &node.children {
        let sn = short(&c.name, &mut used, false)?;
        if needs_lfn(&c.name) {
            data.extend(lfn(&c.name, &sn));
        }
        data.extend_from_slice(&dir_entry(
            &sn,
            if c.directory { 16 } else { 32 },
            c.first,
            if c.directory { 0 } else { c.size as u32 },
        ));
    }
    data.resize((node.count * spc * 512) as usize, 0);
    let offset = |c: u32| (first_data as u64 + (c as u64 - 2) * spc as u64) * 512;
    out.seek(SeekFrom::Start(offset(node.first)))?;
    out.write_all(&data)?;
    for c in &node.children {
        if c.directory {
            write_tree(out, c, node.first, false, label_text, first_data, spc)?;
        } else if c.size > 0 {
            out.seek(SeekFrom::Start(offset(c.first)))?;
            io::copy(&mut fs::File::open(c.path.as_ref().unwrap())?, out)?;
        }
    }
    Ok(())
}
pub fn build_fat32(
    out: &mut fs::File,
    start: u32,
    total: u32,
    volume: &str,
    tree: Option<&Path>,
    spc: u32,
    volume_id: u32,
) -> io::Result<u32> {
    if spc == 0 || spc > 128 || !spc.is_power_of_two() {
        return Err(invalid(
            "fat32img: sectors per cluster must be a power of two in 1..128",
        ));
    }
    let mut fat_sectors = 1;
    let clusters = loop {
        let overhead = 32 + 2 * fat_sectors;
        if total <= overhead {
            return Err(invalid("fat32img: partition too small"));
        }
        let c = (total - overhead) / spc;
        let need = ((c as u64 + 2) * 4).div_ceil(512) as u32;
        if need <= fat_sectors {
            break c;
        }
        fat_sectors = need;
    };
    if clusters < 65525 {
        return Err(invalid(format!("fat32img: {total} sectors give {clusters} clusters of {spc} sectors, fewer than FAT32 needs (65525): use a bigger partition or smaller clusters")));
    }
    if clusters > 0x0ffffff5 {
        return Err(invalid("fat32img: volume too large"));
    }
    let mut root = scan(tree, String::new())?;
    let mut next = 2;
    let mut chains = vec![];
    place(&mut root, true, spc * 512, &mut next, &mut chains);
    let used = next - 2;
    if used > clusters {
        return Err(invalid(format!(
            "fat32img: the tree needs {used} clusters, the volume has {clusters}"
        )));
    }
    let first_data = start
        .checked_add(32 + 2 * fat_sectors)
        .ok_or_else(|| invalid("fat32img: sector overflow"))?;
    write_tree(out, &root, 2, true, volume, first_data, spc)?;
    let mut fat = vec![0u8; fat_sectors as usize * 512];
    p32(&mut fat, 0, 0x0ffffff8);
    p32(&mut fat, 4, 0x0fffffff);
    for (first, n) in chains {
        for k in 0..n {
            p32(
                &mut fat,
                ((first + k) * 4) as usize,
                if k + 1 < n { first + k + 1 } else { 0x0fffffff },
            );
        }
    }
    for k in 0..2 {
        out.seek(SeekFrom::Start(
            (start as u64 + 32 + k * fat_sectors as u64) * 512,
        ))?;
        out.write_all(&fat)?;
    }
    let mut b = [0u8; 512];
    b[..3].copy_from_slice(&[0xeb, 0x58, 0x90]);
    b[3..11].copy_from_slice(b"PINSTANT");
    p16(&mut b, 11, 512);
    b[13] = spc as u8;
    p16(&mut b, 14, 32);
    b[16] = 2;
    b[21] = 0xf8;
    p16(&mut b, 24, 63);
    p16(&mut b, 26, 255);
    p32(&mut b, 28, start);
    p32(&mut b, 32, total);
    p32(&mut b, 36, fat_sectors);
    p32(&mut b, 44, 2);
    p16(&mut b, 48, 1);
    p16(&mut b, 50, 6);
    b[64] = 0x80;
    b[66] = 0x29;
    p32(&mut b, 67, volume_id);
    b[71..82].copy_from_slice(&label(volume));
    b[82..90].copy_from_slice(b"FAT32   ");
    b[510..512].copy_from_slice(&[0x55, 0xaa]);
    let mut fsi = [0u8; 512];
    p32(&mut fsi, 0, 0x41615252);
    p32(&mut fsi, 484, 0x61417272);
    p32(&mut fsi, 488, clusters - used);
    p32(&mut fsi, 492, next);
    p32(&mut fsi, 508, 0xaa550000);
    for base in [0, 6] {
        out.seek(SeekFrom::Start((start as u64 + base) * 512))?;
        out.write_all(&b)?;
        out.write_all(&fsi)?;
    }
    Ok(used)
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn lfn_and_fat() {
        let image = boot_image(
            &[
                ("config.txt".into(), b"hello".to_vec()),
                ("empty".into(), vec![]),
            ],
            "PINSTANTBT",
            65536,
        )
        .unwrap();
        assert_eq!(&image[510..512], b"\x55\xaa");
        assert_eq!(&image[54..62], b"FAT12   ");
        assert!(image.windows(5).any(|x| x == b"hello"));
    }
    #[test]
    fn rejects_small_fat32() {
        let mut file = tempfile::tempfile().unwrap();
        assert!(build_fat32(&mut file, 8192, 2000, "TEST", None, 8, 1).is_err());
    }
}
