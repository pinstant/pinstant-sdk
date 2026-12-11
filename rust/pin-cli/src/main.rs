// SPDX-License-Identifier: MIT
fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    std::process::exit(pin_cli::dispatch::main("pin", &args));
}
