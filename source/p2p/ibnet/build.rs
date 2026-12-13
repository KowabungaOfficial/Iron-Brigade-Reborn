// The functions Iron Brigade Reborn calls, exported by name: the linker that builds for 32-bit Windows here (zig's)
// does not take the export list rustc writes, so this one is given to it directly.
fn main() {
    let def = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("ibr_net.def");
    if std::env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("windows") && std::env::var("CARGO_CFG_TARGET_ENV").as_deref() == Ok("gnu") {
        println!("cargo:rustc-cdylib-link-arg={}", def.display());
    }
    println!("cargo:rerun-if-changed=ibr_net.def");
}
