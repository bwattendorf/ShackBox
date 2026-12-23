//! The C entry points that take bytes from the air or the card, called the
//! way the firmware calls them but with random contents and with the odd
//! arguments C can pass: NULL, a zero or negative length, a short output
//! buffer. The library keeps some state in statics (and the rest in memory
//! lent once here), so everything runs in one test, one call at a time.
#![allow(clippy::unwrap_used, clippy::undocumented_unsafe_blocks)]

use core::ffi::{c_char, c_int, c_void};
use shackbox_modes::*;
use std::ptr::{null, null_mut};

unsafe extern "C" fn emit(_ctx: *mut c_void, p: *const u8, n: c_int) {
    // what the library hands back must be a readable buffer of that length
    if !p.is_null() && n > 0 {
        let s = unsafe { core::slice::from_raw_parts(p, n as usize) };
        std::hint::black_box(s.iter().map(|&b| u32::from(b)).sum::<u32>());
    }
}

/// The lengths C could pass for a buffer of `len` bytes: right, zero,
/// negative, and NULL with a length.
fn lens(len: usize) -> [(bool, c_int); 4] {
    [
        (true, len as c_int),
        (true, 0),
        (true, -1),
        (false, len as c_int),
    ]
}

/// Lent work memory for a library page that keeps its state in memory the
/// caller lends (`sbx_*_work_size` / `_work_init`), made at an odd address
/// as a heap may give, kept for the whole test (one call at a time, like
/// the statics it replaced). Its address, so the fuzz closure can be `Send`.
fn lent(size: u32, init: unsafe extern "C" fn(*mut c_void, u32) -> c_int) -> usize {
    let m: &'static mut [u8] = Box::leak(vec![0u8; size as usize + 1].into_boxed_slice());
    let p = m[1..].as_mut_ptr();
    assert_eq!(unsafe { init(p.cast(), size) }, 0);
    p as usize
}

#[test]
fn byte_entry_points() {
    let wx = lent(weather_if::sbx_wx_work_size(), weather_if::sbx_wx_work_init);
    let mac = lent(
        macro_if::sbx_macro_work_size(),
        macro_if::sbx_macro_work_init,
    );
    let pre = lent(
        preset_if::sbx_preset_work_size(),
        preset_if::sbx_preset_work_init,
    );
    // the Morse trainer reaches its lent area through a pointer kept at init
    lent(
        morse_if::sbx_morse_work_size(),
        morse_if::sbx_morse_work_init,
    );
    // so does the AX.25 switch
    lent(axsw_if::sbx_axsw_work_size(), axsw_if::sbx_axsw_work_init);
    let seeds: Vec<&[u8]> = vec![
        b"<CALL:5>K1ABC <QSO_DATE:8>20261216 <TIME_ON:6>010203 <FREQ:9>14.074000 <MODE:3>FT8 <EOR>",
        b"POTA 20m CW;14062000;CW;2;POTA;wpm=20;pitch=600",
        b"146.940,-0.600,100.0,FM,TEST1,Hilltop,42.3601,-71.0589",
        b"ISS\n1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927\n2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537\n",
        b"$GPRMC,101530,A,1000.500,N,04000.250,W,012.5,090.0,201226,,,A*00\r\n",
        b"\xFE\xFE\xA4\xE0\x03\xFD\xFE\xFE\xA4\xE0\x1A\xD0\xFD",
        b"<QRZDatabase><Session><Key>abc</Key></Session><Callsign><call>W1BAW</call></Callsign></QRZDatabase>",
        b"W1BAW-10 FN42aa 145010 1200 PKT\r\n",
        b"F1=CQ DE {MYCALL} K\n",
    ];
    fuzzkit::bytes("ffi_bytes", 30_000, &seeds, 4000, move |b| unsafe {
        for (ptr, n) in lens(b.len()) {
            let p = if ptr { b.as_ptr() } else { null() };
            let c = p as *const c_char;
            let u = n.max(0) as u32;
            log_if::sbx_log_load(p, if ptr { u } else { 5 });
            preset_if::sbx_preset_line_in(pre as *mut c_void, c, n);
            rptdir_if::sbx_rptdir_line(c, n);
            sat_if::sbx_sat_load(c, if ptr { u } else { 5 });
            dstar_if::sbx_dstar_list_line(c, n);
            vara_rx_if::sbx_vara_rx_seeds_load(p, if ptr { u } else { 18 });
            weather_if::sbx_wx_cache_load_in(wx as *mut c_void, p, if ptr { u } else { 10 });
            morse_if::sbx_morse_settings_load(p, n);
            morse_if::sbx_morse_snaps_load(p, n);
            morse_if::sbx_morse_progress_load(p, n);
            civ_if::sbx_civ_push(p, n);
            let mut out = [0u8; 64];
            while civ_if::sbx_civ_read(out.as_mut_ptr(), out.len() as c_int) > 0 {}
            civ_if::sbx_civ_read(null_mut(), 10);
            civ_if::sbx_civ_forbidden(c_int::from(b.first().copied().unwrap_or(0)), p, n);
            let mut used = 0;
            let mut fixes = [nmea_if::SbxNmeaFix::default(); 2];
            nmea_if::sbx_nmea_push(p, n, &mut used, fixes.as_mut_ptr(), fixes.len() as c_int);
            nmea_if::sbx_nmea_push(p, n, null_mut(), null_mut(), 0);
            let mut err = emergency_if::SbxEmgError::default();
            emergency_if::sbx_emg_nets_load(p, if ptr { u } else { 5 }, &mut err);
            emergency_if::sbx_emg_nets_load(p, if ptr { u } else { 5 }, null_mut());
            let mut bad: [macro_if::SbxMacroBad; 2] = core::mem::zeroed();
            let mut nbad = 0;
            macro_if::sbx_macro_load_in(mac as *mut c_void, c, n, bad.as_mut_ptr(), 2, &mut nbad);
            macro_if::sbx_macro_load_in(mac as *mut c_void, c, n, null_mut(), 5, null_mut());
            wlgw_if::sbx_wlgw_import_feed(p, n, Some(emit), null_mut());
            wlgw_if::sbx_wlgw_import_feed(p, n, None, null_mut());
            let mut key = [0 as c_char; 8];
            let mut msg = [0 as c_char; 3];
            for svc in [-1, 0, 1, 2, 3, 99] {
                lookup_if::sbx_lookup_parse_session(
                    svc,
                    p,
                    if ptr { u } else { 5 },
                    key.as_mut_ptr(),
                    key.len() as u32,
                    msg.as_mut_ptr(),
                    msg.len() as u32,
                );
                lookup_if::sbx_lookup_parse_session(
                    svc,
                    p,
                    if ptr { u } else { 5 },
                    null_mut(),
                    100,
                    null_mut(),
                    100,
                );
                let mut rec: lookup_if::SbxLookupRec = core::mem::zeroed();
                lookup_if::sbx_lookup_parse_call(
                    svc,
                    p,
                    if ptr { u } else { 5 },
                    1_766_246_000,
                    &mut rec,
                );
                lookup_if::sbx_lookup_parse_call(svc, p, if ptr { u } else { 5 }, 0, null_mut());
            }
            let mut loc: lookup_if::SbxLookupAprs = core::mem::zeroed();
            lookup_if::sbx_lookup_parse_aprs_loc(p, if ptr { u } else { 5 }, &mut loc);
            let mut wx = lookup_if::SbxLookupWx::default();
            lookup_if::sbx_lookup_parse_aprs_wx(p, if ptr { u } else { 5 }, &mut wx);
            let mut rec: lookup_if::SbxLookupRec = core::mem::zeroed();
            lookup_if::sbx_lookup_cache_unpack(p, if ptr { u } else { 5 }, &mut rec);
            let mut f = [0 as c_char; 10];
            let h = fuzzkit::arr::<41>(b);
            dstar_if::sbx_dstar_parse(
                h.as_ptr(),
                f.as_mut_ptr(),
                f.as_mut_ptr(),
                f.as_mut_ptr(),
                f.as_mut_ptr(),
                f.as_mut_ptr(),
            );
            dstar_if::sbx_dstar_parse(
                null(),
                null_mut(),
                null_mut(),
                null_mut(),
                null_mut(),
                null_mut(),
            );
            let mut tnc2 = [0 as c_char; 2];
            let mut frame = [0u8; 3];
            for (o, cap) in [(true, 2), (true, 1), (true, 0), (true, -5), (false, 100)] {
                let t = if o { tnc2.as_mut_ptr() } else { null_mut() };
                let fp = if o { frame.as_mut_ptr() } else { null_mut() };
                g3ruh_if::sbx_g3ruh_read_tnc2(t, cap);
                bpsk1200_if::sbx_bpsk1200_read_tnc2(t, cap);
                fx25_if::sbx_fx25_rx_frame(fp, cap, cap.min(3));
                il2p_if::sbx_il2p_rx_frame(fp, cap, cap.min(3));
                ax25_if::sbx_ax25_peer(t, cap);
                axsw_if::sbx_axsw_peer(0, t, cap);
            }
        }
    });
}
