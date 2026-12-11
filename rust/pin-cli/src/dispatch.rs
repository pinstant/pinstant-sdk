// SPDX-License-Identifier: MIT
//! Explicit one-release Python fallback; the SDK launchers are unchanged.
pub fn python(tool: &str, args: &[String]) -> i32 {
    let sdk = match crate::project::sdk() {
        Ok(s) => s,
        Err(e) => {
            eprintln!("pin: {e}");
            return 1;
        }
    };
    let script = match tool {
        "ctl" => "tools/pinctl/pinctl.py",
        "pub" => "tools/pinpub/pinpub.py",
        "pkg" => "tools/pinpkg/pinpkg.py",
        "bootdrive" => "tools/mkbootdrive/mkbootdrive.py",
        "abi-check" => "tools/abi-check/abi_check.py",
        "cabundle" => "tools/mkcabundle.py",
        _ => "tools/pin.py",
    };
    let py = std::env::var("PIN_PYTHON").unwrap_or_else(|_| {
        if cfg!(windows) {
            "python".into()
        } else {
            "python3".into()
        }
    });
    match std::process::Command::new(&py)
        .arg(sdk.join(script))
        .args(args)
        .status()
    {
        Ok(s) => s.code().unwrap_or(1),
        Err(e) => {
            eprintln!("pin: cannot run {script} with {py}: {e}");
            1
        }
    }
}
pub fn main(tool: &str, args: &[String]) -> i32 {
    if std::env::var("PIN_REQUIRE_NATIVE").as_deref() == Ok("1")
        && std::env::var("PIN_PY").as_deref() == Ok("1")
    {
        eprintln!("pin: PIN_REQUIRE_NATIVE=1 conflicts with PIN_PY=1");
        return 2;
    }
    if std::env::var("PIN_PY").as_deref() == Ok("1") {
        if tool == "pin" {
            if let Some(sub) = args.first() {
                if ["ctl", "pub", "pkg", "bootdrive", "abi-check", "cabundle"]
                    .contains(&sub.as_str())
                {
                    return python(sub, &args[1..]);
                }
            }
        }
        return python(tool, args);
    }
    if tool == "ctl" {
        return crate::ctl::main(args);
    }
    if tool == "pub" {
        return crate::publish::main(args);
    }
    if let Some(sub) = args.first() {
        match sub.as_str() {
            "ctl" => return crate::ctl::main(&args[1..]),
            "pub" => return crate::publish::main(&args[1..]),
            "pkg" => return crate::package::main(&args[1..]),
            "bootdrive" => return crate::bootdrive::main(&args[1..]),
            "abi-check" => return crate::abi::main(&args[1..]),
            "cabundle" => return crate::cabundle::main(&args[1..]),
            "publish" => return crate::project::publish(&args[1..]),
            _ => {}
        }
    }
    let start = args
        .iter()
        .take_while(|s| s.as_str() == "-v" || s.as_str() == "--verbose")
        .count();
    if args.get(start).map(String::as_str) == Some("publish") {
        return crate::project::publish(&args[start + 1..]);
    }
    crate::project::try_main(args).unwrap_or(2)
}
