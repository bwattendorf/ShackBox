#![allow(clippy::unwrap_used, clippy::indexing_slicing)]
//! The planner, by relations: whatever goes wrong, the card ends holding
//! one whole release (old or new, never a mix), the user's files are never
//! touched, and nothing is downloaded before the signature is checked.

mod common;
use common::*;
use update::plan::{INSTALLED, PENDING, PREVIOUS};
use update::{Channel, Cond, Consent, Kind, PlanError, Planner, Reason, State, Verdict};

// BOOT.BIN is never updated online (H1); FPGATEST.BIN stands in as a
// second IC-705 program file so the multi-file swap is still covered.
const NAMES: [&str; 5] = [
    "IC-705/APP.BIN",
    "IC-705/FPGATEST.BIN",
    "IC-705/DSPPROG.BIN",
    "IC-705/WORLD.MAP",
    "IC-705/APPS/XARA.BIN",
];

struct World {
    old: Release,
    new: Release,
    old_m: Vec<u8>,
    new_m: Vec<u8>,
    card: Card,
}

/// Release 4 installed (with its manifest), release 5 on the server; 5
/// adds HAMCLOCK.BIN, which 4 did not have.
fn world() -> World {
    let old = release(4, &NAMES);
    let mut names = NAMES.to_vec();
    names.push("IC-705/APPS/HAMCLOCK.BIN");
    let new = release(5, &names);
    let old_m = manifest(4, &old);
    let new_m = manifest(5, &new);
    let card = Card::with_release(&old, Some(&old_m));
    World {
        old,
        new,
        old_m,
        new_m,
        card,
    }
}

fn planner() -> Planner {
    Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        4,
        Channel::Release,
        false,
    )
}

fn offered(w: &World) -> Planner {
    let mut p = planner();
    assert_eq!(
        p.offer(
            &w.new_m,
            w.card
                .get("SHACKBOX/UPDATE/INSTALLD.TXT")
                .map(Vec::as_slice),
            0
        ),
        Ok(Verdict::Newer)
    );
    p
}

fn s(b: &[u8]) -> String {
    String::from_utf8(b.to_vec()).unwrap()
}

/// The card holds exactly one release, its manifest is INSTALLD.TXT, no
/// temporary files or PENDING are left, the user's files are untouched.
fn whole(card: &Card, before: &Card, r: &Release, m: &[u8], others_gone: &Release) {
    assert!(card.holds(r), "files are not one whole release");
    assert_eq!(card.get(&s(INSTALLED)).map(Vec::as_slice), Some(m));
    assert!(card.get(&s(PENDING)).is_none(), "PENDING left");
    assert!(
        card.temps().is_empty(),
        "temporary files left: {:?}",
        card.temps()
    );
    assert!(card.user_files_untouched(before));
    for p in others_gone.keys().filter(|p| !r.contains_key(*p)) {
        assert!(card.get(p).is_none(), "{p} left from the other release");
    }
}

#[test]
fn a_clean_update_installs_everything_and_keeps_the_old() {
    let mut w = world();
    let before = w.card.clone();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    let run = drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!(p.state(), State::Done);
    assert!(run.restarted);
    whole(&w.card, &before, &w.new, &w.new_m, &w.old);
    assert_eq!(w.card.get(&s(PREVIOUS)), Some(&w.old_m));
    // Each replaced file is kept beside it.
    for (path, d) in &w.old {
        let n = path.len();
        let kept = format!("{}P{}", &path[..n - 3], &path[n - 3..n - 1]);
        assert_eq!(w.card.get(&kept), Some(d), "{kept}");
    }
    // Every file was downloaded before the first card change.
    let first_card = run
        .actions
        .iter()
        .position(|a| a.kind != Kind::Download)
        .unwrap();
    assert_eq!(first_card, w.new.len());
}

#[test]
fn a_core_install_leaves_a_trial_marker_a_map_install_does_not() {
    use update::plan::TRIAL;
    // A release with APP.BIN is a core install (H1): after the clean swap
    // the TRIAL marker (the new signed manifest) is on the card.
    let mut w = world();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!(p.state(), State::Done);
    assert_eq!(
        w.card.get(&s(TRIAL)),
        Some(&w.new_m),
        "a core install leaves TRIAL.TXT = the new manifest"
    );
    // A release of only a map is not a core install: no TRIAL marker.
    let maps = ["SHACKBOX/MAPS/RI.MAP"];
    let newmap = release(6, &maps);
    let newmap_m = manifest(6, &newmap);
    let mut card = Card::with_release(&release(5, &maps), Some(&manifest(5, &newmap)));
    let mut q = Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        5,
        Channel::Release,
        false,
    );
    assert_eq!(
        q.offer(
            &newmap_m,
            card.get("SHACKBOX/UPDATE/INSTALLD.TXT").map(Vec::as_slice),
            0
        ),
        Ok(Verdict::Newer)
    );
    q.start(OK, Consent::default()).unwrap();
    drive(&mut q, &mut card, &newmap, &newmap_m, Faults::default());
    assert_eq!(q.state(), State::Done);
    assert!(
        card.get(&s(TRIAL)).is_none(),
        "a map-only install leaves no TRIAL marker"
    );
}

#[test]
fn confirming_a_good_boot_drops_the_trial_and_keeps_go_back() {
    use update::plan::TRIAL;
    let mut w = world();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert!(w.card.get(&s(TRIAL)).is_some());
    // The new build started well: confirm drops only the TRIAL marker.
    let mut q = Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        5,
        Channel::Release,
        false,
    );
    q.confirm().unwrap();
    drive(&mut q, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!(q.state(), State::Idle);
    assert!(w.card.get(&s(TRIAL)).is_none(), "TRIAL dropped");
    assert!(w.card.holds(&w.new), "the new release stays");
    assert_eq!(
        w.card.get(&s(PREVIOUS)),
        Some(&w.old_m),
        "GO BACK is still available"
    );
    // A kept file is still there.
    assert!(w.card.get("IC-705/APP.PBI").is_some());
}

#[test]
fn a_failed_trial_reverts_to_the_old_version() {
    use update::plan::TRIAL;
    let mut w = world();
    let before = w.card.clone();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert!(w.card.get(&s(TRIAL)).is_some(), "on trial after the swap");
    // The new build did not start well: the firmware puts the old one
    // back by itself (the ordinary rollback path), which also drops the
    // TRIAL marker.
    let inst = w.card.get(&s(INSTALLED)).cloned().unwrap();
    let prev = w.card.get(&s(PREVIOUS)).cloned().unwrap();
    let mut q = Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        5,
        Channel::Release,
        false,
    );
    q.rollback(&inst, &prev, OK).unwrap();
    let r = drive(&mut q, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert!(r.restarted);
    assert_eq!(q.state(), State::Done);
    whole(&w.card, &before, &w.old, &w.old_m, &w.new);
    assert!(w.card.get(&s(TRIAL)).is_none(), "TRIAL dropped on revert");
}

#[test]
fn a_manifest_for_another_model_is_refused() {
    // M1: a release signed for another radio is refused before anything is
    // downloaded, whatever the network does.
    let w = world();
    let other = signed(
        &body(5, "release", 0, &w.new).replace("model IC-705", "model IC-7110"),
        &test_secret(),
    );
    let mut p = planner();
    assert_eq!(p.offer(&other, None, 0), Err(PlanError::WrongModel));
    assert_eq!(p.state(), State::Idle);
    assert_eq!(p.next(OK).kind, Kind::None);
    // The right model still installs.
    assert_eq!(p.offer(&w.new_m, None, 0), Ok(Verdict::Newer));
}

#[test]
fn confirm_is_refused_while_busy() {
    let w = world();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    assert_eq!(p.confirm(), Err(PlanError::Busy));
}

#[test]
fn every_file_is_re_read_from_the_card_before_and_after_the_swap() {
    // H2: the planner asks the firmware to re-read each file from the card
    // and check its SHA-256 both before the swap (temporary files) and
    // after it (installed files).
    let mut w = world();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    let run = drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!(p.state(), State::Done);
    let verifies = run
        .actions
        .iter()
        .filter(|a| a.kind == Kind::Verify)
        .count();
    assert_eq!(
        verifies,
        2 * w.new.len(),
        "each file re-read once before and once after the swap"
    );
}

#[test]
fn a_card_that_corrupts_a_file_before_the_swap_installs_nothing() {
    // The download's own hash of the received bytes passes, but the card
    // stored a wrong byte: the before-swap re-read catches it, so nothing
    // is installed and the old version keeps running (H2).
    let n = world().new.len();
    for fi in 0..n {
        let mut w = world();
        let before = w.card.clone();
        let mut p = offered(&w);
        p.start(OK, Consent::default()).unwrap();
        let f = Faults {
            verify_rot: Some((fi, 0, false)),
            ..Faults::default()
        };
        let run = drive(&mut p, &mut w.card, &w.new, &w.new_m, f);
        assert_eq!(
            (p.state(), p.reason()),
            (State::Failed, Reason::BadHash),
            "file {fi}"
        );
        assert!(!run.restarted);
        assert_eq!(w.card, before, "card changed for file {fi}");
    }
}

#[test]
fn a_card_that_corrupts_a_file_after_the_swap_reverts() {
    // The temporary files re-read clean, but the installed copy reads back
    // wrong (a fault in the rename, or a card that lies): the after-swap
    // re-read catches it and the old version is put back (H2).
    let n = world().new.len();
    for fi in 0..n {
        let mut w = world();
        let before = w.card.clone();
        let mut p = offered(&w);
        p.start(OK, Consent::default()).unwrap();
        let f = Faults {
            verify_rot: Some((fi, 0, true)),
            ..Faults::default()
        };
        let run = drive(&mut p, &mut w.card, &w.new, &w.new_m, f);
        assert_eq!(
            (p.state(), p.reason()),
            (State::RolledBack, Reason::BadHash),
            "file {fi}"
        );
        assert!(
            w.card.holds(&w.old),
            "file {fi}: not put back to the old release"
        );
        assert!(w.card.get(&s(PENDING)).is_none());
        assert_eq!(w.card.get(&s(INSTALLED)), Some(&w.old_m), "file {fi}");
        assert!(w.card.user_files_untouched(&before));
        for path in w.new.keys().filter(|x| !w.old.contains_key(*x)) {
            assert!(w.card.get(path).is_none(), "file {fi}: {path} left");
        }
        // The revert happens during install, before the restart into the new
        // build, so the still-running old build needs no restart.
        assert!(!run.restarted, "file {fi}");
    }
}

#[test]
fn a_card_that_cannot_be_read_back_installs_nothing() {
    // The before-swap re-read cannot open a temporary file (a card read
    // error): nothing is installed (H2). Modelled by removing the file the
    // Verify action names before it is read.
    let mut w = world();
    let before = w.card.clone();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    // Drive by hand up to the first Verify, drop its file, then verify_failed.
    loop {
        let a = p.next(OK);
        match a.kind {
            Kind::Download => {
                w.card.files.insert(
                    s(a.path()),
                    w.new.values().nth(usize::from(a.index)).unwrap().clone(),
                );
                let d = w.new.values().nth(usize::from(a.index)).unwrap().clone();
                for c in d.chunks(17) {
                    if !p.is_downloading() {
                        break;
                    }
                    p.data(c, OK).unwrap();
                }
                p.file_end().unwrap();
            }
            Kind::Verify => {
                w.card.files.remove(&s(a.path()));
                p.verify_failed().unwrap();
                break;
            }
            _ => panic!("unexpected {:?} before any verify", a.kind),
        }
    }
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!((p.state(), p.reason()), (State::Failed, Reason::BadHash));
    assert_eq!(w.card, before);
}

#[test]
fn nothing_starts_without_a_touch_and_a_valid_signature() {
    let w = world();
    let mut p = planner();
    assert_eq!(p.next(OK).kind, Kind::None);
    // A manifest by another key: refused before any download.
    let bad = signed(&body(5, "release", 0, &w.new), &other_secret());
    assert!(matches!(
        p.offer(&bad, None, 0),
        Err(PlanError::Manifest(_))
    ));
    assert_eq!(p.state(), State::Idle);
    assert_eq!(p.start(OK, Consent::default()), Err(PlanError::NoOffer));
    assert_eq!(p.next(OK).kind, Kind::None);
    // A good one is only offered until the operator starts it.
    p.offer(&w.new_m, None, 0).unwrap();
    assert_eq!(p.state(), State::Offer);
    assert_eq!(p.next(OK).kind, Kind::None);
}

#[test]
fn a_single_bad_byte_anywhere_installs_nothing() {
    let w0 = world();
    let files: Vec<usize> = w0.new.values().map(Vec::len).collect();
    for (fi, &len) in files.iter().enumerate() {
        for off in [0, 1, len / 2, len - 1] {
            let mut w = world();
            let before = w.card.clone();
            let mut p = offered(&w);
            p.start(OK, Consent::default()).unwrap();
            let f = Faults {
                corrupt: Some((fi, off)),
                ..Faults::default()
            };
            let run = drive(&mut p, &mut w.card, &w.new, &w.new_m, f);
            assert_eq!(p.state(), State::Failed, "file {fi} byte {off}");
            assert_eq!(p.reason(), Reason::BadHash);
            assert!(!run.restarted);
            whole(&w.card, &before, &w.old, &w.old_m, &w.new);
            assert_eq!(w.card, before, "card changed for file {fi} byte {off}");
            // Stopped at the bad file: no later downloads.
            assert_eq!(run.downloads_started, fi + 1);
        }
    }
}

#[test]
fn a_cut_or_long_download_installs_nothing() {
    let w0 = world();
    let n = w0.new.len();
    for fi in 0..n {
        for f in [
            Faults {
                cut: Some((fi, 0)),
                ..Faults::default()
            },
            Faults {
                cut: Some((fi, 50)),
                ..Faults::default()
            },
            Faults {
                long: Some(fi),
                ..Faults::default()
            },
        ] {
            let mut w = world();
            let before = w.card.clone();
            let mut p = offered(&w);
            p.start(OK, Consent::default()).unwrap();
            drive(&mut p, &mut w.card, &w.new, &w.new_m, f);
            assert_eq!(p.state(), State::Failed);
            assert!(matches!(p.reason(), Reason::Cut | Reason::TooLong));
            assert_eq!(w.card, before);
        }
    }
}

#[test]
fn a_short_file_reported_complete_is_refused() {
    let mut w = world();
    let before = w.card.clone();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    let a = p.next(OK);
    assert_eq!(a.kind, Kind::Download);
    w.card.files.insert(s(a.path()), vec![1, 2, 3]);
    p.data(&[1, 2, 3], OK).unwrap();
    p.file_end().unwrap();
    loop {
        let a = p.next(OK);
        if a.kind == Kind::None {
            break;
        }
        assert!(w.card.apply(&a, &w.new_m));
        p.done(true).unwrap();
    }
    assert_eq!((p.state(), p.reason()), (State::Failed, Reason::Cut));
    assert_eq!(w.card, before);
}

#[test]
fn retry_after_a_failure_installs() {
    let mut w = world();
    let before = w.card.clone();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    drive(
        &mut p,
        &mut w.card,
        &w.new,
        &w.new_m,
        Faults {
            corrupt: Some((2, 9)),
            ..Faults::default()
        },
    );
    assert_eq!(p.state(), State::Failed);
    p.start(OK, Consent::default()).unwrap();
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!(p.state(), State::Done);
    whole(&w.card, &before, &w.new, &w.new_m, &w.old);
}

#[test]
fn low_battery_or_transmitting_refuses_to_start() {
    let w = world();
    let mut p = offered(&w);
    assert_eq!(
        p.start(
            Cond {
                battery_ok: false,
                transmitting: false
            },
            Consent::default()
        ),
        Err(PlanError::LowBattery)
    );
    assert_eq!(
        p.start(
            Cond {
                battery_ok: true,
                transmitting: true
            },
            Consent::default()
        ),
        Err(PlanError::Transmitting)
    );
    assert_eq!(p.state(), State::Offer);
    assert_eq!(p.next(OK).kind, Kind::None);
}

#[test]
fn transmitting_during_the_download_stops_it() {
    let n = world().new.len();
    for t in 0..=n {
        let mut w = world();
        let before = w.card.clone();
        let mut p = offered(&w);
        p.start(OK, Consent::default()).unwrap();
        drive(
            &mut p,
            &mut w.card,
            &w.new,
            &w.new_m,
            Faults {
                tx_from: Some(t),
                ..Faults::default()
            },
        );
        assert_eq!(
            (p.state(), p.reason()),
            (State::Failed, Reason::Transmitting),
            "tx from {t}"
        );
        assert_eq!(w.card, before);
    }
}

#[test]
fn low_battery_during_the_download_stops_it() {
    let mut w = world();
    let before = w.card.clone();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    let a = p.next(OK);
    w.card.files.insert(s(a.path()), vec![0; 10]);
    p.data(
        &[0; 10],
        Cond {
            battery_ok: false,
            transmitting: false,
        },
    )
    .unwrap();
    loop {
        let a = p.next(OK);
        if a.kind == Kind::None {
            break;
        }
        assert!(w.card.apply(&a, &w.new_m));
        p.done(true).unwrap();
    }
    assert_eq!((p.state(), p.reason()), (State::Failed, Reason::LowBattery));
    assert_eq!(w.card, before);
}

#[test]
fn the_operator_can_stop_the_download() {
    let mut w = world();
    let before = w.card.clone();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    let a = p.next(OK);
    w.card.files.insert(s(a.path()), vec![0; 10]);
    p.data(&[0; 10], OK).unwrap();
    p.abort().unwrap();
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!((p.state(), p.reason()), (State::Failed, Reason::Aborted));
    assert_eq!(w.card, before);
}

#[test]
fn downgrade_same_and_other_channel_need_the_operators_choice() {
    let w = world();
    // Older.
    let mut p = Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        9,
        Channel::Release,
        false,
    );
    assert_eq!(p.offer(&w.new_m, None, 0), Ok(Verdict::Older));
    assert_eq!(
        p.start(OK, Consent::default()),
        Err(PlanError::NeedsOlderConsent)
    );
    assert!(p
        .start(
            OK,
            Consent {
                older_or_same: true,
                other_channel: false
            }
        )
        .is_ok());
    // Same.
    let mut p = Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        5,
        Channel::Release,
        false,
    );
    assert_eq!(p.offer(&w.new_m, None, 0), Ok(Verdict::Same));
    assert_eq!(
        p.start(OK, Consent::default()),
        Err(PlanError::NeedsOlderConsent)
    );
    // Other channel.
    let mut p = Planner::new(&[test_pk()], TEST_MODEL.as_bytes(), 4, Channel::Beta, false);
    assert_eq!(p.offer(&w.new_m, None, 0), Ok(Verdict::OtherChannel));
    assert_eq!(
        p.start(
            OK,
            Consent {
                older_or_same: true,
                other_channel: false
            }
        ),
        Err(PlanError::NeedsChannelConsent)
    );
    assert!(p
        .start(
            OK,
            Consent {
                older_or_same: false,
                other_channel: true
            }
        )
        .is_ok());
    // Too old to update from: refused whatever the operator says.
    let too = signed(&body(9, "release", 6, &w.new), &test_secret());
    let mut p = planner();
    assert_eq!(p.offer(&too, None, 0), Ok(Verdict::TooOld));
    assert_eq!(
        p.start(
            OK,
            Consent {
                older_or_same: true,
                other_channel: true
            }
        ),
        Err(PlanError::TooOld)
    );
}

#[test]
fn automatic_check_only_when_on_and_once_a_day() {
    let w = world();
    let mut p = planner();
    assert!(!p.check_due(0), "OFF by default");
    p.set_auto_check(true);
    assert!(p.check_due(1000));
    p.offer(&w.new_m, None, 1000).unwrap();
    assert!(!p.check_due(1000 + 3600));
    assert!(p.check_due(1000 + 86_400));
    // A refused manifest also counts as a check.
    let mut p = Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        4,
        Channel::Release,
        true,
    );
    let _ = p.offer(b"junk", None, 5);
    assert!(!p.check_due(10));
    // The clock may wrap.
    let mut p = Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        4,
        Channel::Release,
        true,
    );
    p.offer(&w.new_m, None, u32::MAX - 10).unwrap();
    assert!(!p.check_due(100));
    assert!(p.check_due(86_400));
}

/// Any card action failing ends with one whole release on the card.
#[test]
fn a_card_error_at_any_step_leaves_one_whole_release() {
    let mut w = world();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    let total = drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default())
        .actions
        .iter()
        .filter(|a| a.kind != Kind::Download)
        .count();
    for k in 0..total {
        let mut w = world();
        let before = w.card.clone();
        let mut p = offered(&w);
        p.start(OK, Consent::default()).unwrap();
        drive(
            &mut p,
            &mut w.card,
            &w.new,
            &w.new_m,
            Faults {
                card_fail: Some(k),
                ..Faults::default()
            },
        );
        match p.state() {
            State::Done => whole(&w.card, &before, &w.new, &w.new_m, &w.old),
            State::Failed | State::RolledBack => {
                assert!(w.card.holds(&w.old), "step {k}: not the old release");
                assert!(w.card.get(&s(PENDING)).is_none(), "step {k}");
                assert!(
                    w.card.temps().is_empty() || p.state() == State::Failed,
                    "step {k}"
                );
                assert!(w.card.user_files_untouched(&before));
                for path in w.new.keys().filter(|x| !w.old.contains_key(*x)) {
                    assert!(w.card.get(path).is_none(), "step {k}: {path} left");
                }
                assert_eq!(w.card.get(&s(INSTALLED)), Some(&w.old_m), "step {k}");
            }
            st => panic!("step {k}: {st:?}"),
        }
    }
}

/// Power cut before any card action, then the next start: the card holds
/// one whole release and INSTALLD.TXT says which.
#[test]
fn a_power_cut_at_any_step_is_recovered() {
    let mut w = world();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    let total = drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default())
        .actions
        .len();
    let mut saw_new = false;
    let mut saw_old = false;
    for k in 0..total {
        let mut w = world();
        let before = w.card.clone();
        let mut p = offered(&w);
        p.start(OK, Consent::default()).unwrap();
        let run = drive(
            &mut p,
            &mut w.card,
            &w.new,
            &w.new_m,
            Faults {
                power_cut: Some(k),
                ..Faults::default()
            },
        );
        assert!(run.powered_off);
        // Next start.
        let mut q = planner();
        if let Some(pend) = w.card.get(&s(PENDING)).cloned() {
            let inst = w.card.get(&s(INSTALLED)).cloned();
            let prev = w.card.get(&s(PREVIOUS)).cloned();
            q.recover(&pend, inst.as_deref(), prev.as_deref()).unwrap();
            let r = drive(&mut q, &mut w.card, &w.new, &w.new_m, Faults::default());
            assert!(r.restarted, "cut {k}");
            assert_eq!(q.state(), State::Done, "cut {k}");
        }
        // Temporary downloads may be left by a cut during the download
        // (harmless: overwritten next time); everything else is whole.
        for t in w.card.temps() {
            w.card.files.remove(&t);
        }
        if w.card.holds(&w.new) {
            saw_new = true;
            whole(&w.card, &before, &w.new, &w.new_m, &w.old);
        } else {
            saw_old = true;
            assert!(w.card.holds(&w.old), "cut {k}: a mix of releases");
            assert!(w.card.get(&s(PENDING)).is_none());
            assert!(w.card.user_files_untouched(&before));
            for path in w.new.keys().filter(|x| !w.old.contains_key(*x)) {
                assert!(w.card.get(path).is_none(), "cut {k}: {path} left");
            }
            // INSTALLD.TXT says the old release (it may be gone only if the
            // cut came between its two bookkeeping renames; never wrong).
            if let Some(m) = w.card.get(&s(INSTALLED)) {
                assert_eq!(m, &w.old_m, "cut {k}");
            }
        }
    }
    assert!(saw_new && saw_old);
}

/// A power cut during recovery itself is recovered the same way.
#[test]
fn a_power_cut_during_recovery_is_recovered() {
    // Cut the update half way through the swap.
    let mut w0 = world();
    let mut p = offered(&w0);
    p.start(OK, Consent::default()).unwrap();
    let acts = drive(&mut p, &mut w0.card, &w0.new, &w0.new_m, Faults::default()).actions;
    let mid_swap = acts.iter().position(|a| a.kind == Kind::Rename).unwrap() + 3;
    for k in 0..30 {
        let mut w = world();
        let mut p = offered(&w);
        p.start(OK, Consent::default()).unwrap();
        drive(
            &mut p,
            &mut w.card,
            &w.new,
            &w.new_m,
            Faults {
                power_cut: Some(mid_swap),
                ..Faults::default()
            },
        );
        let pend = w.card.get(&s(PENDING)).cloned().unwrap();
        let inst = w.card.get(&s(INSTALLED)).cloned();
        let mut q = planner();
        q.recover(&pend, inst.as_deref(), None).unwrap();
        let r = drive(
            &mut q,
            &mut w.card,
            &w.new,
            &w.new_m,
            Faults {
                power_cut: Some(k),
                ..Faults::default()
            },
        );
        if r.powered_off {
            let pend = w.card.get(&s(PENDING)).cloned();
            let inst = w.card.get(&s(INSTALLED)).cloned();
            let prev = w.card.get(&s(PREVIOUS)).cloned();
            if let Some(pend) = pend {
                let mut q = planner();
                q.recover(&pend, inst.as_deref(), prev.as_deref()).unwrap();
                drive(&mut q, &mut w.card, &w.new, &w.new_m, Faults::default());
            }
        }
        assert!(w.card.holds(&w.old), "recovery cut {k}");
        assert!(w.card.get(&s(PENDING)).is_none());
        assert!(w.card.temps().is_empty());
    }
}

#[test]
fn a_half_saved_pending_is_only_deleted() {
    let mut w = world();
    let before = w.card.clone();
    let half = &w.new_m[..w.new_m.len() / 2];
    w.card.files.insert(s(PENDING), half.to_vec());
    let mut q = planner();
    q.recover(half, w.card.get(&s(INSTALLED)).map(Vec::as_slice), None)
        .unwrap();
    let r = drive(&mut q, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!(q.state(), State::Idle);
    assert!(!r.restarted);
    assert_eq!(w.card, before);
}

#[test]
fn rollback_puts_the_previous_release_back() {
    let mut w = world();
    let before = w.card.clone();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!(p.state(), State::Done);
    // After the restart, the new release runs.
    let mut q = Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        5,
        Channel::Release,
        false,
    );
    let inst = w.card.get(&s(INSTALLED)).cloned().unwrap();
    let prev = w.card.get(&s(PREVIOUS)).cloned().unwrap();
    assert_eq!(
        q.rollback(
            &inst,
            &prev,
            Cond {
                battery_ok: false,
                transmitting: false
            }
        ),
        Err(PlanError::LowBattery)
    );
    assert_eq!(
        q.rollback(
            &inst,
            &prev,
            Cond {
                battery_ok: true,
                transmitting: true
            }
        ),
        Err(PlanError::Transmitting)
    );
    q.rollback(&inst, &prev, OK).unwrap();
    let r = drive(&mut q, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert!(r.restarted);
    assert_eq!(q.state(), State::Done);
    whole(&w.card, &before, &w.old, &w.old_m, &w.new);
    // Nothing more to go back to.
    assert!(w.card.get(&s(PREVIOUS)).is_none());
}

#[test]
fn rollback_power_cut_at_any_step_is_recovered() {
    let mut w0 = world();
    let mut p = offered(&w0);
    p.start(OK, Consent::default()).unwrap();
    drive(&mut p, &mut w0.card, &w0.new, &w0.new_m, Faults::default());
    let updated = w0.card.clone();
    let inst = updated.get(&s(INSTALLED)).cloned().unwrap();
    let prev = updated.get(&s(PREVIOUS)).cloned().unwrap();
    let mut q = planner();
    q.rollback(&inst, &prev, OK).unwrap();
    let mut c = updated.clone();
    let total = drive(&mut q, &mut c, &w0.new, &w0.new_m, Faults::default())
        .actions
        .len();
    for k in 0..total {
        let mut card = updated.clone();
        let mut q = planner();
        q.rollback(&inst, &prev, OK).unwrap();
        drive(
            &mut q,
            &mut card,
            &w0.new,
            &w0.new_m,
            Faults {
                power_cut: Some(k),
                ..Faults::default()
            },
        );
        if let Some(pend) = card.get(&s(PENDING)).cloned() {
            let i = card.get(&s(INSTALLED)).cloned();
            let pv = card.get(&s(PREVIOUS)).cloned();
            let mut r = planner();
            r.recover(&pend, i.as_deref(), pv.as_deref()).unwrap();
            drive(&mut r, &mut card, &w0.new, &w0.new_m, Faults::default());
        }
        // Either the rollback had not begun changing anything, or it is
        // complete: never a mix.
        assert!(card.holds(&w0.new) || card.holds(&w0.old), "cut {k}");
        if card.holds(&w0.old) {
            assert_eq!(card.get(&s(INSTALLED)), Some(&w0.old_m), "cut {k}");
            assert!(card.get("IC-705/APPS/HAMCLOCK.BIN").is_none());
        } else {
            assert_eq!(card.get(&s(INSTALLED)), Some(&w0.new_m), "cut {k}");
        }
        assert!(card.get(&s(PENDING)).is_none());
    }
}

#[test]
fn rollback_refused_when_a_kept_file_is_missing() {
    let mut w = world();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    w.card.files.remove("IC-705/DSPPROG.PBI");
    let after = w.card.clone();
    let inst = w.card.get(&s(INSTALLED)).cloned().unwrap();
    let prev = w.card.get(&s(PREVIOUS)).cloned().unwrap();
    let mut q = planner();
    q.rollback(&inst, &prev, OK).unwrap();
    let r = drive(&mut q, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!(
        (q.state(), q.reason()),
        (State::Idle, Reason::NotRestorable)
    );
    assert!(!r.restarted);
    assert_eq!(w.card, after);
}

#[test]
fn rollback_needs_two_signed_manifests() {
    let w = world();
    let mut q = planner();
    assert_eq!(
        q.rollback(&w.new_m, b"junk", OK),
        Err(PlanError::NothingToRollBack)
    );
    let forged = signed(&body(4, "release", 0, &w.old), &other_secret());
    assert_eq!(
        q.rollback(&w.new_m, &forged, OK),
        Err(PlanError::NothingToRollBack)
    );
    assert_eq!(q.state(), State::Idle);
}

#[test]
fn calls_out_of_turn_are_refused() {
    let w = world();
    let mut p = offered(&w);
    assert_eq!(p.done(true), Err(PlanError::Unexpected));
    assert_eq!(p.data(&[1], OK), Err(PlanError::Unexpected));
    assert_eq!(p.file_end(), Err(PlanError::Unexpected));
    assert_eq!(p.download_failed(), Err(PlanError::Unexpected));
    p.start(OK, Consent::default()).unwrap();
    assert_eq!(p.offer(&w.new_m, None, 0), Err(PlanError::Busy));
    assert_eq!(p.start(OK, Consent::default()), Err(PlanError::Busy));
    let a = p.next(OK);
    assert_eq!(p.next(OK), a, "the same action while outstanding");
    assert_eq!(
        p.done(true),
        Err(PlanError::Unexpected),
        "a download ends with file_end"
    );
}
