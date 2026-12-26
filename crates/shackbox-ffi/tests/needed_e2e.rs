//! The award-rules C interface end to end: classify a contact, fold it into
//! a lent store, read status and evaluate, save and load, read an
//! AWARDS.TXT on-mask, and fetch a reason's English text.

use core::ffi::{c_char, c_void};
use shackbox_modes::awards_if::SbxAwardQso;
use shackbox_modes::needed_if::*;

const USA: u16 = 291;
const GERMANY: u16 = 230;

fn qso(call: &str, band: &str, mode: &str) -> (SbxAwardQso, Vec<Vec<u8>>) {
    // keep the C strings alive in the returned vec
    let mut keep: Vec<Vec<u8>> = Vec::new();
    let mut cstr = |s: &str| -> *const c_char {
        let mut v = s.as_bytes().to_vec();
        v.push(0);
        let p = v.as_ptr() as *const c_char;
        keep.push(v);
        p
    };
    let q = SbxAwardQso {
        call: cstr(call),
        date: 20261102,
        time: 120000,
        freq_hz: 0,
        band: cstr(band),
        mode: cstr(mode),
        grid: cstr(""),
        state: cstr(""),
        iota: cstr(""),
        pota: cstr(""),
        my_pota: cstr(""),
        sota: cstr(""),
        my_sota: cstr(""),
        vucc: cstr(""),
        prop: cstr(""),
        id: 0,
        dxcc: 0,
        cqz: 0,
        ituz: 0,
        qsl: 2, // LoTW
    };
    (q, keep)
}

fn contact(q: SbxAwardQso) -> SbxNeededContact {
    SbxNeededContact {
        qso: q,
        cross_band: 0,
        cross_mode: 0,
        here_lat_e6: 0,
        here_lon_e6: 0,
        here_known: 0,
        home_lat_e6: 0,
        home_lon_e6: 0,
        home_known: 0,
        cont: [0; 3],
    }
}

// award indices (must match the Rust enum order)
const DXCC_MIXED: u32 = 0;
const DXCC_PHONE: u32 = 2;
const WAS_MIXED: u32 = 7;

#[test]
fn classify_counts_and_reasons() {
    let (mut q, _keep) = qso("DL1ABC", "20M", "SSB");
    q.dxcc = GERMANY;
    let c = contact(q);
    // counts for DXCC Mixed and Phone
    assert_eq!(unsafe { sbx_needed_classify(&c, DXCC_MIXED, 0) }, 0);
    assert_eq!(unsafe { sbx_needed_classify(&c, DXCC_PHONE, 0) }, 0);
    // a German contact is not a US state: WAS does not count
    assert_ne!(unsafe { sbx_needed_classify(&c, WAS_MIXED, 0) }, 0);

    // a repeater contact: reason "via repeater"
    let (mut q2, _k2) = qso("W1ABC", "2M", "FM");
    q2.dxcc = USA;
    let mut c2 = contact(q2);
    c2.qso.prop = b"RPT\0".as_ptr() as *const c_char;
    let code = unsafe { sbx_needed_classify(&c2, DXCC_PHONE, 0) };
    assert_ne!(code, 0);
    let mut buf = [0u8; 64];
    let n = unsafe { sbx_needed_reason_text(code as u32, buf.as_mut_ptr(), buf.len() as u32) };
    assert!(n > 0);
    let txt = core::str::from_utf8(&buf[..n as usize]).unwrap();
    assert!(txt.contains("repeater"), "got {txt:?}");
}

#[test]
fn store_add_status_evaluate_save_load() {
    let size = sbx_needed_work_size();
    let mut mem = vec![0u8; size as usize];
    let w = mem.as_mut_ptr() as *mut c_void;
    assert_eq!(unsafe { sbx_needed_work_init(w, size) }, 0);

    let (mut q, _keep) = qso("K1ABC", "20M", "FT8");
    q.dxcc = USA;
    q.state = b"CA\0".as_ptr() as *const c_char;
    let c = contact(q);

    // before adding: status for DXCC Mixed is "new" (1)
    assert_eq!(unsafe { sbx_needed_status(w, &c, DXCC_MIXED) }, 1);
    assert_eq!(unsafe { sbx_needed_add(w, &c) }, 0);
    // after adding, same band+mode is confirmed (6)
    assert_eq!(unsafe { sbx_needed_status(w, &c, DXCC_MIXED) }, 6);

    sbx_needed_set_log_id_wrap(w, 5);

    // evaluate with DXCC + WAS on: an already-worked contact flags nothing new
    let on = (1u32 << DXCC_MIXED) | (1u32 << WAS_MIXED);
    let (mut flag, mut more, mut maybe) = (99u32, 99u32, 99u32);
    let rc = unsafe {
        sbx_needed_evaluate(
            w,
            &c,
            on,
            1,
            core::ptr::null(),
            0,
            &mut flag,
            &mut more,
            &mut maybe,
        )
    };
    assert_eq!(rc, 0);
    assert_eq!(flag, SBX_FLAG_NONE);

    // save then load into a fresh area; the log id survives
    let cap = sbx_needed_max_bytes();
    let mut out = vec![0u8; cap as usize];
    let n = unsafe { sbx_needed_save(w, out.as_mut_ptr(), cap) };
    assert!(n > 0);

    let mut mem2 = vec![0u8; size as usize];
    let w2 = mem2.as_mut_ptr() as *mut c_void;
    assert_eq!(unsafe { sbx_needed_work_init(w2, size) }, 0);
    assert_eq!(unsafe { sbx_needed_load(w2, out.as_ptr(), n as u32) }, 1);
    assert_eq!(unsafe { sbx_needed_log_id(w2) }, 5);
    // the loaded store has the same status
    assert_eq!(unsafe { sbx_needed_status(w2, &c, DXCC_MIXED) }, 6);

    // a corrupted buffer is refused
    out[25] ^= 0xFF;
    assert_eq!(unsafe { sbx_needed_load(w2, out.as_ptr(), n as u32) }, 0);

    unsafe { sbx_needed_work_done(w) };
    unsafe { sbx_needed_work_done(w2) };
}

fn sbx_needed_set_log_id_wrap(w: *mut c_void, id: u32) {
    unsafe { sbx_needed_set_log_id(w, id) }
}

#[test]
fn read_awards_mask() {
    let text = b"DXCC ON MIXED\nWAS ON\n";
    let mask = unsafe { sbx_needed_read_awards(text.as_ptr(), text.len() as u32) };
    assert!(mask & (1 << DXCC_MIXED) != 0);
    assert!(mask & (1 << WAS_MIXED) != 0);
    assert!(mask & (1 << DXCC_PHONE) == 0);
}

#[test]
fn award_count_and_checked() {
    assert_eq!(sbx_needed_award_count(), 32);
    assert_eq!(sbx_needed_award_checked(DXCC_MIXED), 1);
    // WAZ (index 23) is a strict, not-checked default
    assert_eq!(sbx_needed_award_checked(23), 0);
    assert_eq!(sbx_needed_award_checked(999), -1);
}

#[test]
fn bad_work_area_is_refused() {
    let c = contact(qso("K1ABC", "20M", "FT8").0);
    let bad = core::ptr::null_mut::<c_void>();
    assert_eq!(unsafe { sbx_needed_add(bad, &c) }, -9);
    assert_eq!(unsafe { sbx_needed_status(bad, &c, DXCC_MIXED) }, -9);
}

#[test]
fn a_continent_reaches_wac() {
    const WAC_CW: u32 = 19;
    let size = sbx_needed_work_size();
    let mut mem = vec![0u8; size as usize];
    let w = mem.as_mut_ptr() as *mut c_void;
    assert_eq!(unsafe { sbx_needed_work_init(w, size) }, 0);
    let (q, _keep) = qso("DL1ABC", "20M", "CW");
    let mut c = contact(q);
    // not known: WAC can say nothing about it
    assert_ne!(unsafe { sbx_needed_classify(&c, WAC_CW, 0) }, 0);
    c.cont = [b'e' as c_char, b'u' as c_char, 0];
    assert_eq!(unsafe { sbx_needed_classify(&c, WAC_CW, 0) }, 0);
    assert_eq!(unsafe { sbx_needed_status(w, &c, WAC_CW) }, 1);
    assert_eq!(unsafe { sbx_needed_add(w, &c) }, 0);
    assert_eq!(unsafe { sbx_needed_status(w, &c, WAC_CW) }, 6);
    c.cont = [b'A' as c_char, b'S' as c_char, 0];
    assert_eq!(unsafe { sbx_needed_status(w, &c, WAC_CW) }, 1);
    unsafe { sbx_needed_work_done(w) };
}
