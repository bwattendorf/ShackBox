//! C interface for the receive group filters (see
//! `include/shackbox_rxgrp.h`).
//!
//! One P25 talk-group filter, one NXDN filter and one D-STAR DSQL, each a
//! static. The firmware's receivers pass the decoded destination (a P25
//! talk-group or source unit, an NXDN RAN and group, or a D-STAR header)
//! and get back a reason code: 0 passes, a positive code is held and
//! names why. Nothing here touches a radio, audio or the network.
//! Integers and C strings only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use rxgrp::dsql::DsqlDecision;
use rxgrp::group::{Decision, Dest, Held};
use rxgrp::{Dsql, GroupFilter, NxdnFilter};

/// Reason codes returned by the check functions.
pub const RXGRP_PASS: c_int = 0;
pub const RXGRP_HELD_GROUP: c_int = 1;
pub const RXGRP_HELD_UNIT: c_int = 2;
pub const RXGRP_HELD_RAN: c_int = 3;
pub const RXGRP_HELD_DSQL: c_int = 4;

struct State {
    p25: GroupFilter,
    nxdn: NxdnFilter,
    dsql: Dsql,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(State {
    p25: GroupFilter::new(),
    nxdn: NxdnFilter::new(),
    dsql: Dsql::new(),
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn held_code(h: Held) -> c_int {
    match h {
        Held::GroupNotAllowed => RXGRP_HELD_GROUP,
        Held::NotOurUnit => RXGRP_HELD_UNIT,
        Held::RanMismatch => RXGRP_HELD_RAN,
    }
}

fn code(d: Decision) -> c_int {
    match d {
        Decision::Pass => RXGRP_PASS,
        Decision::Held(h) => held_code(h),
    }
}

fn our_id(id: i64) -> Option<u32> {
    u32::try_from(id).ok()
}

fn dest(is_group: c_int, id: u32) -> Dest {
    if is_group != 0 {
        Dest::Group(id)
    } else {
        Dest::Unit(id)
    }
}

/// # Safety
/// `p` is NULL or a NUL-terminated C string.
unsafe fn bytes<'a>(p: *const c_char) -> Option<&'a [u8]> {
    if p.is_null() {
        return None;
    }
    Some(unsafe { CStr::from_ptr(p) }.to_bytes())
}

/// An 8-character D-STAR call field from a C string: up to 8 bytes, the
/// rest spaces. NULL gives all spaces (matches nothing).
///
/// # Safety
/// `p` is NULL or a NUL-terminated C string.
unsafe fn call_field(p: *const c_char) -> [u8; 8] {
    let mut c = [b' '; 8];
    if let Some(b) = unsafe { bytes(p) } {
        for (o, &s) in c.iter_mut().zip(b.iter()) {
            *o = s;
        }
    }
    c
}

// -------- P25 talk-group filter --------

/// Clear the P25 filter: ANY off, no groups, no own ID.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_p25_reset() {
    st().p25.reset();
}

/// Turn the P25 ANY switch on (`on != 0`) or off.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_p25_set_any(on: c_int) {
    st().p25.set_any(on != 0);
}

/// Add a P25 talk-group. Returns 1 when added, 0 when full or already
/// present.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_p25_add_group(g: u32) -> c_int {
    c_int::from(st().p25.add_group(g))
}

/// How many P25 groups are in the list.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_p25_count() -> c_int {
    st().p25.len() as c_int
}

/// The `i`th P25 group, or -1 past the end.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_p25_group(i: c_int) -> i64 {
    usize::try_from(i)
        .ok()
        .and_then(|i| st().p25.group(i))
        .map_or(-1, i64::from)
}

/// Set our own radio ID for P25 private calls; a negative value clears it.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_p25_set_our_id(id: i64) {
    st().p25.set_our_unit(our_id(id));
}

/// Check a decoded P25 call. `is_group != 0` means a talk-group call to
/// `id`; otherwise a private call to unit `id`. Returns a reason code
/// (0 passes).
#[no_mangle]
pub extern "C" fn sbx_rxgrp_p25_check(is_group: c_int, id: u32) -> c_int {
    code(st().p25.check(dest(is_group, id)))
}

// -------- NXDN filter --------

/// Clear the NXDN filter: any RAN, ANY off, no groups, no own ID.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_nxdn_reset() {
    st().nxdn.reset();
}

/// Turn the NXDN ANY switch on (`on != 0`) or off.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_nxdn_set_any(on: c_int) {
    st().nxdn.groups.set_any(on != 0);
}

/// Add an NXDN group. Returns 1 when added, 0 when full or already
/// present.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_nxdn_add_group(g: u32) -> c_int {
    c_int::from(st().nxdn.groups.add_group(g))
}

/// How many NXDN groups are in the list.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_nxdn_count() -> c_int {
    st().nxdn.groups.len() as c_int
}

/// The `i`th NXDN group, or -1 past the end.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_nxdn_group(i: c_int) -> i64 {
    usize::try_from(i)
        .ok()
        .and_then(|i| st().nxdn.groups.group(i))
        .map_or(-1, i64::from)
}

/// Set our own radio ID for NXDN private calls; a negative value clears it.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_nxdn_set_our_id(id: i64) {
    st().nxdn.groups.set_our_unit(our_id(id));
}

/// Set the NXDN RAN to listen for. A negative value means any RAN;
/// 0..=63 sets that RAN; a value above 63 is rejected. Returns 1 when
/// accepted, 0 when rejected (the wanted RAN is left unchanged).
#[no_mangle]
pub extern "C" fn sbx_rxgrp_nxdn_set_ran(ran: c_int) -> c_int {
    let want = if ran < 0 {
        None
    } else {
        match u8::try_from(ran) {
            Ok(r) => Some(r),
            Err(_) => return 0,
        }
    };
    c_int::from(st().nxdn.set_ran(want))
}

/// The NXDN RAN we listen for, or -1 for any.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_nxdn_ran() -> c_int {
    st().nxdn.ran().map_or(-1, c_int::from)
}

/// Check a decoded NXDN call: its `ran`, then `is_group`/`id` as in
/// [`sbx_rxgrp_p25_check`]. Returns a reason code (0 passes).
#[no_mangle]
pub extern "C" fn sbx_rxgrp_nxdn_check(ran: c_int, is_group: c_int, id: u32) -> c_int {
    let ran = u8::try_from(ran).unwrap_or(u8::MAX);
    code(st().nxdn.check(ran, dest(is_group, id)))
}

// -------- D-STAR DSQL --------

/// Clear DSQL: off, no call, CQ held.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_dsql_reset() {
    st().dsql.reset();
}

/// Turn DSQL on (`on != 0`) or off. Off is plain receive: all pass.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_dsql_set_on(on: c_int) {
    st().dsql.set_on(on != 0);
}

/// Also open on a CQ call when DSQL is on (`on != 0`).
#[no_mangle]
pub extern "C" fn sbx_rxgrp_dsql_set_open_on_cq(on: c_int) {
    st().dsql.set_open_on_cq(on != 0);
}

/// Set our own call sign for DSQL. Returns 1 when accepted, 0 when the
/// call is empty, too long or has a bad character.
///
/// # Safety
/// `call` is NULL or a NUL-terminated C string.
#[no_mangle]
pub unsafe extern "C" fn sbx_rxgrp_dsql_set_my(call: *const c_char) -> c_int {
    match unsafe { bytes(call) } {
        Some(b) => c_int::from(st().dsql.set_my(b)),
        None => 0,
    }
}

fn dsql_code(d: DsqlDecision) -> c_int {
    match d {
        DsqlDecision::Pass => RXGRP_PASS,
        DsqlDecision::Held(_) => RXGRP_HELD_DSQL,
    }
}

/// Check a received UR CALL field (a C string, up to 8 characters).
/// Returns a reason code (0 passes, 4 held).
///
/// # Safety
/// `ur` is NULL or a NUL-terminated C string.
#[no_mangle]
pub unsafe extern "C" fn sbx_rxgrp_dsql_check_ur(ur: *const c_char) -> c_int {
    let field = unsafe { call_field(ur) };
    dsql_code(st().dsql.check_ur(&field))
}

/// Check a raw D-STAR radio header (`len` bytes). Returns -1 when the
/// header is short or its CRC is wrong, else a reason code (0 passes,
/// 4 held) from its UR CALL field.
///
/// # Safety
/// `h` points to `len` bytes, or is NULL.
#[no_mangle]
pub unsafe extern "C" fn sbx_rxgrp_dsql_check_header(h: *const u8, len: c_int) -> c_int {
    if h.is_null() || len <= 0 {
        return -1;
    }
    let bytes = unsafe { core::slice::from_raw_parts(h, len as usize) };
    match dstar_dr::parse_header(bytes) {
        Some(heard) => dsql_code(st().dsql.check(&heard)),
        None => -1,
    }
}

/// A short, fixed reason for a code from the check functions, as a
/// NUL-terminated C string. Pass codes and unknown codes give `""`.
#[no_mangle]
pub extern "C" fn sbx_rxgrp_reason(code: c_int) -> *const c_char {
    let s: &[u8] = match code {
        RXGRP_HELD_GROUP => b"group not in list\0",
        RXGRP_HELD_UNIT => b"private call, not for us\0",
        RXGRP_HELD_RAN => b"wrong RAN\0",
        RXGRP_HELD_DSQL => b"not addressed to our call\0",
        _ => b"\0",
    };
    s.as_ptr() as *const c_char
}
