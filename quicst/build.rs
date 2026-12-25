fn main() {
    println!("cargo:rerun-if-changed=build.rs");
    // Name a macOS dylib by @rpath, not by the directory cargo built it in.
    if std::env::var("CARGO_CFG_TARGET_VENDOR").as_deref() == Ok("apple") {
        println!("cargo:rustc-cdylib-link-arg=-Wl,-install_name,@rpath/libquicst.dylib");
    }
}
