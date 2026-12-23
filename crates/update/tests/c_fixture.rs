#![allow(clippy::unwrap_used, clippy::indexing_slicing)]
//! The fixture for the C host test (crates/shackbox-ffi/c/test_update.c):
//! a release signed with the TEST ONLY key. The committed file must equal
//! what this makes; `UPDATE_FIXTURE_WRITE=1` rewrites it.

mod common;
use common::*;

fn carray(name: &str, b: &[u8]) -> String {
    let mut s = format!("static const uint8_t {name}[{}] = {{", b.len());
    for (i, x) in b.iter().enumerate() {
        if i % 16 == 0 {
            s += "\n   ";
        }
        s += &format!(" 0x{x:02x},");
    }
    s + "\n};\n"
}

fn fixture() -> String {
    let r = release(2, &["IC-705/APP.BIN", "IC-705/APPS/XARA.BIN"]);
    let m = manifest(2, &r);
    let mut s = String::from(
        "/* Made by crates/update/tests/c_fixture.rs: do not edit. Signed with the\n * TEST ONLY key (public text; never a release key). */\n",
    );
    s += &carray("TEST_PK", &test_pk());
    s += &carray("MANIFEST", &m);
    for (i, d) in r.values().enumerate() {
        s += &carray(&format!("FILE{i}"), d);
    }
    s
}

#[test]
fn c_fixture_is_current() {
    let path = concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../shackbox-ffi/c/test_update_fixture.h"
    );
    let want = fixture();
    if std::env::var_os("UPDATE_FIXTURE_WRITE").is_some() {
        std::fs::write(path, &want).unwrap();
    }
    assert_eq!(
        std::fs::read_to_string(path).unwrap(),
        want,
        "run with UPDATE_FIXTURE_WRITE=1"
    );
}
