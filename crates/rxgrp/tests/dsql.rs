//! Tests for D-STAR call-sign squelch (DSQL).

use dstar_dr::{call8, Heard, Route, CQCQCQ};
use rxgrp::dsql::{Dsql, DsqlDecision, DsqlHeld};

fn ur(s: &[u8]) -> dstar_dr::Call {
    call8(s).expect("test call")
}

fn heard_to(ur_field: dstar_dr::Call) -> Heard {
    Heard {
        flags: [0, 0, 0],
        route: Route {
            rpt1: *b"W1XYZ  B",
            rpt2: *b"W1XYZ  G",
            ur: ur_field,
        },
        my: *b"W1SND   ",
        suffix: *b"    ",
    }
}

#[test]
fn off_passes_everything() {
    let mut d = Dsql::new();
    assert!(!d.is_on());
    d.set_my(b"W1ABC");
    // Off: every UR passes, even a stranger's.
    assert_eq!(d.check_ur(&ur(b"W9ZZZ")), DsqlDecision::Pass);
    assert_eq!(d.check_ur(&CQCQCQ), DsqlDecision::Pass);
}

#[test]
fn on_passes_only_our_own_call() {
    let mut d = Dsql::new();
    assert!(d.set_my(b"W1ABC"));
    d.set_on(true);
    assert_eq!(d.my(), Some(*b"W1ABC   "));

    // Addressed to us: open.
    assert_eq!(d.check_ur(&ur(b"W1ABC")), DsqlDecision::Pass);

    // Addressed to someone else, or a CQ: held.
    for other in [&b"W9ZZZ"[..], b"K1AA", b"W1ABCD", b"VE3XYZ"] {
        let got = d.check_ur(&ur(other));
        assert_eq!(got, DsqlDecision::Held(DsqlHeld::NotForUs));
        assert_eq!(got.reason(), "not addressed to our call");
        assert!(!got.passed());
    }
    assert_eq!(
        d.check_ur(&CQCQCQ),
        DsqlDecision::Held(DsqlHeld::NotForUs)
    );
}

#[test]
fn matching_ignores_case_and_trailing_spaces() {
    let mut d = Dsql::new();
    d.set_my(b"w1abc"); // lower case in, stored upper
    d.set_on(true);
    assert_eq!(d.check_ur(&ur(b"W1ABC")), DsqlDecision::Pass);
    assert_eq!(d.check_ur(b"W1ABC   "), DsqlDecision::Pass);
    // A different call of the same length does not match.
    assert_eq!(
        d.check_ur(&ur(b"W1ABD")),
        DsqlDecision::Held(DsqlHeld::NotForUs)
    );
}

#[test]
fn with_no_call_set_nothing_is_ours() {
    let mut d = Dsql::new();
    d.set_on(true);
    assert_eq!(d.my(), None);
    assert_eq!(
        d.check_ur(&ur(b"W1ABC")),
        DsqlDecision::Held(DsqlHeld::NotForUs)
    );
}

#[test]
fn cq_opens_only_when_allowed() {
    let mut d = Dsql::new();
    d.set_my(b"W1ABC");
    d.set_on(true);
    // Default: CQ held.
    assert!(!d.opens_on_cq());
    assert_eq!(
        d.check_ur(&CQCQCQ),
        DsqlDecision::Held(DsqlHeld::NotForUs)
    );
    // Allowed: CQ opens, our own call still opens, a stranger still held.
    d.set_open_on_cq(true);
    assert!(d.opens_on_cq());
    assert_eq!(d.check_ur(&CQCQCQ), DsqlDecision::Pass);
    assert_eq!(d.check_ur(&ur(b"W1ABC")), DsqlDecision::Pass);
    assert_eq!(
        d.check_ur(&ur(b"W9ZZZ")),
        DsqlDecision::Held(DsqlHeld::NotForUs)
    );
}

#[test]
fn check_from_a_parsed_header_uses_the_ur_field() {
    let mut d = Dsql::new();
    d.set_my(b"W1ABC");
    d.set_on(true);
    // A header addressed to us opens.
    let to_us = heard_to(*b"W1ABC   ");
    assert_eq!(d.check(&to_us), DsqlDecision::Pass);
    // The same header to a CQ is held (RPT1/RPT2/MY unchanged).
    let to_cq = heard_to(CQCQCQ);
    assert_eq!(d.check(&to_cq), DsqlDecision::Held(DsqlHeld::NotForUs));
    // A header to another station is held.
    let to_other = heard_to(*b"W9ZZZ   ");
    assert_eq!(d.check(&to_other), DsqlDecision::Held(DsqlHeld::NotForUs));
}

#[test]
fn gateway_routed_ur_is_not_our_call() {
    let mut d = Dsql::new();
    d.set_my(b"W1ABC");
    d.set_on(true);
    // A "/" + far-repeater route is never our own call.
    assert_eq!(
        d.check_ur(b"/W1ABCB "),
        DsqlDecision::Held(DsqlHeld::NotForUs)
    );
}

#[test]
fn set_my_rejects_bad_calls() {
    let mut d = Dsql::new();
    assert!(!d.set_my(b""));
    assert!(!d.set_my(b"TOOLONGCALL"));
    assert!(!d.set_my(b"W1!BC"));
    assert_eq!(d.my(), None);
    assert!(d.set_my(b"W1ABC"));
    assert_eq!(d.my(), Some(*b"W1ABC   "));
}

#[test]
fn reset_clears_dsql() {
    let mut d = Dsql::new();
    d.set_my(b"W1ABC");
    d.set_on(true);
    d.set_open_on_cq(true);
    d.reset();
    assert!(!d.is_on());
    assert_eq!(d.my(), None);
    assert!(!d.opens_on_cq());
    // Off again: everything passes.
    assert_eq!(d.check_ur(&ur(b"W9ZZZ")), DsqlDecision::Pass);
}
