//! The tool's signed manifest through the C interface the firmware links
//! (`sbx_upd_init_in` / `sbx_upd_offer_in`, shackbox_update.h). One test:
//! the C planner lives in a caller-lent work area.

mod common;
use common::*;

use core::ffi::c_void;
use shackbox_modes::update_if::{
    sbx_upd_file_info_in, sbx_upd_init_in, sbx_upd_offer_in, sbx_upd_offer_info_in,
    sbx_upd_work_done, sbx_upd_work_init, sbx_upd_work_size, SbxUpdInfo,
};
use shackbox_sign::read_public;

fn offer(work: *mut c_void, keys: &[[u8; 32]], installed_seq: u32, m: &[u8]) -> i32 {
    let flat: Vec<u8> = keys.iter().flatten().copied().collect();
    // SAFETY: `work` is an initialised work area; `flat` holds
    // keys.len() * 32 bytes and `m` m.len() bytes.
    unsafe {
        assert_eq!(
            sbx_upd_init_in(
                work,
                flat.as_ptr(),
                keys.len() as i32,
                installed_seq,
                1,
                0,
                b"IC-705".as_ptr(),
                6
            ),
            0
        );
        sbx_upd_offer_in(work, m.as_ptr(), m.len() as u32, core::ptr::null(), 0, 1000)
    }
}

#[test]
fn tool_output_through_sbx_upd() {
    let su = setup("cpath");
    let pk = read_public(&su.public).unwrap();
    let m = std::fs::read(&su.man).unwrap();

    let mut buf = vec![0u8; sbx_upd_work_size() as usize];
    let work = buf.as_mut_ptr().cast::<c_void>();
    // SAFETY: `buf` holds work_size() writable bytes owned until work_done.
    assert_eq!(unsafe { sbx_upd_work_init(work, buf.len() as u32) }, 0);

    // Newer (0) for a beta radio on release 12 (min-seq 12, seq 17).
    assert_eq!(offer(work, &[pk], 12, &m), 0);
    let mut info = SbxUpdInfo {
        seq: 0,
        min_seq: 0,
        channel: -1,
        verdict: -1,
        nfiles: 0,
        total: 0,
        label: [0; 36],
    };
    // SAFETY: a valid out pointer and work area.
    assert_eq!(unsafe { sbx_upd_offer_info_in(work, &mut info) }, 0);
    assert_eq!(
        (info.seq, info.min_seq, info.channel, info.nfiles),
        (17, 12, 1, 4)
    );
    assert_eq!(info.total, 70_001 + 5_000 + 1_234 + 99);
    assert_eq!(&info.label[..12], b"0.6.0-beta3\0");
    let mut path = [0u8; 48];
    let mut size = 0u32;
    // SAFETY: 48-byte path buffer, valid size pointer and work area.
    assert_eq!(
        unsafe { sbx_upd_file_info_in(work, 0, path.as_mut_ptr(), &mut size) },
        0
    );
    assert_eq!((&path[..15], size), (&b"IC-705/APP.BIN\0"[..], 70_001));

    // Too old (4) below min-seq; same (1) at 17.
    assert_eq!(offer(work, &[pk], 11, &m), 4);
    assert_eq!(offer(work, &[pk], 17, &m), 1);

    // A wrong key: -22, also with the right key absent from four others.
    let others: Vec<[u8; 32]> = (0..4)
        .map(|_| shackbox_sign::Secret::random().unwrap().public().unwrap())
        .collect();
    assert_eq!(offer(work, &others[..1], 12, &m), -22);
    assert_eq!(offer(work, &others, 12, &m), -22);
    assert_eq!(offer(work, &[others[0], others[1], pk], 12, &m), 0);

    // Every changed byte refused by the C path too.
    for i in 0..m.len() {
        let mut b = m.clone();
        b[i] ^= 0x01;
        assert!(
            offer(work, &[pk], 12, &b) < 0,
            "byte {i} accepted by sbx_upd_offer_in"
        );
    }

    // SAFETY: the work area was initialised above and is used by one task.
    unsafe { sbx_upd_work_done(work) };
}
