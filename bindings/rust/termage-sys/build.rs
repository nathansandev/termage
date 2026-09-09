//! Build script for `termage-sys`.
//!
//! Default (`static` feature): compile the in-tree C sources and vendored
//! codecs the same way `CMakeLists.txt` does. The `dist/termage.c`
//! amalgamation is *not* used — it omits vendor codec sources (miniz, JPEG,
//! libwebp). Paths are resolved relative to the repository root
//! (`bindings/rust/termage-sys` → `../../..`).

use std::env;
use std::path::{Path, PathBuf};

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let root = manifest_dir
        .join("../../..")
        .canonicalize()
        .expect("termage-sys: cannot resolve repository root from bindings/rust/termage-sys");

    println!("cargo:rerun-if-changed={}", root.join("include").display());
    println!("cargo:rerun-if-changed={}", root.join("src").display());
    println!("cargo:rerun-if-changed={}", root.join("vendor").display());
    println!("cargo:rerun-if-changed={}", root.join("CMakeLists.txt").display());

    if env::var_os("CARGO_FEATURE_STATIC").is_none() {
        println!("cargo:rustc-link-lib=termage");
        if let Ok(dir) = env::var("TERMAGE_LIB_DIR") {
            println!("cargo:rustc-link-search=native={dir}");
        }
        return;
    }

    let include = root.join("include");
    let src = root.join("src");
    let vendor_miniz = root.join("vendor/miniz");
    let vendor_jpeg = root.join("vendor/jpeg");
    let vendor_webp = root.join("vendor/webp");

    let mut core = cc::Build::new();
    core.std("c17")
        .include(&include)
        .include(&src)
        .include(src.join("core"))
        .include(src.join("backends"))
        .include(src.join("codec"))
        .include(src.join("detect"))
        .include(src.join("passthrough"))
        .include(&vendor_miniz)
        .include(&vendor_jpeg)
        .include(&vendor_webp)
        .flag_if_supported("-Wall")
        .flag_if_supported("-Wextra")
        .flag_if_supported("-Wno-unused-parameter");

    let mut src_files = collect_c_files(&src);
    src_files.sort();
    assert!(
        !src_files.is_empty(),
        "termage-sys: no C sources under {}",
        src.display()
    );
    for f in &src_files {
        println!("cargo:rerun-if-changed={}", f.display());
        core.file(f);
    }
    core.compile("termage_core");

    // Vendor codecs: relaxed warnings (matches CMake set_source_files_properties).
    let mut vendor_misc = cc::Build::new();
    vendor_misc
        .std("c17")
        .include(&include)
        .include(&src)
        .include(src.join("core"))
        .include(&vendor_miniz)
        .include(&vendor_jpeg)
        .include(&vendor_webp)
        .warnings(false)
        .file(vendor_miniz.join("miniz.c"))
        .file(vendor_jpeg.join("stb_image_impl.c"));
    println!(
        "cargo:rerun-if-changed={}",
        vendor_miniz.join("miniz.c").display()
    );
    println!(
        "cargo:rerun-if-changed={}",
        vendor_jpeg.join("stb_image_impl.c").display()
    );
    vendor_misc.compile("termage_vendor_misc");

    // libwebp decode/demux subset — HAVE_CONFIG_H so config.h disables SIMD/threads.
    let webp_sources: &[&str] = &[
        "src/dec/alpha_dec.c",
        "src/dec/buffer_dec.c",
        "src/dec/frame_dec.c",
        "src/dec/idec_dec.c",
        "src/dec/io_dec.c",
        "src/dec/quant_dec.c",
        "src/dec/tree_dec.c",
        "src/dec/vp8_dec.c",
        "src/dec/vp8l_dec.c",
        "src/dec/webp_dec.c",
        "src/dsp/alpha_processing.c",
        "src/dsp/cpu.c",
        "src/dsp/dec.c",
        "src/dsp/dec_clip_tables.c",
        "src/dsp/filters.c",
        "src/dsp/lossless.c",
        "src/dsp/rescaler.c",
        "src/dsp/upsampling.c",
        "src/dsp/yuv.c",
        "src/utils/bit_reader_utils.c",
        "src/utils/color_cache_utils.c",
        "src/utils/filters_utils.c",
        "src/utils/huffman_utils.c",
        "src/utils/palette.c",
        "src/utils/quant_levels_dec_utils.c",
        "src/utils/random_utils.c",
        "src/utils/rescaler_utils.c",
        "src/utils/thread_utils.c",
        "src/utils/utils.c",
        "src/demux/anim_decode.c",
        "src/demux/demux.c",
    ];

    let mut webp = cc::Build::new();
    webp.std("c17")
        .include(&include)
        .include(&src)
        .include(&vendor_webp)
        .define("HAVE_CONFIG_H", None)
        .warnings(false);
    for rel in webp_sources {
        let path = vendor_webp.join(rel);
        println!("cargo:rerun-if-changed={}", path.display());
        webp.file(&path);
    }
    webp.compile("termage_webp");

    // libwebp / math helpers.
    println!("cargo:rustc-link-lib=m");
}

fn collect_c_files(dir: &Path) -> Vec<PathBuf> {
    let mut out = Vec::new();
    let entries = match std::fs::read_dir(dir) {
        Ok(e) => e,
        Err(_) => return out,
    };
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            out.extend(collect_c_files(&path));
        } else if path.extension().and_then(|e| e.to_str()) == Some("c") {
            out.push(path);
        }
    }
    out
}
