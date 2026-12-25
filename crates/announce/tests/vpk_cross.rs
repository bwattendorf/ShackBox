//! Cross-check: read a voice pack that the PC packer (`tools/vpk/vpk.py`)
//! wrote, proving the Rust reader and the Python writer agree on the format.
//!
//! Ignored by default (it needs a file the packer produced). The packer's
//! own test builds one and runs this:
//!
//! ```text
//! ANNOUNCE_VPK=/path/to.vpk ANNOUNCE_VPK_CLIP0=4 \
//!   cargo test -p announce --release --test vpk_cross -- --ignored
//! ```
//!
//! `ANNOUNCE_VPK` is the pack file; `ANNOUNCE_VPK_CLIP0` is the expected byte
//! length of word 0's clip.

use announce::VoicePack;
use std::fs;

#[test]
#[ignore = "needs a pack from tools/vpk/vpk.py; run via its test"]
fn reads_a_pack_from_the_packer() {
    let path = std::env::var("ANNOUNCE_VPK").expect("set ANNOUNCE_VPK");
    let want0: u32 = std::env::var("ANNOUNCE_VPK_CLIP0")
        .expect("set ANNOUNCE_VPK_CLIP0")
        .parse()
        .expect("clip0 len");
    let bytes = fs::read(&path).expect("read pack");
    let file_len = bytes.len() as u64;
    // The whole file is a valid header buffer too (the header is a prefix).
    let pack = VoicePack::parse(&bytes, file_len).expect("parse pack");
    assert!(pack.word_count() >= 40);
    let c0 = pack.clip(0).expect("word 0 clip present");
    assert_eq!(c0.len, want0, "clip 0 length");
    let start = c0.file_offset as usize;
    // The clip bytes are readable and in range.
    assert!(start + c0.len as usize <= bytes.len());
    println!(
        "read pack: {} words, {} Hz, clip0 {} bytes at {}",
        pack.word_count(),
        pack.sample_rate(),
        c0.len,
        c0.file_offset
    );
}
