// SPDX-License-Identifier: MIT
//! A small argparse work-alike: the same command lines parse the same way as
//! the Python tools did (long options with "=" or a separate value, unique
//! prefixes, "-5" as a positional, nargs ? / *, choices, mutually exclusive
//! flags), and errors come out in the same "<prog>: ERROR: <message>" form
//! on stdout and stderr with exit status 2.

use std::collections::HashMap;

#[derive(Clone, Copy, PartialEq)]
pub enum Ty {
    Str,
    Int,
    Float,
}

#[derive(Clone, Copy, PartialEq)]
pub enum Kind {
    /// store_true
    Flag,
    /// one value
    Val,
    /// nargs='?' with this const when the value is left out
    OptVal(&'static str),
}

#[derive(Clone, Copy, PartialEq)]
pub enum Nargs {
    One,
    Opt,
    Star,
    Plus,
}

#[derive(Clone)]
pub struct Opt {
    pub names: Vec<&'static str>,
    pub dest: &'static str,
    pub kind: Kind,
    pub ty: Ty,
    pub default: Option<&'static str>,
    pub choices: Vec<&'static str>,
    pub metavar: Option<&'static str>,
    pub group: u8,
    pub help: &'static str,
}

#[derive(Clone)]
pub struct Pos {
    pub dest: &'static str,
    pub nargs: Nargs,
    pub ty: Ty,
    pub default: Option<&'static str>,
    pub choices: Vec<&'static str>,
    pub help: &'static str,
}

#[derive(Clone, Default)]
pub struct Parser {
    pub prog: String,
    pub opts: Vec<Opt>,
    pub pos: Vec<Pos>,
    pub description: &'static str,
    /// Reference help/usage for existing CLIs whose formatting is part of
    /// their compatibility contract. Generated once, never needs Python at runtime.
    pub reference_help: Option<String>,
}

/// Parsed values: dest -> values (flags: "1" when set).
#[derive(Default, Debug, Clone)]
pub struct Args {
    pub vals: HashMap<String, Vec<String>>,
}

impl Args {
    pub fn get(&self, k: &str) -> Option<&str> {
        self.vals.get(k).and_then(|v| v.first()).map(|s| s.as_str())
    }
    pub fn flag(&self, k: &str) -> bool {
        self.get(k).is_some()
    }
    pub fn list(&self, k: &str) -> Vec<String> {
        self.vals.get(k).cloned().unwrap_or_default()
    }
    pub fn int(&self, k: &str) -> Option<i64> {
        self.get(k).and_then(|s| parse_int(s))
    }
    pub fn float(&self, k: &str) -> Option<f64> {
        self.get(k).and_then(|s| parse_float(s))
    }
    pub fn set(&mut self, k: &str, v: &str) {
        self.vals.insert(k.to_string(), vec![v.to_string()]);
    }
}

pub fn parse_int(s: &str) -> Option<i64> {
    let t: String = s.trim().chars().filter(|c| *c != '_').collect();
    let t = t.strip_prefix('+').unwrap_or(&t);
    t.parse::<i64>().ok()
}

pub fn parse_float(s: &str) -> Option<f64> {
    let t: String = s.trim().chars().filter(|c| *c != '_').collect();
    let l = t.to_ascii_lowercase();
    match l.trim_start_matches(['+', '-']) {
        "inf" | "infinity" | "nan" => {}
        x if x.chars().any(|c| c.is_ascii_alphabetic() && c != 'e') => return None,
        _ => {}
    }
    t.parse::<f64>().ok()
}

/// argparse's '^-\d+$|^-\d*\.\d+$'
fn negative_number(s: &str) -> bool {
    let b = s.as_bytes();
    if b.len() < 2 || b[0] != b'-' {
        return false;
    }
    let r = &s[1..];
    if r.chars().all(|c| c.is_ascii_digit()) {
        return true;
    }
    if let Some((a, c)) = r.split_once('.') {
        return a.chars().all(|c| c.is_ascii_digit())
            && !c.is_empty()
            && c.chars().all(|c| c.is_ascii_digit());
    }
    false
}

/// Looks like an option (not a positional): "-x", "--x", not "-", not "-5".
pub fn optionish(s: &str) -> bool {
    s.starts_with('-') && s != "-" && !negative_number(s)
}

pub struct Error(pub String);

impl Opt {
    pub fn flag(names: &[&'static str], dest: &'static str) -> Opt {
        Opt {
            names: names.to_vec(),
            dest,
            kind: Kind::Flag,
            ty: Ty::Str,
            default: None,
            choices: vec![],
            metavar: None,
            group: 0,
            help: "",
        }
    }
    pub fn val(
        names: &[&'static str],
        dest: &'static str,
        ty: Ty,
        default: Option<&'static str>,
    ) -> Opt {
        Opt {
            names: names.to_vec(),
            dest,
            kind: Kind::Val,
            ty,
            default,
            choices: vec![],
            metavar: None,
            group: 0,
            help: "",
        }
    }
    pub fn choices(mut self, c: &[&'static str]) -> Opt {
        self.choices = c.to_vec();
        self
    }
    pub fn metavar(mut self, m: &'static str) -> Opt {
        self.metavar = Some(m);
        self
    }
    pub fn group(mut self, g: u8) -> Opt {
        self.group = g;
        self
    }
    pub fn help(mut self, h: &'static str) -> Opt {
        self.help = h;
        self
    }
    fn label(&self) -> String {
        self.names.join("/")
    }
    fn mv(&self) -> String {
        if !self.choices.is_empty() {
            return format!("{{{}}}", self.choices.join(","));
        }
        self.metavar
            .map(|s| s.to_string())
            .unwrap_or_else(|| self.dest.to_uppercase())
    }
    fn usage(&self) -> String {
        let n = self.names[0];
        match self.kind {
            Kind::Flag => n.to_string(),
            Kind::Val => format!("{} {}", n, self.mv()),
            Kind::OptVal(_) => format!("{} [{}]", n, self.mv()),
        }
    }
}

impl Pos {
    pub fn new(dest: &'static str, nargs: Nargs, ty: Ty, default: Option<&'static str>) -> Pos {
        Pos {
            dest,
            nargs,
            ty,
            default,
            choices: vec![],
            help: "",
        }
    }
    pub fn choices(mut self, c: &[&'static str]) -> Pos {
        self.choices = c.to_vec();
        self
    }
    pub fn help(mut self, h: &'static str) -> Pos {
        self.help = h;
        self
    }
    fn mv(&self) -> String {
        if !self.choices.is_empty() {
            format!("{{{}}}", self.choices.join(","))
        } else {
            self.dest.to_string()
        }
    }
}

fn check_value(name: &str, ty: Ty, choices: &[&str], v: &str) -> Result<(), Error> {
    let tyname = match ty {
        Ty::Int => "int",
        Ty::Float => "float",
        Ty::Str => "",
    };
    let ok = match ty {
        Ty::Int => parse_int(v).is_some(),
        Ty::Float => parse_float(v).is_some(),
        Ty::Str => true,
    };
    if !ok {
        return Err(Error(format!(
            "argument {name}: invalid {tyname} value: {}",
            crate::pyjson::str_repr(v)
        )));
    }
    if !choices.is_empty() {
        let hit = match ty {
            Ty::Int => choices.iter().any(|c| parse_int(c) == parse_int(v)),
            _ => choices.contains(&v),
        };
        if !hit {
            let shown = if cfg!(unix) && ty == Ty::Int {
                parse_int(v).unwrap().to_string()
            } else {
                crate::pyjson::str_repr(v)
            };
            let list = choice_list(choices, ty == Ty::Int);
            return Err(Error(format!(
                "argument {name}: invalid choice: {shown} (choose from {list})"
            )));
        }
    }
    Ok(())
}
/// Match the reference baselines: Windows Python 3.14, Linux Python 3.10.
pub fn choice_list(choices: &[&str], numeric: bool) -> String {
    if cfg!(unix) && !numeric {
        choices
            .iter()
            .map(|c| crate::pyjson::str_repr(c))
            .collect::<Vec<_>>()
            .join(", ")
    } else {
        choices.join(", ")
    }
}

pub enum Outcome {
    Args(Args),
    Help,
}

impl Parser {
    pub fn new(prog: &str) -> Parser {
        Parser {
            prog: prog.to_string(),
            ..Default::default()
        }
    }
    pub fn opt(&mut self, o: Opt) -> &mut Self {
        self.opts.push(o);
        self
    }
    pub fn pos(&mut self, p: Pos) -> &mut Self {
        self.pos.push(p);
        self
    }

    pub fn usage(&self) -> String {
        if let Some(help) = &self.reference_help {
            return help
                .split_once("\n\n")
                .map(|(usage, _)| usage.to_string() + "\n")
                .unwrap_or_else(|| help.clone());
        }
        let mut parts = vec![format!("usage: {}", self.prog), "[-h]".to_string()];
        let mut done_groups = vec![];
        for o in &self.opts {
            if o.group != 0 {
                if done_groups.contains(&o.group) {
                    continue;
                }
                done_groups.push(o.group);
                let g: Vec<String> = self
                    .opts
                    .iter()
                    .filter(|x| x.group == o.group)
                    .map(|x| x.usage())
                    .collect();
                parts.push(format!("[{}]", g.join(" | ")));
            } else {
                parts.push(format!("[{}]", o.usage()));
            }
        }
        for p in &self.pos {
            parts.push(match p.nargs {
                Nargs::One => p.mv(),
                Nargs::Opt => format!("[{}]", p.mv()),
                Nargs::Star => format!("[{} ...]", p.mv()),
                Nargs::Plus => format!("{} [{} ...]", p.mv(), p.mv()),
            });
        }
        parts.join(" ") + "\n"
    }

    pub fn help_text(&self) -> String {
        if let Some(help) = &self.reference_help {
            return help.clone();
        }
        let mut s = self.usage();
        if !self.description.is_empty() {
            s += &format!("\n{}\n", self.description);
        }
        if !self.pos.is_empty() {
            s += "\npositional arguments:\n";
            for p in &self.pos {
                s += &format!("  {:<20}{}\n", p.mv(), p.help);
            }
        }
        s += "\noptions:\n  -h, --help          show this help message and exit\n";
        for o in &self.opts {
            let mut names = o.names.join(", ");
            match o.kind {
                Kind::Flag => {}
                Kind::Val => names += &format!(" {}", o.mv()),
                Kind::OptVal(_) => names += &format!(" [{}]", o.mv()),
            }
            if names.len() > 18 {
                s += &format!("  {names}\n");
                if !o.help.is_empty() {
                    s += &format!("{:22}{}\n", "", o.help);
                }
            } else {
                s += &format!("  {:<20}{}\n", names, o.help);
            }
        }
        s
    }

    /// The error the way the Python tools printed it: on stdout and stderr,
    /// exit status 2.
    pub fn fail(&self, msg: &str) -> ! {
        let tool = self.prog.split_whitespace().next().unwrap_or("pin");
        let m = format!("{tool}: ERROR: {msg}\n{}", self.usage());
        println!("{m}");
        eprintln!("{m}");
        std::process::exit(2)
    }

    fn find_long(&self, name: &str) -> Result<usize, Error> {
        if let Some(i) = self.opts.iter().position(|o| o.names.contains(&name)) {
            return Ok(i);
        }
        if name.starts_with("--") {
            let hits: Vec<(usize, &str)> = self
                .opts
                .iter()
                .enumerate()
                .flat_map(|(i, o)| {
                    o.names
                        .iter()
                        .filter(|n| n.starts_with("--") && n.starts_with(name))
                        .map(move |n| (i, *n))
                })
                .collect();
            if !hits.is_empty() && hits.iter().all(|h| h.0 == hits[0].0) {
                return Ok(hits[0].0);
            }
            if hits.len() > 1 {
                let names: Vec<&str> = hits.iter().map(|h| h.1).collect();
                return Err(Error(format!(
                    "ambiguous option: {} could match {}",
                    name,
                    names.join(", ")
                )));
            }
        }
        Err(Error(String::new()))
    }

    /// Parse argv (without the program name). Global-style: stops at the
    /// first positional if `stop_at_pos` (returns the rest in "__rest").
    pub fn parse(&self, argv: &[String], stop_at_pos: bool) -> Result<Outcome, Error> {
        let mut a = Args::default();
        let mut posv: Vec<String> = vec![];
        let mut unknown: Vec<String> = vec![];
        let mut seen_group: HashMap<u8, String> = HashMap::new();
        let mut i = 0;
        let mut only_pos = false;
        while i < argv.len() {
            let s = &argv[i];
            i += 1;
            if !only_pos && s == "--" {
                only_pos = true;
                continue;
            }
            if only_pos || !optionish(s) {
                if stop_at_pos {
                    a.vals.insert("__cmd".into(), vec![s.clone()]);
                    a.vals.insert("__rest".into(), argv[i..].to_vec());
                    return self.finish(a, posv, unknown).map(Outcome::Args);
                }
                posv.push(s.clone());
                continue;
            }
            if s == "-h"
                || s == "--help"
                || (s.len() > 3 && "--help".starts_with(s.as_str()) && self.find_long(s).is_err())
            {
                return Ok(Outcome::Help);
            }
            let (name, inline) = match s.split_once('=') {
                Some((n, v)) if n.starts_with("--") => (n.to_string(), Some(v.to_string())),
                _ => (s.clone(), None),
            };
            let oi = match self.find_long(&name) {
                Ok(i) => i,
                Err(Error(m)) if !m.is_empty() => return Err(Error(m)),
                Err(_) => {
                    unknown.push(s.clone());
                    continue;
                }
            };
            let o = &self.opts[oi];
            let label = o.label();
            if o.group != 0 {
                if let Some(prev) = seen_group.get(&o.group) {
                    if *prev != label {
                        return Err(Error(format!(
                            "argument {label}: not allowed with argument {prev}"
                        )));
                    }
                }
                seen_group.insert(o.group, label.clone());
            }
            match o.kind {
                Kind::Flag => {
                    if inline.is_some() {
                        return Err(Error(format!(
                            "argument {label}: ignored explicit argument {}",
                            crate::pyjson::str_repr(inline.as_deref().unwrap())
                        )));
                    }
                    a.set(o.dest, "1");
                }
                Kind::Val => {
                    let v = if let Some(v) = inline {
                        v
                    } else if i < argv.len() && !optionish(&argv[i]) {
                        i += 1;
                        argv[i - 1].clone()
                    } else {
                        return Err(Error(format!("argument {label}: expected one argument")));
                    };
                    check_value(&label, o.ty, &o.choices, &v)?;
                    a.set(o.dest, &v);
                }
                Kind::OptVal(c) => {
                    let v = if let Some(v) = inline {
                        v
                    } else if i < argv.len() && !optionish(&argv[i]) {
                        i += 1;
                        argv[i - 1].clone()
                    } else {
                        c.to_string()
                    };
                    check_value(&label, o.ty, &o.choices, &v)?;
                    a.set(o.dest, &v);
                }
            }
        }
        if stop_at_pos {
            return self.finish(a, posv, unknown).map(Outcome::Args);
        }
        self.finish(a, posv, unknown).map(Outcome::Args)
    }

    fn finish(
        &self,
        mut a: Args,
        posv: Vec<String>,
        mut unknown: Vec<String>,
    ) -> Result<Args, Error> {
        for o in &self.opts {
            if !a.vals.contains_key(o.dest) {
                if let Some(d) = o.default {
                    a.set(o.dest, d);
                }
            }
        }
        let mut k = 0;
        let mut missing = vec![];
        // a global parser that stopped at the subcommand: that is its positional
        let pos: &[Pos] = if a.vals.contains_key("__cmd") {
            &[]
        } else {
            &self.pos
        };
        for (pi, p) in pos.iter().enumerate() {
            let needed_after = pos[pi + 1..]
                .iter()
                .filter(|q| q.nargs == Nargs::One || q.nargs == Nargs::Plus)
                .count();
            let avail = posv.len().saturating_sub(k).saturating_sub(needed_after);
            match p.nargs {
                Nargs::One => {
                    if k < posv.len() {
                        check_value(p.dest, p.ty, &p.choices, &posv[k])?;
                        a.set(p.dest, &posv[k]);
                        k += 1;
                    } else {
                        missing.push(p.dest);
                    }
                }
                Nargs::Opt => {
                    if avail > 0 {
                        check_value(p.dest, p.ty, &p.choices, &posv[k])?;
                        a.set(p.dest, &posv[k]);
                        k += 1;
                    } else if let Some(d) = p.default {
                        a.set(p.dest, d);
                    }
                }
                Nargs::Star | Nargs::Plus => {
                    if avail == 0 && p.nargs == Nargs::Plus {
                        missing.push(p.dest);
                    }
                    let v: Vec<String> = posv[k..k + avail].to_vec();
                    for x in &v {
                        check_value(p.dest, p.ty, &p.choices, x)?;
                    }
                    k += avail;
                    a.vals.insert(p.dest.to_string(), v);
                }
            }
        }
        if !missing.is_empty() {
            return Err(Error(format!(
                "the following arguments are required: {}",
                missing.join(", ")
            )));
        }
        unknown.extend(posv[k..].iter().cloned());
        if !unknown.is_empty() {
            return Err(Error(format!(
                "unrecognized arguments: {}",
                unknown.join(" ")
            )));
        }
        Ok(a)
    }

    /// Parse or exit (help: print it, status 0; error: `fail`).
    pub fn parse_or_exit(&self, argv: &[String], stop_at_pos: bool) -> Args {
        match self.parse(argv, stop_at_pos) {
            Ok(Outcome::Args(a)) => a,
            Ok(Outcome::Help) => {
                print!("{}", self.help_text());
                std::process::exit(0)
            }
            Err(Error(m)) => self.fail(&m),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sv(a: &[&str]) -> Vec<String> {
        a.iter().map(|s| s.to_string()).collect()
    }

    fn lock_parser() -> Parser {
        let mut p = Parser::new("pinctl lock");
        p.opt(Opt::val(&["--owner", "--name"], "owner", Ty::Str, None));
        p.opt(Opt::flag(&["--status"], "status"));
        p.opt(
            Opt {
                kind: Kind::OptVal("60"),
                ..Opt::val(&["--wait"], "wait", Ty::Float, Some("0"))
            }
            .metavar("MIN"),
        );
        p
    }

    fn ok(p: &Parser, a: &[&str]) -> Args {
        match p.parse(&sv(a), false) {
            Ok(Outcome::Args(a)) => a,
            Ok(Outcome::Help) => panic!("help"),
            Err(Error(m)) => panic!("{m}"),
        }
    }

    fn err(p: &Parser, a: &[&str]) -> String {
        match p.parse(&sv(a), false) {
            Err(Error(m)) => m,
            _ => panic!("no error"),
        }
    }

    #[test]
    fn lock_forms() {
        let p = lock_parser();
        let a = ok(&p, &["--wait", "20", "--name", "A-planes"]);
        assert_eq!(a.float("wait"), Some(20.0));
        assert_eq!(a.get("owner"), Some("A-planes"));
        assert_eq!(ok(&p, &["--wait"]).float("wait"), Some(60.0));
        assert_eq!(ok(&p, &[]).float("wait"), Some(0.0));
        assert_eq!(
            ok(&p, &["--wai=5", "--own", "x y"]).get("owner"),
            Some("x y")
        );
        assert!(ok(&p, &["--status"]).flag("status"));
        assert_eq!(
            err(&p, &["--wait", "x"]),
            "argument --wait: invalid float value: 'x'"
        );
        assert_eq!(err(&p, &["extra"]), "unrecognized arguments: extra");
        assert_eq!(
            err(&p, &["--name"]),
            "argument --owner/--name: expected one argument"
        );
    }

    #[test]
    fn positionals() {
        let mut p = Parser::new("pinctl pad");
        p.pos(Pos::new("name", Nargs::One, Ty::Str, None));
        p.pos(Pos::new("value", Nargs::Opt, Ty::Int, None));
        p.opt(Opt::flag(&["--down"], "down").group(1));
        p.opt(Opt::flag(&["--up"], "up").group(1));
        p.opt(Opt::val(&["--hold"], "hold", Ty::Int, Some("80")));
        let a = ok(&p, &["lx", "-32768"]);
        assert_eq!(a.int("value"), Some(-32768));
        assert_eq!(a.int("hold"), Some(80));
        assert_eq!(
            err(&p, &["a", "--down", "--up"]),
            "argument --up: not allowed with argument --down"
        );
        assert_eq!(err(&p, &[]), "the following arguments are required: name");
        let mut m = Parser::new("pinctl mouse");
        m.pos(Pos::new("what", Nargs::One, Ty::Str, None).choices(&["move", "click"]));
        m.pos(Pos::new("args", Nargs::Star, Ty::Str, None));
        let a = ok(&m, &["move", "-5", "3"]);
        assert_eq!(a.list("args"), vec!["-5", "3"]);
        assert_eq!(
            err(&m, &["zoom"]),
            if cfg!(unix) {
                "argument what: invalid choice: 'zoom' (choose from 'move', 'click')"
            } else {
                "argument what: invalid choice: 'zoom' (choose from move, click)"
            }
        );
        let mut s = Parser::new("pinctl shot");
        s.opt(Opt::val(&["--scale"], "scale", Ty::Int, Some("1")).choices(&["1", "2", "4"]));
        assert_eq!(
            err(&s, &["--scale", "3"]),
            if cfg!(unix) {
                "argument --scale: invalid choice: 3 (choose from 1, 2, 4)"
            } else {
                "argument --scale: invalid choice: '3' (choose from 1, 2, 4)"
            }
        );
    }
}
