//! Tests for the P25 / NXDN group and RAN filters.

use rxgrp::group::{Decision, Dest, GroupFilter, Held, NxdnFilter, MAX_GROUPS, NXDN_RAN_MAX};

#[test]
fn empty_filter_holds_every_group_but_lets_nothing_slip() {
    let f = GroupFilter::new();
    assert!(f.is_empty());
    assert!(!f.is_any());
    for g in [0u32, 1, 100, 65535, u32::MAX] {
        assert_eq!(
            f.check(Dest::Group(g)),
            Decision::Held(Held::GroupNotAllowed)
        );
    }
}

#[test]
fn each_allowed_group_passes_and_others_are_held() {
    let mut f = GroupFilter::new();
    let allowed = [1u32, 9, 100, 3100];
    for &g in &allowed {
        assert!(f.add_group(g));
    }
    assert_eq!(f.len(), allowed.len());
    // Every allowed group passes.
    for &g in &allowed {
        assert!(f.contains(g));
        assert_eq!(f.check(Dest::Group(g)), Decision::Pass);
    }
    // Groups that were not added are held, each with the group reason.
    for g in [0u32, 2, 10, 99, 101, 3099, 3101, u32::MAX] {
        assert!(!f.contains(g));
        let d = f.check(Dest::Group(g));
        assert_eq!(d, Decision::Held(Held::GroupNotAllowed));
        assert_eq!(d.reason(), "group not in list");
        assert!(!d.passed());
    }
}

#[test]
fn any_passes_all_group_calls() {
    let mut f = GroupFilter::new();
    f.add_group(5); // present but irrelevant under ANY
    f.set_any(true);
    assert!(f.is_any());
    for g in [0u32, 5, 42, 65535, u32::MAX] {
        let d = f.check(Dest::Group(g));
        assert_eq!(d, Decision::Pass);
        assert!(d.passed());
        assert_eq!(d.reason(), "");
    }
}

#[test]
fn private_call_passes_only_to_our_id_even_under_any() {
    let mut f = GroupFilter::new();
    f.set_any(true); // ANY must not open other radios' private calls
    f.set_our_unit(Some(1234567));
    assert_eq!(f.our_unit(), Some(1234567));

    // A private call to us passes.
    assert_eq!(f.check(Dest::Unit(1234567)), Decision::Pass);

    // A private call to anyone else is held, with the unit reason.
    for u in [0u32, 1, 1234566, 1234568, u32::MAX] {
        let d = f.check(Dest::Unit(u));
        assert_eq!(d, Decision::Held(Held::NotOurUnit));
        assert_eq!(d.reason(), "private call, not for us");
    }
}

#[test]
fn private_call_never_passes_without_our_id() {
    let mut f = GroupFilter::new();
    f.set_any(true);
    assert_eq!(f.our_unit(), None);
    for u in [0u32, 1234567, u32::MAX] {
        assert_eq!(f.check(Dest::Unit(u)), Decision::Held(Held::NotOurUnit));
    }
    // Clearing a previously set id goes back to holding all.
    f.set_our_unit(Some(7));
    assert_eq!(f.check(Dest::Unit(7)), Decision::Pass);
    f.set_our_unit(None);
    assert_eq!(f.check(Dest::Unit(7)), Decision::Held(Held::NotOurUnit));
}

#[test]
fn add_group_is_bounded_and_rejects_duplicates() {
    let mut f = GroupFilter::new();
    // Fill to the cap.
    for i in 0..MAX_GROUPS as u32 {
        assert!(f.add_group(100 + i));
    }
    assert_eq!(f.len(), MAX_GROUPS);
    // One more is refused; the list is unchanged.
    assert!(!f.add_group(9999));
    assert_eq!(f.len(), MAX_GROUPS);
    assert!(!f.contains(9999));
    // A duplicate of an existing group is refused too.
    assert!(!f.add_group(100));
    assert_eq!(f.len(), MAX_GROUPS);
    // The readout matches what was added.
    for i in 0..MAX_GROUPS {
        assert_eq!(f.group(i), Some(100 + i as u32));
    }
    assert_eq!(f.group(MAX_GROUPS), None);
}

#[test]
fn reset_clears_everything() {
    let mut f = GroupFilter::new();
    f.set_any(true);
    f.add_group(42);
    f.set_our_unit(Some(9));
    f.reset();
    assert!(!f.is_any());
    assert!(f.is_empty());
    assert_eq!(f.our_unit(), None);
    assert_eq!(
        f.check(Dest::Group(42)),
        Decision::Held(Held::GroupNotAllowed)
    );
    assert_eq!(f.check(Dest::Unit(9)), Decision::Held(Held::NotOurUnit));
}

#[test]
fn nxdn_ran_gates_before_the_group() {
    let mut f = NxdnFilter::new();
    assert_eq!(f.ran(), None);
    f.groups.add_group(400);
    f.groups.set_our_unit(Some(50));
    assert!(f.set_ran(Some(5)));
    assert_eq!(f.ran(), Some(5));

    // Right RAN: the group rules then decide.
    assert_eq!(f.check(5, Dest::Group(400)), Decision::Pass);
    assert_eq!(
        f.check(5, Dest::Group(401)),
        Decision::Held(Held::GroupNotAllowed)
    );
    assert_eq!(f.check(5, Dest::Unit(50)), Decision::Pass);
    assert_eq!(f.check(5, Dest::Unit(51)), Decision::Held(Held::NotOurUnit));

    // Wrong RAN: held before the group, even for an allowed group or our
    // own private call.
    for ran in [0u8, 4, 6, NXDN_RAN_MAX] {
        let d = f.check(ran, Dest::Group(400));
        assert_eq!(d, Decision::Held(Held::RanMismatch));
        assert_eq!(d.reason(), "wrong RAN");
        assert_eq!(
            f.check(ran, Dest::Unit(50)),
            Decision::Held(Held::RanMismatch)
        );
    }
}

#[test]
fn nxdn_any_ran_lets_the_group_decide() {
    let mut f = NxdnFilter::new();
    f.groups.add_group(400);
    // No wanted RAN: every RAN is accepted, group rules decide.
    for ran in [0u8, 1, 5, NXDN_RAN_MAX] {
        assert_eq!(f.check(ran, Dest::Group(400)), Decision::Pass);
        assert_eq!(
            f.check(ran, Dest::Group(401)),
            Decision::Held(Held::GroupNotAllowed)
        );
    }
}

#[test]
fn nxdn_rejects_out_of_range_ran_and_keeps_the_old_one() {
    let mut f = NxdnFilter::new();
    assert!(f.set_ran(Some(NXDN_RAN_MAX)));
    assert_eq!(f.ran(), Some(NXDN_RAN_MAX));
    // Above the max: rejected, wanted RAN unchanged.
    assert!(!f.set_ran(Some(NXDN_RAN_MAX + 1)));
    assert!(!f.set_ran(Some(255)));
    assert_eq!(f.ran(), Some(NXDN_RAN_MAX));
    // Back to any.
    assert!(f.set_ran(None));
    assert_eq!(f.ran(), None);
}

#[test]
fn ran_zero_is_a_real_ran_not_a_wildcard() {
    let mut f = NxdnFilter::new();
    f.groups.set_any(true);
    assert!(f.set_ran(Some(0)));
    assert_eq!(f.check(0, Dest::Group(1)), Decision::Pass);
    assert_eq!(
        f.check(1, Dest::Group(1)),
        Decision::Held(Held::RanMismatch)
    );
}
