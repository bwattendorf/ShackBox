//! The AX.25 multi-link switch FFI (`sbx_axsw_*`), the connected-mode core
//! behind the beta.4 PACKET app's keyboard-to-keyboard side. The firmware
//! drives it from the app UI: set the station call, open links to peers
//! typed by hand, send typed text, read what comes back, and tick the
//! timers. Every string and length here comes from a person or the air, so
//! none of these calls may panic, read out of bounds, or wedge on junk.
//!
//! The single-link AX.25 engine underneath is fuzzed in `links.rs`; this
//! drives the four-link switch on top of it — the connection table, the
//! event queue, the per-link peer/read buffers and the config clamping —
//! with arbitrary calls, paths, payloads, lengths and NULs. The state lives
//! in one lent area that nothing else uses; each case resets it first, so a
//! failure replays on its own.
//!
//! The capacities and lengths passed to the C functions include zero and
//! negative values (which the library must handle) but never exceed the
//! real buffer behind the pointer, so the test harness itself stays in
//! bounds whatever the library does with the number.
#![allow(clippy::unwrap_used, clippy::undocumented_unsafe_blocks)]

use core::ffi::{c_char, c_int, c_void};
use shackbox_modes::axsw_if;
use std::ptr::null_mut;

/// A NUL-terminated C string from the front of `b` (a NUL in `b` ends it
/// early, as a real `*const c_char` would).
fn cstr(b: &[u8], max: usize) -> Vec<c_char> {
    let mut v: Vec<c_char> = b.iter().take(max).map(|&x| x as i8 as c_char).collect();
    v.push(0);
    v
}

#[test]
fn axsw_connected_mode_api() {
    // Lend the switch one work area for the whole test; each case re-inits
    // it (done + init) so state never carries between cases.
    let size = axsw_if::sbx_axsw_work_size();
    let mem: &'static mut [u8] = Box::leak(vec![0u8; size as usize + 8].into_boxed_slice());
    let base = (mem[1..].as_mut_ptr()) as usize;

    fuzzkit::bytes("axsw_api", 200_000, &[], 2000, move |b| unsafe {
        let p = base as *mut c_void;
        axsw_if::sbx_axsw_work_done();
        assert_eq!(
            axsw_if::sbx_axsw_work_init(p, size),
            0,
            "re-init the switch"
        );

        // station call and options from the first bytes
        let call = cstr(b, 12);
        axsw_if::sbx_axsw_set_call(call.as_ptr());
        axsw_if::sbx_axsw_set_call(null_mut());
        let g = |i: usize| c_int::from(*b.get(i).unwrap_or(&0));
        axsw_if::sbx_axsw_set_params(g(0), g(1) * 4, g(2), g(3) * 500, g(4) * 5_000);
        axsw_if::sbx_axsw_set_extended(g(5) & 1);
        axsw_if::sbx_axsw_set_xid(g(6) & 1);
        axsw_if::sbx_axsw_set_srej(g(7) & 1);
        axsw_if::sbx_axsw_listen(g(8) & 1);
        axsw_if::sbx_axsw_set_channel_busy(g(9) & 1);

        // open links with hand-typed peer/path, including NULs
        let peer = cstr(b.get(10..).unwrap_or(&[]), 16);
        let path = cstr(b.get(30..).unwrap_or(&[]), 40);
        let _ = axsw_if::sbx_axsw_connect(peer.as_ptr(), path.as_ptr());
        let _ = axsw_if::sbx_axsw_connect(peer.as_ptr(), null_mut());
        let _ = axsw_if::sbx_axsw_connect(null_mut(), path.as_ptr());

        // a stable payload buffer; `n` only ever names a prefix of it (plus
        // 0 and a negative, which the library must treat as nothing).
        let payload: Vec<u8> = b.iter().rev().take(64).copied().collect();
        let plen = payload.len() as c_int;
        // a capacity that is 0, negative, or at most the real buffer size
        let cap_of = |x: u8, buf: c_int| -> c_int {
            match x % 4 {
                0 => 0,
                1 => -1,
                2 => buf,
                _ => c_int::from(x) % (buf + 1),
            }
        };

        let ops = b.get(50..).unwrap_or(&[]);
        for w in ops.chunks(3) {
            let a = w[0];
            let bsel = w.get(1).copied().unwrap_or(0);
            let csel = w.get(2).copied().unwrap_or(0);
            let link = (c_int::from(a) % 6) - 1; // -1..4: below, in range, above
            match bsel % 10 {
                0 => {
                    let n = match csel % 4 {
                        0 => 0,
                        1 => -1,
                        2 => plen,
                        _ => c_int::from(csel) % (plen + 1),
                    };
                    let _ = axsw_if::sbx_axsw_send(link, payload.as_ptr(), n);
                    let _ = axsw_if::sbx_axsw_send(link, null_mut(), n);
                }
                1 => {
                    let mut out = [0u8; 64];
                    let cap = cap_of(csel, out.len() as c_int);
                    let _ = axsw_if::sbx_axsw_read(link, out.as_mut_ptr(), cap);
                    let _ = axsw_if::sbx_axsw_read(link, null_mut(), cap);
                }
                2 => axsw_if::sbx_axsw_tick(c_int::from(csel) * 100),
                3 => {
                    let mut ev_link: c_int = -1;
                    let _ = axsw_if::sbx_axsw_poll_event(&mut ev_link);
                    let _ = axsw_if::sbx_axsw_poll_event(null_mut());
                }
                4 => axsw_if::sbx_axsw_disconnect(link),
                5 => {
                    let mut out = [0 as c_char; 16];
                    let cap = cap_of(csel, out.len() as c_int);
                    let _ = axsw_if::sbx_axsw_peer(link, out.as_mut_ptr(), cap);
                    let _ = axsw_if::sbx_axsw_peer(link, null_mut(), cap);
                }
                6 => {
                    let _ = axsw_if::sbx_axsw_available(link);
                    let _ = axsw_if::sbx_axsw_state(link);
                    let _ = axsw_if::sbx_axsw_idle(link);
                    let _ = axsw_if::sbx_axsw_send_room(link);
                }
                7 => axsw_if::sbx_axsw_set_channel_busy(c_int::from(a) & 1),
                8 => {
                    let _ = axsw_if::sbx_axsw_in_use();
                    let _ = axsw_if::sbx_axsw_has_tx();
                    let _ = axsw_if::sbx_axsw_links();
                }
                _ => {
                    let peer2 = cstr(w, 12);
                    let _ = axsw_if::sbx_axsw_connect(peer2.as_ptr(), null_mut());
                }
            }
        }
        // let the timers run so any queued frames and retries are exercised
        for _ in 0..8 {
            if axsw_if::sbx_axsw_has_tx() == 0 && axsw_if::sbx_axsw_in_use() == 0 {
                break;
            }
            axsw_if::sbx_axsw_tick(10_000);
            let mut ev: c_int = -1;
            while axsw_if::sbx_axsw_poll_event(&mut ev) != 0 {}
        }
    });
}
