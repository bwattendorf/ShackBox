//! Fuzz the match inputs: junk group IDs, RANs, radio IDs and raw UR
//! bytes must never panic, and the decision must stay self-consistent.

use rxgrp::dsql::{Dsql, DsqlDecision};
use rxgrp::group::{Decision, Dest, GroupFilter, NxdnFilter};

/// A tiny deterministic PRNG (xorshift64*), so the sweep is repeatable
/// and needs no dependency.
struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        self.0 = x;
        x.wrapping_mul(0x2545_F491_4F6C_DD1D)
    }
    fn u32(&mut self) -> u32 {
        self.next() as u32
    }
    fn u8(&mut self) -> u8 {
        self.next() as u8
    }
    fn byte_call(&mut self) -> [u8; 8] {
        let mut c = [0u8; 8];
        for b in c.iter_mut() {
            *b = self.u8();
        }
        c
    }
}

fn check_decision(d: Decision) {
    // passed() and reason() agree with the variant.
    match d {
        Decision::Pass => {
            assert!(d.passed());
            assert_eq!(d.reason(), "");
        }
        Decision::Held(h) => {
            assert!(!d.passed());
            assert!(!d.reason().is_empty());
            assert_eq!(d.reason(), h.reason());
        }
    }
}

#[test]
fn group_filter_never_panics() {
    let mut rng = Rng(0x1234_5678_9abc_def0);
    for _ in 0..200_000 {
        let mut f = GroupFilter::new();
        f.set_any(rng.u32() & 1 == 0);
        if rng.u32() & 1 == 0 {
            f.set_our_unit(Some(rng.u32()));
        }
        // Add a handful of groups (over the cap sometimes).
        let adds = (rng.u8() % 12) as usize;
        for _ in 0..adds {
            f.add_group(rng.u32());
        }
        // The stored count never exceeds the cap, and group()/contains()
        // stay consistent.
        assert!(f.len() <= rxgrp::group::MAX_GROUPS);
        for i in 0..rxgrp::group::MAX_GROUPS + 2 {
            if let Some(g) = f.group(i) {
                assert!(i < f.len());
                assert!(f.contains(g));
            } else {
                assert!(i >= f.len());
            }
        }
        // Random destinations never panic and stay consistent.
        for _ in 0..4 {
            let dest = if rng.u32() & 1 == 0 {
                Dest::Group(rng.u32())
            } else {
                Dest::Unit(rng.u32())
            };
            check_decision(f.check(dest));
        }
    }
}

#[test]
fn nxdn_filter_never_panics() {
    let mut rng = Rng(0x0fed_cba9_8765_4321);
    for _ in 0..200_000 {
        let mut f = NxdnFilter::new();
        // Try to set a RAN, in and out of range.
        let r = rng.u8();
        let set = f.set_ran(Some(r));
        assert_eq!(set, r <= rxgrp::group::NXDN_RAN_MAX);
        if rng.u32() & 1 == 0 {
            f.set_ran(None);
        }
        f.groups.set_any(rng.u32() & 1 == 0);
        for _ in 0..(rng.u8() % 4) {
            f.groups.add_group(rng.u32());
        }
        if rng.u32() & 1 == 0 {
            f.groups.set_our_unit(Some(rng.u32()));
        }
        let ran = rng.u8();
        let dest = if rng.u32() & 1 == 0 {
            Dest::Group(rng.u32())
        } else {
            Dest::Unit(rng.u32())
        };
        check_decision(f.check(ran, dest));
    }
}

#[test]
fn dsql_never_panics_on_junk_headers() {
    let mut rng = Rng(0xdead_beef_cafe_babe);
    for _ in 0..200_000 {
        let mut d = Dsql::new();
        d.set_on(rng.u32() & 1 == 0);
        d.set_open_on_cq(rng.u32() & 1 == 0);
        // Set the call from random bytes; it may or may not be valid.
        let call = rng.byte_call();
        let _ = d.set_my(&call);
        // Check a random raw UR field: must never panic.
        let ur = rng.byte_call();
        let got = d.check_ur(&ur);
        match got {
            DsqlDecision::Pass => assert!(got.passed()),
            DsqlDecision::Held(h) => {
                assert!(!got.passed());
                assert!(!got.reason().is_empty());
                assert_eq!(got.reason(), h.reason());
            }
        }
        // Off always passes, whatever the UR.
        d.set_on(false);
        assert_eq!(d.check_ur(&ur), DsqlDecision::Pass);
    }
}
