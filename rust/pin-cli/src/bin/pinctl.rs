// SPDX-License-Identifier: MIT
//! pinctl = pin ctl (the same command lines as tools/pinctl/pinctl.py).
fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    std::process::exit(pin_cli::dispatch::main("ctl", &args));
}
