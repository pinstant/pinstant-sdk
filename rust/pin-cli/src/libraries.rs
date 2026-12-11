// SPDX-License-Identifier: MIT
//! Source-library resolution and lock files. One selected version per name.
use crate::{
    project::{self, err, strings, strval, R},
    semver,
};
use serde_json::{json, Value};
use std::{
    collections::{BTreeMap, BTreeSet, HashSet},
    fs,
    path::{Path, PathBuf},
};
fn field(v: &Value, k: &str) -> String {
    v.get(k).map(crate::pyjson::pystr).unwrap_or("None".into())
}
fn name_ok(s: &str) -> bool {
    regex::Regex::new(r"^[a-z0-9][a-z0-9_-]{0,63}$")
        .unwrap()
        .is_match(s)
}
fn nonempty(v: &Value) -> bool {
    v.as_str().is_some_and(|s| !s.trim().is_empty())
}
fn object(v: &Value) -> serde_json::Map<String, Value> {
    v.as_object().cloned().unwrap_or_default()
}
pub fn check_meta(m: &Value) -> Vec<String> {
    let mut e = vec![];
    if !m["name"].is_string() || !name_ok(strval(m, "name", "")) {
        e.push("\"name\": [a-z0-9_-], <= 64 chars".into());
    }
    match semver::parse(strval(m, "version", "")) {
        Ok((_, n)) if n != 3 => e.push("\"version\" must be MAJOR.MINOR.PATCH".into()),
        Err(err) => e.push(format!("\"version\": {err}")),
        _ => {}
    }
    if m["revision"].as_i64().is_none_or(|n| n < 1) {
        e.push("\"revision\": integer >= 1".into());
    }
    if !nonempty(&m["license"]) {
        e.push("\"license\": an SPDX expression is required".into());
    }
    if m["license_files"].as_array().is_none_or(Vec::is_empty) {
        e.push("\"license_files\": at least one licence file".into());
    }
    if !nonempty(&m["attribution"]) {
        e.push("\"attribution\": a one-line credit is required".into());
    }
    match semver::requirement(strval(m, "sdk", "")) {
        Ok((None, _)) => e.push("\"sdk\" needs a minimum (e.g. \">=1.0, <2.0\")".into()),
        Err(err) => e.push(format!("\"sdk\": {err}")),
        _ => {}
    }
    if !["c", "cpp"].contains(&strval(m, "lang", "c")) {
        e.push("\"lang\": \"c\" or \"cpp\"".into());
    }
    if crate::pyjson::truthy(m.get("homepage"))
        && !regex::Regex::new(r"^https?://")
            .unwrap()
            .is_match(&field(m, "homepage"))
    {
        e.push("\"homepage\" must be an http(s) URL (or empty)".into());
    }
    if m["sources"].as_array().is_none_or(Vec::is_empty) {
        e.push("\"sources\": a list of source globs".into());
    }
    for k in [
        "exclude",
        "include",
        "public_include",
        "defines",
        "public_defines",
        "cflags",
        "provides",
        "license_files",
    ] {
        if m.get(k).is_some_and(|v| {
            v.as_array()
                .is_none_or(|a| a.iter().any(|v| !v.is_string()))
        }) {
            e.push(format!("\"{k}\" must be a list of strings"));
        }
    }
    for (n, s) in object(&m["dependencies"]) {
        if let Err(err) = semver::requirement(spec_req(&s)) {
            e.push(format!("dependency {n}: {err}"));
        }
    }
    for f in strings(&m["features"], "default") {
        if m["features"].get(&f).is_none() {
            e.push(format!("features.default: unknown feature {f}"));
        }
    }
    e
}
pub fn load_meta(dir: &Path) -> R<Value> {
    let path = dir.join("lib.json");
    if !path.is_file() {
        return Err(format!(
            "{}: no lib.json (see docs/libraries.md)",
            dir.display()
        ));
    }
    let m: Value = serde_json::from_slice(&fs::read(&path).map_err(err)?)
        .map_err(|e| format!("{}: {e}", path.display()))?;
    let errors = check_meta(&m);
    if !errors.is_empty() {
        return Err(format!("{}:\n  {}", path.display(), errors.join("\n  ")));
    }
    Ok(m)
}
fn spec_req(s: &Value) -> &str {
    if s.is_object() {
        strval(s, "version", "*")
    } else {
        s.as_str().filter(|s| !s.is_empty()).unwrap_or("*")
    }
}
#[derive(Clone)]
struct Candidate {
    meta: Value,
    path: Option<PathBuf>,
    locked: bool,
}
impl Candidate {
    fn label(&self) -> String {
        format!(
            "{} {}-r{}",
            field(&self.meta, "name"),
            field(&self.meta, "version"),
            field(&self.meta, "revision")
        )
    }
    fn version(&self) -> R<semver::Version> {
        Ok(semver::parse(strval(&self.meta, "version", ""))?.0)
    }
    fn features(&self, spec: &Value) -> BTreeSet<String> {
        let mut features: BTreeSet<_> = strings(spec, "features").into_iter().collect();
        if spec["default-features"] != false {
            features.extend(strings(&self.meta["features"], "default"));
        }
        features
    }
    fn deps(&self, features: &BTreeSet<String>) -> serde_json::Map<String, Value> {
        let mut deps = object(&self.meta["dependencies"]);
        for f in features {
            deps.extend(object(&self.meta["features"][f]["dependencies"]));
        }
        deps
    }
}
struct Registry {
    label: String,
    url: String,
    token: Option<String>,
    index: BTreeMap<String, Value>,
    identity: Option<Value>,
}
impl Registry {
    fn new() -> R<Self> {
        let (label, url, token) = crate::stores::resolve(None)?;
        Ok(Self {
            label,
            url,
            token,
            index: BTreeMap::new(),
            identity: None,
        })
    }
    fn index(&mut self, name: &str) -> R<Value> {
        if let Some(v) = self.index.get(name) {
            return Ok(v.clone());
        }
        let j = crate::stores::http_json(
            &format!("{}/api/v1/libs/{}", self.url, crate::util::quote(name)),
            self.token.as_deref(),
        )?;
        if j["_status"] == 404 {
            return Err(format!(
                "no library \"{name}\" on {} ({}): {} (pin search <words>)",
                self.label,
                self.url,
                strval(&j, "error", "not found")
            ));
        }
        if j.get("_status").is_some() || !j["versions"].is_array() {
            return Err(format!(
                "{}: library index for {name} failed: {}",
                self.url,
                j.get("error")
                    .map(crate::pyjson::pystr)
                    .unwrap_or_else(|| crate::pyjson::pyrepr(&j))
            ));
        }
        self.index.insert(name.into(), j.clone());
        Ok(j)
    }
    fn reference(&mut self) -> Value {
        if self.identity.is_none() {
            self.identity = Some(crate::stores::identity(&self.url).unwrap_or(json!({})));
        }
        json!({"store_id":self.identity.as_ref().unwrap()["store_id"],"url":self.url})
    }
}
#[derive(Clone)]
struct Requirement {
    range: String,
    who: String,
    spec: Value,
}
type Reqs = BTreeMap<String, Vec<Requirement>>;
type Chosen = BTreeMap<String, Candidate>;
struct Resolver {
    dir: PathBuf,
    proj: Value,
    sdk: String,
    lock: BTreeMap<String, Value>,
    update: Option<BTreeSet<String>>,
    registry: Option<Registry>,
    cache: BTreeMap<String, Vec<Candidate>>,
    conflicts: BTreeMap<String, (Vec<Requirement>, Vec<Candidate>)>,
}
impl Resolver {
    fn new(dir: &Path, proj: &Value, lock: &Value, update: Option<BTreeSet<String>>) -> R<Self> {
        let minimum = proj["sdk_min"]
            .as_str()
            .or_else(|| proj["sdk"].as_str())
            .map(str::to_string)
            .unwrap_or(project::version()?);
        let sdk = regex::Regex::new(r"\d+(\.\d+){0,2}")
            .unwrap()
            .find(&minimum)
            .ok_or("invalid SDK version")?
            .as_str()
            .to_string();
        let lock = lock["packages"]
            .as_array()
            .map(|a| {
                a.iter()
                    .filter_map(|p| p["name"].as_str().map(|n| (n.into(), p.clone())))
                    .collect()
            })
            .unwrap_or_default();
        Ok(Self {
            dir: dir.into(),
            proj: proj.clone(),
            sdk,
            lock,
            update,
            registry: None,
            cache: BTreeMap::new(),
            conflicts: BTreeMap::new(),
        })
    }
    fn registry(&mut self) -> R<&mut Registry> {
        if self.registry.is_none() {
            self.registry = Some(Registry::new()?);
        }
        Ok(self.registry.as_mut().unwrap())
    }
    fn candidates(&mut self, name: &str, spec: &Value) -> R<Vec<Candidate>> {
        let override_spec = &self.proj["overrides"][name];
        let s = if override_spec.is_object() {
            override_spec.clone()
        } else if crate::pyjson::truthy(Some(override_spec)) {
            json!({"path":override_spec})
        } else {
            spec.clone()
        };
        if let Some(path) = s["path"].as_str() {
            let dir = project::abs(&self.dir.join(path))?;
            let mut m = load_meta(&dir)?;
            if m["name"] != name {
                return Err(format!(
                    "{}/lib.json is \"{}\", but pin.json calls it \"{name}\"",
                    dir.display(),
                    field(&m, "name")
                ));
            }
            m["name"] = json!(name);
            return Ok(vec![Candidate {
                meta: m,
                path: Some(dir),
                locked: false,
            }]);
        }
        let index = self.registry()?.index(name)?;
        let locked = self.lock.get(name);
        let keep = locked.is_some_and(|p| p["source"] != "path")
            && (self.update.is_none()
                || self
                    .update
                    .as_ref()
                    .is_some_and(|u| !u.is_empty() && !u.contains(name)));
        let sdk_v = semver::parse(&self.sdk)?.0;
        let mut out = vec![];
        for v in index["versions"].as_array().unwrap() {
            let mut meta = v.clone();
            meta["name"] = json!(name);
            let is_locked = keep
                && locked.is_some_and(|p| {
                    p["version"] == v["version"] && p["revision"] == v["revision"]
                });
            if v["yanked"] == true && !is_locked {
                continue;
            }
            if !semver::matches(strval(v, "sdk", "*"), sdk_v)? {
                continue;
            }
            if v["compat"][&self.sdk]["result"] == "failed" && !is_locked {
                continue;
            }
            out.push(Candidate {
                meta,
                path: None,
                locked: is_locked,
            });
        }
        out.sort_by(|a, b| {
            b.locked
                .cmp(&a.locked)
                .then_with(|| {
                    b.version()
                        .unwrap_or([0; 3])
                        .cmp(&a.version().unwrap_or([0; 3]))
                })
                .then_with(|| {
                    b.meta["revision"]
                        .as_u64()
                        .cmp(&a.meta["revision"].as_u64())
                })
        });
        Ok(out)
    }
    fn solve(&mut self, reqs: Reqs, chosen: Chosen) -> R<Option<(Chosen, Reqs)>> {
        let pending = reqs.keys().find(|n| !chosen.contains_key(*n)).cloned();
        let name = match pending {
            Some(n) => n,
            None => return Ok(Some((chosen, reqs))),
        };
        let candidates = if let Some(c) = self.cache.get(&name) {
            c.clone()
        } else {
            let rs = &reqs[&name];
            let spec = rs
                .iter()
                .find(|r| r.spec["path"].is_string())
                .unwrap_or(&rs[0])
                .spec
                .clone();
            let cs = self.candidates(&name, &spec)?;
            self.cache.insert(name.clone(), cs.clone());
            cs
        };
        let fits = |c: &Candidate| -> R<bool> {
            let v = c.version()?;
            for r in &reqs[&name] {
                if !semver::matches(&r.range, v)? {
                    return Ok(false);
                }
            }
            Ok(true)
        };
        let mut any = false;
        for c in &candidates {
            any |= fits(c)?;
        }
        if !any {
            self.conflicts
                .insert(name.clone(), (reqs[&name].clone(), candidates.clone()));
        }
        for c in candidates {
            if !fits(&c)? {
                continue;
            }
            let mut features = BTreeSet::new();
            for r in &reqs[&name] {
                features.extend(c.features(&r.spec));
            }
            let mut new = reqs.clone();
            let mut okay = true;
            for (dn, ds) in c.deps(&features) {
                if !name_ok(&dn) {
                    continue;
                }
                let range = spec_req(&ds).to_string();
                new.entry(dn.clone()).or_default().push(Requirement {
                    range: range.clone(),
                    who: c.label(),
                    spec: ds,
                });
                if let Some(chosen) = chosen.get(&dn) {
                    if !semver::matches(&range, chosen.version()?)? {
                        okay = false;
                    }
                }
            }
            if !okay {
                continue;
            }
            let mut choices = chosen.clone();
            choices.insert(name.clone(), c);
            if let Some(result) = self.solve(new, choices)? {
                return Ok(Some(result));
            }
        }
        Ok(None)
    }
    fn features(&self, solution: &Chosen, reqs: &Reqs) -> R<BTreeMap<String, BTreeSet<String>>> {
        let mut out = BTreeMap::new();
        for (n, c) in solution {
            let mut features = BTreeSet::new();
            for r in reqs.get(n).into_iter().flatten() {
                features.extend(c.features(&r.spec));
            }
            let unknown: Vec<_> = features
                .iter()
                .filter(|f| c.meta["features"].get(*f).is_none())
                .cloned()
                .collect();
            if !unknown.is_empty() {
                let mut have: Vec<_> = object(&c.meta["features"])
                    .keys()
                    .filter(|k| *k != "default")
                    .cloned()
                    .collect();
                have.sort();
                return Err(format!(
                    "{} has no feature(s) {} (has: {})",
                    c.label(),
                    unknown.join(", "),
                    if have.is_empty() {
                        "none".into()
                    } else {
                        have.join(", ")
                    }
                ));
            }
            out.insert(n.clone(), features);
        }
        Ok(out)
    }
    fn resolve(&mut self) -> R<(Chosen, BTreeMap<String, BTreeSet<String>>, Reqs)> {
        let mut roots = object(&self.proj["dependencies"]);
        for (n, ov) in object(&self.proj["overrides"]) {
            if roots.contains_key(&n) {
                roots.insert(
                    n,
                    if ov.is_object() {
                        ov
                    } else {
                        json!({"path":ov})
                    },
                );
            }
        }
        let mut reqs: Reqs = roots
            .into_iter()
            .map(|(n, s)| {
                (
                    n,
                    vec![Requirement {
                        range: spec_req(&s).into(),
                        who: "pin.json".into(),
                        spec: s,
                    }],
                )
            })
            .collect();
        let mut result = None;
        for _ in 0..4 {
            let (solution, allreqs) = match self.solve(reqs.clone(), BTreeMap::new())? {
                Some(s) => s,
                None => {
                    let mut lines = vec![];
                    for (n, (rs, cs)) in &self.conflicts {
                        let want = rs
                            .iter()
                            .map(|r| format!("{} wants {}", r.who, r.range))
                            .collect::<Vec<_>>()
                            .join("; ");
                        let available = cs
                            .iter()
                            .take(6)
                            .map(|c| {
                                format!(
                                    "{}-r{}",
                                    field(&c.meta, "version"),
                                    field(&c.meta, "revision")
                                )
                            })
                            .collect::<Vec<_>>()
                            .join(", ");
                        lines.push(format!(
                            "{n}: {want} -> no version satisfies all (available: {})",
                            if available.is_empty() {
                                format!("none for SDK {}", self.sdk)
                            } else {
                                available
                            }
                        ));
                    }
                    if lines.is_empty() {
                        lines.push("the requirements conflict across libraries (try \"pin update\", or relax a range)".into());
                    }
                    return Err(
                        "cannot resolve dependencies:\n  ".to_string() + &lines.join("\n  ")
                    );
                }
            };
            let features = self.features(&solution, &allreqs)?;
            let mut extra = false;
            for (n, c) in &solution {
                for (dn, ds) in c.deps(&features[n]) {
                    if !allreqs.contains_key(&dn) {
                        reqs.entry(dn).or_default().push(Requirement {
                            range: spec_req(&ds).into(),
                            who: c.label(),
                            spec: ds,
                        });
                        extra = true;
                    }
                }
            }
            result = Some((solution, features, allreqs));
            if !extra {
                break;
            }
        }
        let result = result.ok_or("dependency resolution failed")?;
        let mut provided = BTreeMap::new();
        for (n, c) in &result.0 {
            let mut names = strings(&c.meta, "provides");
            names.push(n.clone());
            for name in names {
                if let Some(old) = provided.insert(name.clone(), n.clone()) {
                    if old != *n {
                        return Err(format!("{old} and {n} both provide \"{name}\" (their symbols would clash); drop one of them"));
                    }
                }
            }
        }
        Ok(result)
    }
}
pub fn read_lock(dir: &Path) -> R<Value> {
    match fs::read(dir.join("pin.lock")) {
        Ok(bytes) => serde_json::from_slice(&bytes).map_err(|e| format!("pin.lock: {e}")),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(json!({})),
        Err(e) => Err(e.to_string()),
    }
}
fn lock_satisfies(proj: &Value, lock: &Value) -> R<bool> {
    if lock["lock_version"] != 1 {
        return Ok(false);
    }
    let packages = lock["packages"]
        .as_array()
        .map(Vec::as_slice)
        .unwrap_or(&[]);
    for (n, s) in object(&proj["dependencies"]) {
        let p = match packages.iter().find(|p| p["name"] == n) {
            Some(p) => p,
            None => return Ok(false),
        };
        let path = s["path"].is_string();
        if path != (p["source"] == "path") {
            return Ok(false);
        }
        if !path && !semver::matches(spec_req(&s), semver::parse(strval(p, "version", ""))?.0)? {
            return Ok(false);
        }
        let features = strings(p, "features");
        if strings(&s, "features")
            .iter()
            .any(|f| !features.contains(f))
        {
            return Ok(false);
        }
    }
    for p in packages {
        for dependency in strings(p, "dependencies") {
            let name = dependency.split_whitespace().next().unwrap_or("");
            if !packages.iter().any(|p| p["name"] == name) {
                return Ok(false);
            }
        }
    }
    Ok(true)
}
pub fn resolve(
    dir: &Path,
    proj: &Value,
    update: Option<BTreeSet<String>>,
    locked: bool,
    quiet: bool,
    force: bool,
) -> R<Value> {
    let old = read_lock(dir)?;
    if update.is_none() && !force && lock_satisfies(proj, &old)? {
        return Ok(old);
    }
    if object(&proj["dependencies"]).is_empty() {
        if old["packages"].as_array().is_some_and(|a| !a.is_empty()) {
            fs::remove_file(dir.join("pin.lock")).map_err(err)?;
        }
        return Ok(json!({"lock_version":1,"packages":[]}));
    }
    if locked {
        return Err(
            "--locked: pin.lock is missing or out of date with pin.json (run \"pin update\")"
                .into(),
        );
    }
    let mut resolver = Resolver::new(dir, proj, &old, update)?;
    let (solution, features, _) = resolver.resolve()?;
    let mut packages = vec![];
    for (n, c) in &solution {
        let deps = c.deps(&features[n]);
        let mut depnames: Vec<_> = deps
            .keys()
            .filter_map(|n| {
                solution
                    .get(n)
                    .map(|c| format!("{n} {}", field(&c.meta, "version")))
            })
            .collect();
        depnames.sort();
        let mut p = json!({"name":n,"version":c.meta["version"],"revision":c.meta["revision"],"features":features[n],"license":c.meta["license"],"attribution":c.meta["attribution"],"abi_min_minor":c.meta.get("abi_min_minor").cloned().unwrap_or(json!(0)),"dependencies":depnames});
        if let Some(path) = &c.path {
            p["source"] = json!("path");
            p["path"] = json!(project::rel(path, Some(dir)).replace('\\', "/"));
        } else {
            p["source"] = json!("registry");
            p["registry"] = resolver.registry()?.reference();
            p["sha256"] = c.meta["sha256"].clone();
            p["url"] = c.meta["url"].clone();
        }
        packages.push(p);
    }
    let lock = json!({"lock_version":1,"sdk":project::version()?,"packages":packages});
    let path = dir.join("pin.lock");
    let tmp = dir.join("pin.lock.tmp");
    fs::write(&tmp, crate::pyjson::dumps(&lock, Some(2)) + "\n").map_err(err)?;
    fs::rename(tmp, path).map_err(err)?;
    if !quiet {
        for p in &packages {
            let previous = old["packages"]
                .as_array()
                .and_then(|a| a.iter().find(|o| o["name"] == p["name"]));
            let n = field(p, "name");
            let v = format!("{}-r{}", field(p, "version"), field(p, "revision"));
            match previous {
                None => println!("  lock  + {n} {v}"),
                Some(old) if old["version"] != p["version"] || old["revision"] != p["revision"] => {
                    println!(
                        "  lock  {n} {}-r{} -> {v}",
                        field(old, "version"),
                        field(old, "revision")
                    )
                }
                _ => {}
            }
        }
        if let Some(old) = old["packages"].as_array() {
            for p in old {
                if !packages.iter().any(|n| n["name"] == p["name"]) {
                    println!("  lock  - {}", field(p, "name"));
                }
            }
        }
    }
    for (_, c) in solution {
        if c.path.is_none() && c.meta["compat"].get(&resolver.sdk).is_none() {
            eprintln!(
                "pin: warning: {} has not been tested with SDK {} yet (declared range {})",
                c.label(),
                resolver.sdk,
                field(&c.meta, "sdk")
            );
        }
    }
    Ok(lock)
}
pub fn home() -> R<PathBuf> {
    let home = std::env::var_os("PIN_HOME")
        .map(PathBuf::from)
        .unwrap_or_else(|| {
            PathBuf::from(
                std::env::var_os(if cfg!(windows) { "USERPROFILE" } else { "HOME" })
                    .unwrap_or_default(),
            )
            .join(".pinstant")
        });
    fs::create_dir_all(&home).map_err(err)?;
    Ok(home)
}
pub fn fetch(dir: &Path, p: &Value) -> R<PathBuf> {
    let name = strval(p, "name", "");
    if !name_ok(name) {
        return Err("invalid locked library name".into());
    }
    if p["source"] == "path" {
        let path = project::abs(&dir.join(strval(p, "path", "")))?;
        if !path.is_dir() {
            return Err(format!("{name}: path {} not found", path.display()));
        }
        return Ok(path);
    }
    semver::parse(strval(p, "version", ""))?;
    if p["revision"].as_u64().is_none_or(|r| r == 0) {
        return Err("invalid locked library revision".into());
    }
    let expected = strval(p, "sha256", "");
    if expected.len() != 64 || !expected.bytes().all(|c| c.is_ascii_hexdigit()) {
        return Err("invalid locked library sha256".into());
    }
    let filename = format!(
        "{name}-{}-r{}.tar.zst",
        field(p, "version"),
        field(p, "revision")
    );
    let out = home()?
        .join("libs/src")
        .join(name)
        .join(filename.trim_end_matches(".tar.zst"));
    let stamp = out.join(".pin-sha256");
    let expected = strval(p, "sha256", "");
    if fs::read_to_string(&stamp).is_ok_and(|s| s.trim() == expected) {
        return Ok(out);
    }
    let mut archive = None;
    for candidate in [
        dir.join("pinstant-sdk/libs").join(&filename),
        out.parent().unwrap().join(&filename),
    ] {
        if candidate.is_file()
            && crate::util::sha256_file(&candidate.to_string_lossy()).map_err(err)? == expected
        {
            archive = Some(candidate);
            break;
        }
    }
    let archive = if let Some(path) = archive {
        path
    } else {
        let url = strval(p, "url", "");
        let base = p["registry"]["url"]
            .as_str()
            .map(str::to_string)
            .map(Ok)
            .unwrap_or_else(|| crate::stores::resolve(None).map(|s| s.1))?;
        let full = if url.starts_with("http://") || url.starts_with("https://") {
            url.into()
        } else {
            base.trim_end_matches('/').to_string() + url
        };
        let path = out.parent().unwrap().join(&filename);
        fs::create_dir_all(path.parent().unwrap()).map_err(err)?;
        let part = path.with_extension("zst.part");
        println!("  get   {filename}");
        let mut response = ureq::get(&full)
            .timeout(std::time::Duration::from_secs(120))
            .call()
            .map_err(|e| {
                format!("download {full} failed: {e} (offline? \"pin vendor --libs\" keeps copies)")
            })?
            .into_reader();
        std::io::copy(&mut response, &mut fs::File::create(&part).map_err(err)?).map_err(err)?;
        fs::rename(&part, &path).map_err(err)?;
        let got = crate::util::sha256_file(&path.to_string_lossy()).map_err(err)?;
        if got != expected {
            fs::remove_file(&path).map_err(err)?;
            return Err(format!(
                "{filename}: sha256 {got} != pin.lock {expected} - refusing it"
            ));
        }
        path
    };
    let temp = out.with_extension("tmp");
    if temp.exists() {
        let canonical = fs::canonicalize(&temp).map_err(err)?;
        let parent = fs::canonicalize(out.parent().unwrap()).map_err(err)?;
        if !canonical.starts_with(parent) {
            return Err("library cache path escaped its parent".into());
        }
        fs::remove_dir_all(canonical).map_err(err)?;
    }
    fs::create_dir_all(&temp).map_err(err)?;
    let decoder =
        zstd::stream::read::Decoder::new(fs::File::open(&archive).map_err(err)?).map_err(err)?;
    let mut tar = tar::Archive::new(decoder);
    let mut seen = HashSet::new();
    for entry in tar.entries().map_err(err)? {
        let mut entry = entry.map_err(err)?;
        let raw = entry.path().map_err(err)?.to_string_lossy().into_owned();
        let name = raw.strip_prefix("./").unwrap_or(&raw).trim_end_matches('/');
        if name.is_empty() {
            continue;
        }
        if !crate::package::safe_rel(name) {
            return Err(format!(
                "{}: unsafe path {}",
                archive.display(),
                crate::pyjson::str_repr(&raw)
            ));
        }
        let target = temp.join(name);
        if entry.header().entry_type().is_dir() {
            fs::create_dir_all(target).map_err(err)?;
        } else if entry.header().entry_type().is_file() {
            if !seen.insert(name.to_string()) {
                return Err("duplicate library archive path".into());
            }
            fs::create_dir_all(target.parent().unwrap()).map_err(err)?;
            std::io::copy(&mut entry, &mut fs::File::create(target).map_err(err)?).map_err(err)?;
        } else {
            return Err(format!(
                "{}: {} is not a regular file",
                archive.display(),
                crate::pyjson::str_repr(&raw)
            ));
        }
    }
    if out.exists() {
        let resolved = fs::canonicalize(&out).map_err(err)?;
        let root = fs::canonicalize(home()?.join("libs/src")).map_err(err)?;
        if !resolved.starts_with(root) {
            return Err("library output escaped source cache".into());
        }
        fs::remove_dir_all(resolved).map_err(err)?;
    }
    fs::rename(&temp, &out).map_err(err)?;
    fs::write(stamp, expected).map_err(err)?;
    Ok(out)
}
pub fn license_class(expr: &str) -> &'static str {
    let mut best = 2;
    let expr = expr.replace(['(', ')'], " ");
    for branch in regex::Regex::new(r"\s+OR\s+").unwrap().split(&expr) {
        let ids = regex::Regex::new(r"[A-Za-z0-9][A-Za-z0-9.+-]*").unwrap();
        let mut worst = None;
        for id in ids
            .find_iter(branch)
            .map(|m| m.as_str())
            .filter(|s| !["AND", "WITH"].contains(s))
        {
            let u = id.to_uppercase();
            let rank = if u.starts_with("LGPL") {
                1
            } else if u.starts_with("GPL") || u.starts_with("AGPL") {
                2
            } else {
                0
            };
            worst = Some(worst.unwrap_or(0).max(rank));
        }
        if let Some(w) = worst {
            best = best.min(w);
        }
    }
    ["permissive", "lgpl", "gpl"][best]
}
pub fn license_report(proj: &Value, deps: &[Value], strict: bool) -> R<Vec<Value>> {
    let license = strval(&proj["manifest"], "license", "");
    let gpl = regex::Regex::new(r"\b(A?GPL)-")
        .unwrap()
        .is_match(&license.to_uppercase())
        && !license.to_uppercase().starts_with("LGPL");
    let mut lgpl = vec![];
    for p in deps {
        match license_class(strval(p, "license", "")) {
            "gpl" if !gpl => {
                let msg=format!("{} {} is {}: a game that links it must be GPL-compatible (this game is \"{}\")",field(p,"name"),field(p,"version"),field(p,"license"),if license.is_empty(){"unlicensed (proprietary)"}else{license});
                if strict {
                    return Err(msg);
                }
                eprintln!("pin: warning: {msg} - \"pin package\" will refuse it");
            }
            "lgpl" if !gpl => lgpl.push(p.clone()),
            _ => {}
        }
    }
    for p in &lgpl {
        eprintln!("pin: warning: {} {} is {} (LGPL), linked statically: the package gets relink/ (your object files + link command) so users can relink it",field(p,"name"),field(p,"version"),field(p,"license"));
    }
    Ok(lgpl)
}

pub struct Built {
    pub package: Value,
    pub directory: PathBuf,
    pub meta: Value,
    pub archive: PathBuf,
    pub public_includes: Vec<PathBuf>,
    pub public_defines: Vec<String>,
}
fn feature_list(meta: &Value, features: &[String], key: &str) -> Vec<String> {
    let mut out = strings(meta, key);
    let mut features = features.to_vec();
    features.sort();
    for f in features {
        out.extend(strings(&meta["features"][&f], key));
    }
    out
}
fn sources(dir: &Path, meta: &Value, features: &[String]) -> R<Vec<PathBuf>> {
    let expand = |patterns: Vec<String>| -> R<Vec<PathBuf>> {
        let mut out = vec![];
        for pattern in patterns {
            if !crate::package::safe_rel(&pattern.replace('*', "x")) {
                return Err(format!(
                    "{}: bad source pattern {}",
                    field(meta, "name"),
                    crate::pyjson::str_repr(&pattern)
                ));
            }
            let paths = crate::build::glob_paths(dir, &pattern)?;
            if paths.is_empty() {
                return Err(format!(
                    "{}: sources \"{pattern}\" matches nothing",
                    field(meta, "name")
                ));
            }
            out.extend(paths);
        }
        Ok(out)
    };
    let exclude = strings(meta, "exclude");
    let mut out = expand(strings(meta, "sources"))?
        .into_iter()
        .filter(|p| {
            let rel = project::rel(p, Some(dir)).replace('\\', "/");
            !exclude
                .iter()
                .any(|e| glob::Pattern::new(e).is_ok_and(|p| p.matches(&rel)))
        })
        .collect::<Vec<_>>();
    let mut features = features.to_vec();
    features.sort();
    for f in features {
        out.extend(expand(strings(&meta["features"][f], "sources"))?);
    }
    let mut seen = HashSet::new();
    out.retain(|p| seen.insert(p.clone()));
    Ok(out)
}
fn header_hash() -> R<String> {
    use sha2::{Digest, Sha256};
    let sdk = project::sdk()?;
    let mut paths = crate::build::sdk_headers()?;
    paths.sort();
    let mut hash = Sha256::new();
    for path in paths {
        hash.update(
            project::rel(&path, Some(&sdk))
                .replace('\\', "/")
                .as_bytes(),
        );
        hash.update(Sha256::digest(fs::read(path).map_err(err)?));
    }
    Ok(hash.finalize().iter().map(|b| format!("{b:02x}")).collect())
}
pub fn build(
    tc: &crate::build::Toolchain,
    dir: &Path,
    proj: &Value,
    lock: &Value,
) -> R<Vec<Built>> {
    let packages: BTreeMap<String, Value> = lock["packages"]
        .as_array()
        .map(|a| a.iter().map(|p| (field(p, "name"), p.clone())).collect())
        .unwrap_or_default();
    let mut order = vec![];
    let mut seen = HashSet::new();
    fn visit(
        n: &str,
        pk: &BTreeMap<String, Value>,
        seen: &mut HashSet<String>,
        order: &mut Vec<String>,
        stack: &mut Vec<String>,
    ) -> R<()> {
        if seen.contains(n) {
            return Ok(());
        }
        if stack.iter().any(|s| s == n) {
            stack.push(n.into());
            return Err(format!("dependency cycle: {}", stack.join(" -> ")));
        }
        stack.push(n.into());
        let p = pk
            .get(n)
            .ok_or_else(|| format!("pin.lock refers to missing dependency {n}"))?;
        for d in strings(p, "dependencies") {
            visit(
                d.split_whitespace().next().unwrap_or(""),
                pk,
                seen,
                order,
                stack,
            )?;
        }
        stack.pop();
        seen.insert(n.into());
        order.push(n.into());
        Ok(())
    }
    for n in packages.keys() {
        visit(n, &packages, &mut seen, &mut order, &mut vec![])?;
    }
    let mut built: BTreeMap<String, Built> = BTreeMap::new();
    let mut hdr_hash = None;
    for n in &order {
        let mut package = packages[n].clone();
        let directory = fetch(dir, &package)?;
        let meta = load_meta(&directory)?;
        package["license"] = meta["license"].clone();
        let features = strings(&package, "features");
        let mut public = feature_list(&meta, &features, "public_include")
            .iter()
            .map(|p| directory.join(p))
            .collect::<Vec<_>>();
        let mut dep_public = vec![];
        let mut public_defines = feature_list(&meta, &features, "public_defines");
        for dependency in strings(&package, "dependencies") {
            let name = dependency.split_whitespace().next().unwrap_or("");
            let dep = built
                .get(name)
                .ok_or_else(|| format!("missing built dependency {name}"))?;
            dep_public.extend(dep.public_includes.clone());
            public_defines.extend(dep.public_defines.clone());
        }
        let extra = strings(&proj["dependencies"][n], "cflags");
        let mut flags = tc.base()?;
        flags.extend([
            "-O2".into(),
            "-DPINSTANT=1".into(),
            "-DPINSTANT_LIB=1".into(),
        ]);
        for include in feature_list(&meta, &features, "include") {
            flags.extend(["-I".into(), directory.join(include).display().to_string()]);
        }
        for include in public.iter().chain(&dep_public) {
            flags.extend(["-isystem".into(), include.display().to_string()]);
        }
        flags.extend(
            feature_list(&meta, &features, "defines")
                .into_iter()
                .chain(public_defines.clone())
                .map(|s| "-D".to_string() + &s),
        );
        flags.extend(feature_list(&meta, &features, "cflags"));
        flags.extend(extra.clone());
        let srcs = sources(&directory, &meta, &features)?;
        let (out, hdr) = if package["source"] == "path" {
            let out = dir.join("build/deps").join(n);
            let mut headers = crate::build::sdk_headers()?;
            headers.extend(crate::build::glob_paths(&directory, "**/*.h")?);
            headers.push(directory.join("lib.json"));
            for dependency in strings(&package, "dependencies") {
                headers.push(
                    built[dependency.split_whitespace().next().unwrap()]
                        .archive
                        .clone(),
                );
            }
            (out, crate::build::newest(&headers))
        } else {
            if hdr_hash.is_none() {
                hdr_hash = Some(header_hash()?);
            }
            let mut sorted = features.clone();
            sorted.sort();
            let key = crate::util::sha256_hex(
                crate::pyjson::dumps(
                    &json!([
                        package["sha256"],
                        sorted,
                        project::version()?,
                        hdr_hash.as_ref().unwrap(),
                        tc.version()?,
                        ["--target=aarch64-none-elf", "-mcpu=cortex-a72"],
                        extra
                    ]),
                    None,
                )
                .as_bytes(),
            );
            (
                home()?.join("libs/build").join(format!(
                    "{n}-{}-r{}-{}",
                    field(&package, "version"),
                    field(&package, "revision"),
                    &key[..24]
                )),
                std::time::UNIX_EPOCH,
            )
        };
        let archive = out.join(format!("lib{n}.a"));
        public.extend(dep_public);
        if package["source"] != "path" && archive.is_file() {
            built.insert(
                n.clone(),
                Built {
                    package,
                    directory,
                    meta,
                    archive,
                    public_includes: public,
                    public_defines,
                },
            );
            continue;
        }
        let mut changed = !archive.is_file();
        let mut objects = vec![];
        for source in srcs {
            let rel = project::rel(&source, Some(&directory))
                .replace(['/', '\\'], "_")
                .replace("..", "up");
            let object = out.join("obj").join(rel + ".o");
            changed |= tc.compile(
                &source,
                &object,
                &flags,
                hdr,
                strval(&meta, "cxx_std", "c++17"),
            )?;
            objects.push(object);
        }
        if changed || crate::build::newest(&objects) > crate::build::modified(&archive) {
            fs::create_dir_all(&out).map_err(err)?;
            println!(
                "  ar  lib{n}.a ({}-r{})",
                field(&package, "version"),
                field(&package, "revision")
            );
            let temp = archive.with_extension("a.tmp");
            if temp.exists() {
                fs::remove_file(&temp).map_err(err)?;
            }
            let mut args = vec!["rcs".into(), temp.display().to_string()];
            args.extend(objects.iter().map(|p| p.display().to_string()));
            tc.run(&tc.ar, &args)?;
            fs::rename(temp, &archive).map_err(err)?;
        }
        built.insert(
            n.clone(),
            Built {
                package,
                directory,
                meta,
                archive,
                public_includes: public,
                public_defines,
            },
        );
    }
    Ok(order
        .into_iter()
        .rev()
        .map(|n| built.remove(&n).unwrap())
        .collect())
}
pub fn effective_abi(proj: &mut Value, lock: &Value) {
    if let Some(minimum) = proj["build"]["abi_min_minor"].as_u64() {
        let packages = lock["packages"]
            .as_array()
            .map(Vec::as_slice)
            .unwrap_or(&[]);
        let need = packages
            .iter()
            .filter_map(|p| p["abi_min_minor"].as_u64())
            .max()
            .unwrap_or(0);
        if need > minimum {
            let who = packages
                .iter()
                .filter(|p| p["abi_min_minor"] == need)
                .map(|p| field(p, "name"))
                .collect::<Vec<_>>()
                .join(", ");
            eprintln!("pin: note: build.abi_min_minor raised {minimum} -> {need} for {who}");
            proj["build"]["abi_min_minor"] = json!(need);
        }
    }
}
fn author(a: &crate::argp::Args, verbose: bool) -> R<()> {
    let dir = project::abs(Path::new(a.get("dir").unwrap_or(".")))?;
    let sub = a.get("sub").unwrap_or("");
    if sub == "new" {
        let name = a.get("name").unwrap_or("");
        if !name_ok(name) {
            return Err("pin lib new NAME [DIR]: NAME is [a-z0-9_-]".into());
        }
        if dir.join("lib.json").exists() {
            return Err(format!("pin: {}/lib.json exists", dir.display()));
        }
        for p in ["src", "include", "test"] {
            fs::create_dir_all(dir.join(p)).map_err(err)?;
        }
        let version = project::version()?;
        let parts: Vec<_> = version.split('.').collect();
        let major = parts[0].parse::<u32>().map_err(err)?;
        let m = json!({"name":name,"version":"0.1.0","revision":1,"description":"","license":"MIT","license_files":["LICENSE"],"attribution":format!("{name}, Copyright (c) <year> <authors>"),"homepage":"","lang":"c","sdk":format!(">={}.{}, <{}.0",parts[0],parts[1],major+1),"abi_min_minor":0,"sources":["src/*.c"],"include":["src"],"public_include":["include"],"defines":[],"cflags":[],"features":{"default":[]},"dependencies":{},"tests":{"target":["test/smoke.c"]}});
        fs::write(
            dir.join("lib.json"),
            crate::pyjson::dumps(&m, Some(2)) + "\n",
        )
        .map_err(err)?;
        fs::write(
            dir.join(format!("include/{name}.h")),
            format!("#pragma once\nint {name}_answer(void);\n"),
        )
        .map_err(err)?;
        fs::write(
            dir.join(format!("src/{name}.c")),
            format!("#include <{name}.h>\nint {name}_answer(void) {{ return 42; }}\n"),
        )
        .map_err(err)?;
        fs::write(dir.join("test/smoke.c"),format!("#include <pinstant/pin.h>\n#include <{name}.h>\n\nint pin_main(int argc, char **argv)\n{{\n    (void)argc; (void)argv;\n    pin_log(\"{name}: %d\", {name}_answer());\n    return 0;\n}}\n")).map_err(err)?;
        fs::write(dir.join("LICENSE"), "(put the licence text here)\n").map_err(err)?;
        println!(
            "pin: library {name} created in {} (edit lib.json; pin lib test; pin lib package)",
            dir.display()
        );
        return Ok(());
    }
    let m = load_meta(&dir)?;
    let tc = crate::build::Toolchain::new(verbose)?;
    if sub == "package" {
        fn walk(root: &Path, dir: &Path, m: &Value, out: &mut Vec<(String, Vec<u8>)>) -> R<()> {
            let mut entries = fs::read_dir(dir)
                .map_err(err)?
                .collect::<Result<Vec<_>, _>>()
                .map_err(err)?;
            entries.sort_by_key(|e| e.file_name());
            let (dirs, files): (Vec<_>, Vec<_>) =
                entries.into_iter().partition(|e| e.path().is_dir());
            for e in files {
                let p = e.path();
                let name = e.file_name().to_string_lossy().into_owned();
                let rel = p
                    .strip_prefix(root)
                    .map_err(err)?
                    .to_string_lossy()
                    .replace('\\', "/");
                if name.starts_with('.')
                    || name.ends_with(".tar.zst")
                    || name.ends_with(".pyc")
                    || rel == "lib.json"
                    || strings(m, "package_exclude")
                        .iter()
                        .any(|s| glob::Pattern::new(s).is_ok_and(|p| p.matches(&rel)))
                {
                    continue;
                }
                if e.file_type().map_err(err)?.is_symlink() {
                    return Err(format!("library package symlink rejected: {rel}"));
                }
                out.push((rel, fs::read(p).map_err(err)?));
            }
            for e in dirs {
                let n = e.file_name().to_string_lossy().into_owned();
                if !n.starts_with('.') && !["build", "dist", "__pycache__"].contains(&n.as_str()) {
                    walk(root, &e.path(), m, out)?;
                }
            }
            Ok(())
        }
        let mut entries = vec![];
        walk(&dir, &dir, &m, &mut entries)?;
        for lf in strings(&m, "license_files") {
            if !entries.iter().any(|(p, _)| *p == lf) {
                return Err(format!("pin lib package: license file {lf} is missing"));
            }
        }
        let mut out = m.clone();
        let (major, minor) = project::abi()?;
        let clang = tc.version()?;
        let re = regex::Regex::new(r"\d+\.\d+\.\d+").unwrap();
        out["built_with"] = json!({"sdk":project::version()?.split('-').next().unwrap_or(""),"sdk_built":project::built()?,"abi":{"major":major,"minor":minor},"clang":re.find(&clang).map(|m|m.as_str()).unwrap_or(&clang),"target":"aarch64-none-elf","cpu":"cortex-a72"});

        out["files"] = json!(entries
            .iter()
            .map(|(p, b)| json!({"path":p,"size":b.len(),"sha256":crate::util::sha256_hex(b)}))
            .collect::<Vec<_>>());
        let count = entries.len();
        entries.insert(
            0,
            (
                "lib.json".into(),
                (crate::pyjson::dumps(&out, Some(2)) + "\n").into_bytes(),
            ),
        );
        fs::create_dir_all(dir.join("dist")).map_err(err)?;
        let path = dir.join("dist").join(format!(
            "{}-{}-r{}.tar.zst",
            field(&m, "name"),
            field(&m, "version"),
            field(&m, "revision")
        ));
        crate::package::archive_entries(&path, &entries)?;
        println!(
            "pin: {} ({count} files, sha256 {})",
            path.display(),
            crate::util::sha256_file(&path.to_string_lossy()).map_err(err)?
        );
        return Ok(());
    }
    let work = dir.join("build/pin-lib-test");
    fs::create_dir_all(&work).map_err(err)?;
    let mut spec = json!({"path":project::rel(&dir,Some(&work)).replace('\\',"/")});
    if m["tests"].get("features").is_some() {
        spec["features"] = m["tests"]["features"].clone();
    }
    let name = field(&m, "name");
    let sources = strings(&m["tests"], "target");
    let proj = json!({"sdk_min":project::version()?,"manifest":{"id":format!("org.pinstant.libtest.{}",name.replace('_',"-")),"title":format!("{name} test"),"version":1,"version_name":format!("{}-r{}",field(&m,"version"),field(&m,"revision")),"creator":{"id":"pinstant","name":"Pinstant"},"category":"Tools","age_rating":{"system":"PEGI","value":3},"description":format!("Link test for the {name} library."),"license":m["license"],"links":[],"media":{}},"build":{"sources":if sub=="test" {sources.iter().map(|s|dir.join(s).display().to_string()).collect::<Vec<_>>()}else{vec![]},"stack_size":m["tests"]["stack_size"].as_u64().unwrap_or(1<<20),"libs":strings(&m["tests"],"libs")},"dependencies":{name.clone():spec}});
    fs::write(work.join("pin.json"), crate::pyjson::dumps(&proj, Some(2))).map_err(err)?;
    if sub == "build" || sources.is_empty() {
        crate::build::sdk_libs(&tc, false)?;
        let lock = resolve(&work, &proj, Some(BTreeSet::new()), false, false, false)?;
        for b in build(&tc, &work, &proj, &lock)? {
            println!("pin: built {}", b.archive.display());
        }
    } else {
        project::art(&work, false)?;
        crate::build::project(&work, None, false, verbose)?;
        println!(
            "pin lib test: {name} {}-r{}: smoke program links and passes pin check",
            field(&m, "version"),
            field(&m, "revision")
        );
    }
    Ok(())
}
pub fn vendor(dir: &Path, proj: &Value) -> R<()> {
    let lock = resolve(dir, proj, None, false, false, false)?;
    let dst = dir.join("pinstant-sdk/libs");
    fs::create_dir_all(&dst).map_err(err)?;
    let mut count = 0;
    for p in lock["packages"].as_array().unwrap_or(&vec![]) {
        if p["source"] != "registry" {
            continue;
        }
        let src = fetch(dir, p)?;
        let name = format!(
            "{}-{}-r{}.tar.zst",
            field(p, "name"),
            field(p, "version"),
            field(p, "revision")
        );
        let archive = src.parent().unwrap().join(&name);
        if archive.is_file() {
            fs::copy(archive, dst.join(name)).map_err(err)?;
            count += 1;
        }
    }
    println!("pin: {count} library archive(s) copied to {} (pin build uses them offline; sha256 checked)",dst.display());
    Ok(())
}
pub fn command(cmd: &str, a: &crate::argp::Args, verbose: bool) -> R<()> {
    if cmd == "lib" {
        return author(a, verbose);
    }
    if cmd == "search" {
        let r = Registry::new()?;
        let j = crate::stores::http_json(
            &format!(
                "{}/api/v1/libs?q={}",
                r.url,
                crate::util::quote(&a.list("words").join(" "))
            ),
            r.token.as_deref(),
        )?;
        for l in j["libraries"]
            .as_array()
            .or_else(|| j["libs"].as_array())
            .unwrap_or(&vec![])
        {
            println!(
                "{:16} {:10} {:20} {}",
                field(l, "name"),
                strval(&l["latest"], "version", "-"),
                strval(l, "license", "-"),
                field(l, "description")
            );
        }
        return Ok(());
    }
    if cmd == "info" {
        let j = Registry::new()?.index(a.get("name").unwrap())?;
        println!(
            "{}: {}\n  licence {}, owner {}, {}",
            field(&j, "name"),
            field(&j, "description"),
            field(&j, "license"),
            field(&j, "owner"),
            strval(&j, "homepage", "")
        );
        for v in j["versions"].as_array().unwrap_or(&vec![]) {
            let tested = object(&v["compat"])
                .iter()
                .map(|(s, c)| format!("{s} {}", field(c, "result")))
                .collect::<Vec<_>>()
                .join(", ");
            let deps = if v["dependencies"].is_object() {
                object(&v["dependencies"])
                    .keys()
                    .cloned()
                    .collect::<Vec<_>>()
            } else {
                strings(v, "dependencies")
            }
            .join(", ");
            println!(
                "  {}-r{}{}  SDK {}  tested: {}  deps: {}",
                field(v, "version"),
                field(v, "revision"),
                if v["yanked"] == true { " (yanked)" } else { "" },
                field(v, "sdk"),
                if tested.is_empty() {
                    "not yet"
                } else {
                    &tested
                },
                if deps.is_empty() { "-" } else { &deps }
            );
        }
        return Ok(());
    }
    let dir = project::abs(Path::new(a.get("dir").unwrap_or(".")))?;
    let mut proj = project::load(&dir)?;
    let mut update = None;
    let mut force = false;
    if cmd == "add" {
        if !proj["dependencies"].is_object() {
            proj["dependencies"] = json!({});
        }
        let mut names = BTreeSet::new();
        for s in a.list("specs") {
            let (name, req) = s
                .split_once('@')
                .map(|(n, r)| (n, Some(r)))
                .unwrap_or((&s, None));
            if !name_ok(name) {
                return Err(format!(
                    "pin add: bad spec {} (name or name@range, e.g. lua@~5.4)",
                    crate::pyjson::pyrepr(&json!(s))
                ));
            }
            if let Some(req) = req {
                semver::requirement(req)?;
            }
            let mut spec = if let Some(path) = a.get("path") {
                json!({"path":path.replace('\\',"/")})
            } else {
                let req = if let Some(req) = req {
                    req.to_string()
                } else {
                    let mut r = Resolver::new(&dir, &proj, &json!({}), None)?;
                    let cs = r.candidates(name, &json!("*"))?;
                    format!(
                        "^{}",
                        cs.first()
                            .ok_or_else(|| format!(
                                "pin add: {name} has no version for SDK {}",
                                r.sdk
                            ))?
                            .meta["version"]
                            .as_str()
                            .unwrap_or("")
                    )
                };
                json!(req)
            };
            if a.get("features").is_some() || a.flag("no_default_features") {
                if spec.is_string() {
                    spec = json!({"version":spec});
                }
                if let Some(features) = a.get("features") {
                    spec["features"] = json!(features
                        .split(',')
                        .map(str::trim)
                        .filter(|s| !s.is_empty())
                        .collect::<BTreeSet<_>>());
                }
                if a.flag("no_default_features") {
                    spec["default-features"] = json!(false);
                }
            }
            println!("pin: {name} = {}", crate::pyjson::dumps(&spec, None));
            proj["dependencies"][name] = spec;
            names.insert(name.to_string());
        }
        update = Some(names);
    } else if cmd == "remove" {
        for name in a.list("names") {
            if proj["dependencies"].get(&name).is_none() {
                return Err(format!("pin remove: {name} is not a dependency (pin libs)"));
            }
            proj["dependencies"]
                .as_object_mut()
                .unwrap()
                .shift_remove(&name);
        }
        if object(&proj["dependencies"]).is_empty() {
            proj.as_object_mut().unwrap().shift_remove("dependencies");
        }
        project::save(&dir, &proj, true)?;
        force = true;
    } else if cmd == "update" {
        let old = read_lock(&dir)?;
        let names = a.list("names").into_iter().collect::<BTreeSet<_>>();
        for name in &names {
            if !old["packages"]
                .as_array()
                .unwrap_or(&vec![])
                .iter()
                .any(|p| p["name"] == *name)
            {
                return Err(format!("pin update: {name} is not in pin.lock"));
            }
        }
        update = Some(names);
    }
    let lock = resolve(&dir, &proj, update, false, cmd == "libs", force)?;
    let pk = lock["packages"].as_array().cloned().unwrap_or_default();
    if cmd == "add" {
        project::save(&dir, &proj, true)?;
        for p in &pk {
            fetch(&dir, p)?;
        }
    }
    if cmd == "update" {
        println!(
            "pin: {} librar{} locked",
            pk.len(),
            if pk.len() == 1 { "y" } else { "ies" }
        );
    }
    if cmd == "libs" {
        if pk.is_empty() {
            println!("no libraries (pin add <name>)");
            return Ok(());
        }
        if a.flag("tree") {
            fn show(n: &str, depth: usize, pk: &[Value], seen: &mut BTreeSet<String>) {
                if let Some(p) = pk.iter().find(|p| p["name"] == n) {
                    let feats = strings(p, "features");
                    println!(
                        "{}{n} {}-r{}  [{}]{}",
                        "  ".repeat(depth),
                        field(p, "version"),
                        field(p, "revision"),
                        field(p, "license"),
                        if feats.is_empty() {
                            String::new()
                        } else {
                            format!("  features: {}", feats.join(","))
                        }
                    );
                    if !seen.insert(n.into()) {
                        return;
                    }
                    for d in strings(p, "dependencies") {
                        show(
                            d.split_whitespace().next().unwrap_or(""),
                            depth + 1,
                            pk,
                            seen,
                        );
                    }
                    seen.remove(n);
                }
            }
            let roots = object(&proj["dependencies"])
                .keys()
                .cloned()
                .collect::<BTreeSet<_>>();
            for n in roots {
                show(&n, 0, &pk, &mut BTreeSet::new());
            }
        } else {
            for p in &pk {
                println!(
                    "{:16} {}-r{:<4} {:24} {}",
                    field(p, "name"),
                    field(p, "version"),
                    field(p, "revision"),
                    field(p, "license"),
                    if p["source"] == "path" {
                        strval(p, "path", "")
                    } else {
                        strval(&p["registry"], "url", "")
                    }
                );
            }
        }
    }
    if cmd == "add" || cmd == "libs" {
        license_report(&proj, &pk, false)?;
    }
    Ok(())
}
pub fn stage_licenses(proj: &Value, pkg: &Path) -> R<()> {
    let info = &proj["_libs"];
    let built = info["built"].as_array().map(Vec::as_slice).unwrap_or(&[]);
    if built.is_empty() {
        return Ok(());
    }
    let licenses = pkg.join("licenses");
    fs::create_dir_all(&licenses).map_err(err)?;
    let mut lines = vec![
        "Libraries linked into this program (pin.lock):".to_string(),
        "".into(),
    ];
    let mut order: Vec<_> = built.iter().collect();
    order.sort_by_key(|b| field(&b["p"], "name"));
    for b in order {
        let m = &b["meta"];
        let n = field(&b["p"], "name");
        let destination = licenses.join(&n);
        fs::create_dir_all(&destination).map_err(err)?;
        let dir = Path::new(strval(b, "dir", ""));
        for file in strings(m, "license_files") {
            if !crate::package::safe_rel(&file) {
                return Err(format!("{n}: unsafe licence path"));
            }
            let source = dir.join(file);
            if source.is_file() {
                fs::copy(&source, destination.join(source.file_name().unwrap())).map_err(err)?;
            }
        }
        lines.push(format!(
            "{n} {} (pinstant port r{}) - {}",
            field(&b["p"], "version"),
            field(&b["p"], "revision"),
            field(m, "license")
        ));
        lines.push(format!("    {}", strval(m, "attribution", "")));
        if nonempty(&m["homepage"]) {
            lines.push(format!("    {}", field(m, "homepage")));
        }
    }
    fs::write(licenses.join("CREDITS.txt"), lines.join("\n") + "\n").map_err(err)?;
    let lgpl = info["lgpl"].as_array().map(Vec::as_slice).unwrap_or(&[]);
    let link = &info["link"];
    if !lgpl.is_empty() && link.is_object() {
        let relink = pkg.join("relink");
        fs::create_dir_all(relink.join("obj")).map_err(err)?;
        fs::create_dir_all(relink.join("lib")).map_err(err)?;
        for object in strings(link, "objs") {
            let source = Path::new(&object);
            fs::copy(source, relink.join("obj").join(source.file_name().unwrap())).map_err(err)?;
        }
        let mut names: Vec<_> = lgpl.iter().map(|p| field(p, "name")).collect();
        names.sort();
        for b in built {
            if !names.contains(&field(&b["p"], "name")) {
                let archive = Path::new(strval(b, "archive", ""));
                fs::copy(
                    archive,
                    relink.join("lib").join(archive.file_name().unwrap()),
                )
                .map_err(err)?;
            }
        }
        fs::write(relink.join("README.txt"),format!("This program statically links LGPL code ({}).\nTo use a modified version of it, rebuild that library (its source is linked from\nlicenses/CREDITS.txt) with the same Pinstant SDK ({}) and relink:\n\n  ld.lld -pie --no-dynamic-linker -z max-page-size=4096 -z norelro --pack-dyn-relocs=none \\\n    --gc-sections --hash-style=sysv -nostdlib -T <sdk>/ldscripts/pinstant.ld -e _pin_start \\\n    -o game.elf obj/*.o --start-group <your lib*.a> lib/*.a {} --end-group {}\n\nobj/ holds this program's object files, lib/ its other libraries; the SDK libraries\n(libpin, libc, libm, ...) are in <sdk>/lib/aarch64 (MIT).\n",names.join(", "),field(link,"sdk"),strings(link,"sdk_libs").join(" "),strings(link,"ldflags").join(" "))).map_err(err)?;
    }
    Ok(())
}
