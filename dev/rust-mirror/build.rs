use std::{env, path::PathBuf, process::Command};

fn main() {
    // Compile the same manifest and four tray icons as the C++ build.
    for file in [
        "BrightWheel.rc",
        "BrightWheel.manifest",
        "sun0.ico",
        "sun1.ico",
        "sun2.ico",
        "sun3.ico",
    ] {
        println!("cargo:rerun-if-changed=../{file}");
    }
    let object = PathBuf::from(env::var_os("OUT_DIR").unwrap()).join("brightwheel-resources.o");
    let status = Command::new("windres")
        .current_dir("..")
        .args([
            "--target",
            "pe-x86-64",
            "--input",
            "BrightWheel.rc",
            "--output",
        ])
        .arg(&object)
        .status()
        .expect("install MinGW-w64 binutils and put windres on PATH");
    assert!(status.success(), "could not compile BrightWheel resources");
    println!("cargo:rustc-link-arg={}", object.display());
}
