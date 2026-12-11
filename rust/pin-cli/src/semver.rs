// SPDX-License-Identifier: MIT
//! The registry's small Cargo-style, prerelease-free version ranges.
pub type Version = [u32; 3];
pub fn parse(s: &str) -> Result<(Version, usize), String> {
    let expr = regex::Regex::new(r"^(\d{1,6})(?:\.(\d{1,6}))?(?:\.(\d{1,6}))?$").unwrap();
    let m = expr
        .captures(s.trim())
        .ok_or_else(|| format!("bad version '{s}' (want MAJOR.MINOR.PATCH)"))?;
    let mut v = [0; 3];
    let mut n = 0;
    for (i, slot) in v.iter_mut().enumerate() {
        if let Some(part) = m.get(i + 1) {
            *slot = part
                .as_str()
                .parse()
                .map_err(|e: std::num::ParseIntError| e.to_string())?;
            n += 1;
        }
    }
    Ok((v, n))
}
fn bump(v: Version, n: usize) -> Version {
    match n {
        1 => [v[0] + 1, 0, 0],
        2 => [v[0], v[1] + 1, 0],
        _ => [v[0], v[1], v[2] + 1],
    }
}
pub fn requirement(s: &str) -> Result<(Option<Version>, Option<Version>), String> {
    let s = s.trim();
    if s.is_empty() {
        return Err("empty requirement".into());
    }
    let expr = regex::Regex::new(r"^\s*(\^|~|=|>=|<=|>|<)?\s*(\*|\d[\d.]*)\s*$").unwrap();
    let (mut low, mut high) = (None, None);
    for part in s.split(',') {
        let m = expr
            .captures(part)
            .ok_or_else(|| format!("bad requirement '{}' in '{s}'", part.trim()))?;
        let op = m.get(1).map(|s| s.as_str()).unwrap_or("^");
        let t = &m[2];
        let (a, b) = if t == "*" {
            if !["^", "=", "~", ">="].contains(&op) {
                return Err(format!("bad requirement '{op}{t}'"));
            }
            (None, None)
        } else {
            let (v, n) = parse(t)?;
            match op {
                "^" => {
                    let hi = if v[0] > 0 || n == 1 {
                        [v[0] + 1, 0, 0]
                    } else if v[1] > 0 || n == 2 {
                        [0, v[1] + 1, 0]
                    } else {
                        [0, 0, v[2] + 1]
                    };
                    (Some(v), Some(hi))
                }
                "~" => (Some(v), Some(bump(v, if n == 1 { 1 } else { 2 }))),
                "=" => (Some(v), Some(bump(v, n))),
                ">=" => (Some(v), None),
                ">" => (Some(bump(v, n)), None),
                "<" => (None, Some(v)),
                "<=" => (None, Some(bump(v, n))),
                _ => return Err(format!("bad operator {op}")),
            }
        };
        if let Some(a) = a {
            if low.is_none_or(|v| a > v) {
                low = Some(a);
            }
        }
        if let Some(b) = b {
            if high.is_none_or(|v| b < v) {
                high = Some(b);
            }
        }
    }
    Ok((low, high))
}
pub fn matches(req: &str, v: Version) -> Result<bool, String> {
    let (lo, hi) = requirement(req)?;
    Ok(lo.is_none_or(|lo| v >= lo) && hi.is_none_or(|hi| v < hi))
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn ranges() {
        assert!(matches("^0.2", [0, 2, 99]).unwrap());
        assert!(!matches("^0.2", [0, 3, 0]).unwrap());
        assert_eq!(
            requirement(">1.2, <=2.0").unwrap(),
            (Some([1, 3, 0]), Some([2, 1, 0]))
        );
        assert!(requirement("^1 || ^2").is_err());
        assert!(parse("1.0.0-rc1").is_err());
    }
}
