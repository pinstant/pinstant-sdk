// SPDX-License-Identifier: MIT
//! Publisher-side named stores. Tokens stay in the user's config directory.
use crate::{
    argp::Args,
    project::{err, strval, R},
};
use serde_json::{json, Value};
use std::{fs, io::Read, path::PathBuf, time::Duration};
pub fn path() -> PathBuf {
    let base = if cfg!(windows) {
        std::env::var_os("APPDATA")
    } else {
        None
    }
    .or_else(|| std::env::var_os("XDG_CONFIG_HOME"))
    .map(PathBuf::from)
    .unwrap_or_else(|| {
        PathBuf::from(
            std::env::var_os(if cfg!(windows) { "USERPROFILE" } else { "HOME" })
                .unwrap_or_default(),
        )
        .join(".config")
    });
    base.join("pinstant").join("stores.json")
}
pub fn load() -> Value {
    let mut cfg: Value = fs::read(path())
        .ok()
        .and_then(|b| serde_json::from_slice(&b).ok())
        .filter(Value::is_object)
        .unwrap_or(json!({}));
    if !cfg["stores"].is_object() {
        cfg["stores"] = json!({});
    }
    if cfg["stores"].get("pinstant").is_none() {
        cfg["stores"]["pinstant"] = json!({"url":crate::publish::PUBLIC});
    }
    if cfg["stores"].get("public").is_some_and(|st| {
        strval(st, "url", "").trim_end_matches('/') == crate::publish::PUBLIC
            && !crate::pyjson::truthy(st.get("token"))
    }) {
        cfg["stores"]
            .as_object_mut()
            .unwrap()
            .shift_remove("public");
    }
    if cfg.get("default").is_none() {
        cfg["default"] = json!("pinstant");
    }
    cfg
}
pub fn save(cfg: &Value) -> R<()> {
    let path = path();
    fs::create_dir_all(path.parent().unwrap()).map_err(err)?;
    let temp = path.with_extension("json.tmp");
    fs::write(&temp, crate::pyjson::dumps(cfg, Some(2)) + "\n").map_err(err)?;
    fs::rename(&temp, &path).map_err(err)?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        fs::set_permissions(&path, fs::Permissions::from_mode(0o600)).map_err(err)?;
    }
    Ok(())
}
pub fn resolve(name: Option<&str>) -> R<(String, String, Option<String>)> {
    let cfg = load();
    let mut key = name
        .unwrap_or(strval(&cfg, "default", "pinstant"))
        .to_string();
    if cfg["stores"].get(&key).is_none() {
        key = match key.as_str() {
            "public" => "pinstant".into(),
            _ => key,
        };
    }
    if let Some(st) = cfg["stores"].get(&key) {
        return Ok((
            key,
            strval(st, "url", "").trim_end_matches('/').into(),
            st["token"].as_str().map(str::to_string),
        ));
    }
    if key.starts_with("http://") || key.starts_with("https://") {
        for (n, st) in cfg["stores"].as_object().unwrap() {
            if strval(st, "url", "").trim_end_matches('/') == key.trim_end_matches('/') {
                return Ok((
                    n.clone(),
                    key.trim_end_matches('/').into(),
                    st["token"].as_str().map(str::to_string),
                ));
            }
        }
        return Ok((key.clone(), key.trim_end_matches('/').into(), None));
    }
    Err(format!(
        "--store {key}: unknown store (pin stores list; pin stores add NAME URL)"
    ))
}
pub fn http_json(url: &str, token: Option<&str>) -> R<Value> {
    let mut req = ureq::AgentBuilder::new()
        .timeout(Duration::from_secs(30))
        .redirects(0)
        .build()
        .get(url)
        .set("Accept", "application/json");
    if let Some(token) = token {
        req = req.set("Authorization", &format!("Bearer {token}"));
    }
    let (status, response) = match req.call() {
        Ok(r) => (r.status(), r),
        Err(ureq::Error::Status(s, r)) => (s, r),
        Err(e) => return Err(e.to_string()),
    };
    let mut bytes = vec![];
    response
        .into_reader()
        .read_to_end(&mut bytes)
        .map_err(err)?;
    let mut data: Value = serde_json::from_slice(&bytes)
        .unwrap_or_else(|_| json!({"error":String::from_utf8_lossy(&bytes)}));
    if status >= 400 {
        if !data.is_object() {
            data = json!({"error":data});
        }
        data["_status"] = json!(status);
    }
    Ok(data)
}
pub fn identity(url: &str) -> Option<Value> {
    http_json(
        &(url.trim_end_matches('/').to_string() + "/api/v1/store"),
        None,
    )
    .ok()
    .filter(|v| v.get("_status").is_none())
}
pub fn run(a: &Args) -> R<()> {
    let mut cfg = load();
    let action = a.get("action").unwrap_or("list");
    let name = a.get("name").unwrap_or("pinstant");
    if action == "list" {
        let mut entries: Vec<_> = cfg["stores"].as_object().unwrap().iter().collect();
        entries.sort_by_key(|(n, _)| *n);
        for (n, st) in entries {
            println!(
                "{} {n:14} {:40} {:24} ({})",
                if cfg["default"] == *n { "*" } else { " " },
                strval(st, "url", ""),
                strval(st, "title", ""),
                if crate::pyjson::truthy(st.get("token")) {
                    "token"
                } else {
                    "no token"
                }
            );
        }
        println!(
            "(* = default for pin publish; config: {})",
            path().display()
        );
        return Ok(());
    }
    if action == "info" || action == "add" {
        let url = if action == "add" {
            a.get("url").ok_or("pin stores add NAME URL")?.to_string()
        } else {
            resolve(Some(name))?.1
        };
        let identity = identity(&url);
        if let Some(ident) = &identity {
            for k in [
                "name",
                "store_id",
                "url",
                "operator",
                "description",
                "api_version",
                "terms_url",
                "features",
            ] {
                if let Some(v) = ident.get(k) {
                    println!("  {k:12} {}", crate::pyjson::pystr(v));
                }
            }
        } else {
            println!("  {url}: no store identity (GET /api/v1/store failed)");
        }
        if action == "info" {
            return Ok(());
        }
        if identity.is_none() && !a.flag("force") {
            return Err(
                "not adding a store whose identity cannot be fetched (use --force to add anyway)"
                    .into(),
            );
        }
        if cfg["stores"].get(name).is_some() && !a.flag("force") {
            return Err(format!(
                "store \"{name}\" exists (pin stores remove {name}, or --force)"
            ));
        }
        cfg["stores"][name] = json!({"url":url.trim_end_matches('/'),"store_id":identity.as_ref().map(|v|strval(v,"store_id","")).unwrap_or(""),"title":identity.as_ref().map(|v|strval(v,"name","")).unwrap_or("")});
        save(&cfg)?;
        println!("pin: added store \"{name}\". Games published there are not reviewed by the default store; sign in with: pin stores login {name} --token <TOKEN>");
        return Ok(());
    }
    if cfg["stores"].get(name).is_none() {
        return Err(format!("unknown store \"{name}\" (pin stores list)"));
    }
    match action {
        "remove" => {
            if name == "pinstant" {
                return Err("the default Pinstant store cannot be removed (pick another default with pin stores default)".into());
            }
            cfg["stores"].as_object_mut().unwrap().shift_remove(name);
            if cfg["default"] == name {
                cfg["default"] = json!("pinstant");
            }
        }
        "default" => cfg["default"] = json!(name),
        "login" => {
            let token = a.get("token").ok_or(
                "pin stores login NAME --token <TOKEN> (create a token on that store's web UI)",
            )?;
            cfg["stores"][name]["token"] = json!(token);
        }
        "logout" => {
            cfg["stores"][name]
                .as_object_mut()
                .unwrap()
                .shift_remove("token");
        }
        _ => return Err(format!("unknown stores action {action}")),
    }
    save(&cfg)?;
    println!("pin: stores: {action} {name}: done");
    Ok(())
}
