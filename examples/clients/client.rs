// SPDX-License-Identifier: AGPL-3.0-only
use std::io::{self, Write};
use std::process::{Command, Stdio};

fn main() -> io::Result<()> {
    let mut child = Command::new(std::env::args_os().nth(1).expect("path to mangapr"))
        .args(["run", "-"])
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()?;
    // Taking and dropping stdin delivers EOF. The CLI reads exactly one JSON value.
    child.stdin.take().unwrap().write_all(
        br#"{"command":"plan","pages":16,"imposition":"signature","detail":"first","sheet":2}"#,
    )?;
    let response = child.wait_with_output()?;
    // Forward the entire UTF-8 envelope to the UI (including errors).
    io::stdout().write_all(&response.stdout)?;
    if !response.status.success() {
        std::process::exit(response.status.code().unwrap_or(4));
    }
    Ok(())
}
