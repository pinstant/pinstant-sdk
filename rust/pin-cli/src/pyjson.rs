// SPDX-License-Identifier: MIT
//! Python-compatible text for JSON values, so the Rust tools print exactly
//! what the Python ones did (scripts and agents parse it): `json.dumps` with
//! and without `indent`, `str()` / `repr()` of parsed values, float `repr`,
//! and the `:g` / `round()` behaviour used in messages.

use serde_json::Value;

/// `json.dumps(v)` (indent None: ", " / ": ") or `json.dumps(v, indent=n)`.
/// ensure_ascii, like Python's default.
pub fn dumps(v: &Value, indent: Option<usize>) -> String {
    let mut s = String::new();
    write(v, &mut s, indent, 0, true);
    s
}

/// `json.dumps(v, ensure_ascii=False)` for manifests and project files.
pub fn dumps_unicode(v: &Value, indent: Option<usize>) -> String {
    let mut s = String::new();
    write(v, &mut s, indent, 0, false);
    s
}

fn write(v: &Value, out: &mut String, indent: Option<usize>, level: usize, ascii: bool) {
    match v {
        Value::Null => out.push_str("null"),
        Value::Bool(b) => out.push_str(if *b { "true" } else { "false" }),
        Value::Number(n) => out.push_str(&num_json(n)),
        Value::String(s) => quote_json(s, out, ascii),
        Value::Array(a) => {
            if a.is_empty() {
                out.push_str("[]");
                return;
            }
            out.push('[');
            for (i, x) in a.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                    if indent.is_none() {
                        out.push(' ');
                    }
                }
                newline(out, indent, level + 1);
                write(x, out, indent, level + 1, ascii);
            }
            newline(out, indent, level);
            out.push(']');
        }
        Value::Object(m) => {
            if m.is_empty() {
                out.push_str("{}");
                return;
            }
            out.push('{');
            for (i, (k, x)) in m.iter().enumerate() {
                if i > 0 {
                    out.push(',');
                    if indent.is_none() {
                        out.push(' ');
                    }
                }
                newline(out, indent, level + 1);
                quote_json(k, out, ascii);
                out.push_str(": ");
                write(x, out, indent, level + 1, ascii);
            }
            newline(out, indent, level);
            out.push('}');
        }
    }
}

fn newline(out: &mut String, indent: Option<usize>, level: usize) {
    if let Some(n) = indent {
        out.push('\n');
        for _ in 0..n * level {
            out.push(' ');
        }
    }
}

fn quote_json(s: &str, out: &mut String, ascii: bool) {
    out.push('"');
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            '\u{8}' => out.push_str("\\b"),
            '\u{c}' => out.push_str("\\f"),
            c if (c as u32) < 0x20 || (ascii && (c as u32) > 0x7e) => {
                let mut buf = [0u16; 2];
                for u in c.encode_utf16(&mut buf) {
                    out.push_str(&format!("\\u{:04x}", u));
                }
            }
            c => out.push(c),
        }
    }
    out.push('"');
}

fn num_json(n: &serde_json::Number) -> String {
    if let Some(i) = n.as_i64() {
        i.to_string()
    } else if let Some(u) = n.as_u64() {
        u.to_string()
    } else {
        let f = n.as_f64().unwrap_or(f64::NAN);
        if f.is_nan() {
            "NaN".into()
        } else if f.is_infinite() {
            if f > 0.0 {
                "Infinity".into()
            } else {
                "-Infinity".into()
            }
        } else {
            float_repr(f)
        }
    }
}

/// Python's `repr(float)`: shortest round-trip digits, fixed notation for
/// exponents -4..15, else "d.ddde+XX".
pub fn float_repr(f: f64) -> String {
    if f.is_nan() {
        return "nan".into();
    }
    if f.is_infinite() {
        return if f > 0.0 { "inf".into() } else { "-inf".into() };
    }
    let neg = f.is_sign_negative();
    let a = f.abs();
    let sign = if neg { "-" } else { "" };
    if a == 0.0 {
        return format!("{sign}0.0");
    }
    let e_s = format!("{:e}", a); // shortest digits: "5.89e1"
    let (mant, exp) = e_s.split_once('e').unwrap();
    let exp: i32 = exp.parse().unwrap();
    let digits: String = mant.chars().filter(|c| *c != '.').collect();
    if (-4..16).contains(&exp) {
        if exp >= 0 {
            let e = exp as usize;
            if digits.len() <= e + 1 {
                format!("{sign}{}{}.0", digits, "0".repeat(e + 1 - digits.len()))
            } else {
                format!("{sign}{}.{}", &digits[..e + 1], &digits[e + 1..])
            }
        } else {
            format!("{sign}0.{}{}", "0".repeat((-exp - 1) as usize), digits)
        }
    } else {
        let rest = &digits[1..];
        let m = if rest.is_empty() {
            digits[..1].to_string()
        } else {
            format!("{}.{}", &digits[..1], rest)
        };
        format!(
            "{sign}{m}e{}{:02}",
            if exp < 0 { '-' } else { '+' },
            exp.abs()
        )
    }
}

/// Python's `str()` of a parsed JSON value (as an f-string `{x}` prints it).
pub fn pystr(v: &Value) -> String {
    match v {
        Value::String(s) => s.clone(),
        _ => pyrepr(v),
    }
}

/// Python's `repr()` of a parsed JSON value.
pub fn pyrepr(v: &Value) -> String {
    match v {
        Value::Null => "None".into(),
        Value::Bool(b) => {
            if *b {
                "True".into()
            } else {
                "False".into()
            }
        }
        Value::Number(n) => {
            if let Some(i) = n.as_i64() {
                i.to_string()
            } else if let Some(u) = n.as_u64() {
                u.to_string()
            } else {
                float_repr(n.as_f64().unwrap_or(f64::NAN))
            }
        }
        Value::String(s) => str_repr(s),
        Value::Array(a) => format!("[{}]", a.iter().map(pyrepr).collect::<Vec<_>>().join(", ")),
        Value::Object(m) => format!(
            "{{{}}}",
            m.iter()
                .map(|(k, x)| format!("{}: {}", str_repr(k), pyrepr(x)))
                .collect::<Vec<_>>()
                .join(", ")
        ),
    }
}

/// Python's `repr(str)` (printable characters kept, quotes chosen like Python).
pub fn str_repr(s: &str) -> String {
    let q = if s.contains('\'') && !s.contains('"') {
        '"'
    } else {
        '\''
    };
    let mut out = String::new();
    out.push(q);
    for c in s.chars() {
        match c {
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if c == q => {
                out.push('\\');
                out.push(c);
            }
            c if (c as u32) < 0x20 || c as u32 == 0x7f => {
                out.push_str(&format!("\\x{:02x}", c as u32))
            }
            c => out.push(c),
        }
    }
    out.push(q);
    out
}

/// Python truthiness of an optional value (`x or default`).
pub fn truthy(v: Option<&Value>) -> bool {
    match v {
        None | Some(Value::Null) => false,
        Some(Value::Bool(b)) => *b,
        Some(Value::Number(n)) => n.as_f64().map(|f| f != 0.0).unwrap_or(true),
        Some(Value::String(s)) => !s.is_empty(),
        Some(Value::Array(a)) => !a.is_empty(),
        Some(Value::Object(m)) => !m.is_empty(),
    }
}

/// A number as f64 (ints too), for `:.1f` style formats.
pub fn num(v: Option<&Value>) -> f64 {
    v.and_then(|x| x.as_f64()).unwrap_or(0.0)
}

/// Python's `format(x, 'g')` (6 significant digits, trailing zeros dropped).
pub fn fmt_g(x: f64) -> String {
    if x.is_nan() {
        return "nan".into();
    }
    if x.is_infinite() {
        return if x > 0.0 { "inf".into() } else { "-inf".into() };
    }
    if x == 0.0 {
        return if x.is_sign_negative() {
            "-0".into()
        } else {
            "0".into()
        };
    }
    let e_s = format!("{:.5e}", x);
    let (mant, exp) = e_s.split_once('e').unwrap();
    let exp: i32 = exp.parse().unwrap();
    if (-4..6).contains(&exp) {
        let prec = (5 - exp).max(0) as usize;
        strip_zeros(&format!("{:.*}", prec, x))
    } else {
        format!(
            "{}e{}{:02}",
            strip_zeros(mant),
            if exp < 0 { '-' } else { '+' },
            exp.abs()
        )
    }
}

fn strip_zeros(s: &str) -> String {
    if s.contains('.') {
        s.trim_end_matches('0').trim_end_matches('.').to_string()
    } else {
        s.to_string()
    }
}

/// Python 3's `round(x)` (half to even).
pub fn round_even(x: f64) -> i64 {
    let r = x.round();
    if (x - x.trunc()).abs() == 0.5 {
        let t = x.trunc();
        if (t as i64) % 2 == 0 {
            t as i64
        } else {
            r as i64
        }
    } else {
        r as i64
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn floats() {
        assert_eq!(float_repr(58.9), "58.9");
        assert_eq!(float_repr(1e-5), "1e-05");
        assert_eq!(float_repr(0.0001), "0.0001");
        assert_eq!(float_repr(1e16), "1e+16");
        assert_eq!(float_repr(123456789012345680.0), "1.2345678901234568e+17");
        assert_eq!(float_repr(100000.0), "100000.0");
        assert_eq!(float_repr(-0.5), "-0.5");
        assert_eq!(float_repr(0.0), "0.0");
        assert_eq!(float_repr(1.5e300), "1.5e+300");
    }

    #[test]
    fn g_and_round() {
        assert_eq!(fmt_g(20.0), "20");
        assert_eq!(fmt_g(0.5), "0.5");
        assert_eq!(fmt_g(60.0), "60");
        assert_eq!(fmt_g(1234567.0), "1.23457e+06");
        assert_eq!(fmt_g(0.00001), "1e-05");
        assert_eq!(round_even(2.5), 2);
        assert_eq!(round_even(3.5), 4);
        assert_eq!(round_even(1.4), 1);
    }

    #[test]
    fn dumps_like_python() {
        let v = json!({"a": 1, "b": [1, 2.5, {}], "c": {"d": "é\n"}, "e": [], "f": null});
        assert_eq!(
            dumps(&v, None),
            r#"{"a": 1, "b": [1, 2.5, {}], "c": {"d": "\u00e9\n"}, "e": [], "f": null}"#
        );
        assert_eq!(
            dumps(&v, Some(2)),
            "{\n  \"a\": 1,\n  \"b\": [\n    1,\n    2.5,\n    {}\n  ],\n  \"c\": {\n    \"d\": \"\\u00e9\\n\"\n  },\n  \"e\": [],\n  \"f\": null\n}"
        );
        assert_eq!(
            pyrepr(&json!(["a", "it's", 1, null, true])),
            r#"['a', "it's", 1, None, True]"#
        );
    }
}
