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

#[derive(Clone)]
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

// ---------------------------------------------------------------------
// The way back, as the firmware walks it: KEPT.TXT given first, whatever
// manifests the card has (docs/UPDATE_MANIFEST.md "Going back").

use update::plan::{KEPT, KEPT_MAX, MIXED, TRIAL, TRYCOUNT};

/// The whole name of a kept copy.
fn kept_name(path: &str) -> String {
    let n = path.len();
    format!("{}P{}", &path[..n - 3], &path[n - 3..n - 1])
}

fn planner5() -> Planner {
    Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        5,
        Channel::Release,
        false,
    )
}

/// `world`, updated to release 5; `record`: with the old release's
/// INSTALLD.TXT on the card before, or as a radio before its first online
/// update has it (none).
fn updated(record: bool) -> World {
    static W: std::sync::OnceLock<[World; 2]> = std::sync::OnceLock::new();
    W.get_or_init(|| [make_updated(false), make_updated(true)])[usize::from(record)].clone()
}

fn make_updated(record: bool) -> World {
    let mut w = world();
    if !record {
        w.card.files.remove(&s(INSTALLED));
    }
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!(p.state(), State::Done);
    w.card.files.insert(s(TRYCOUNT), b"2".to_vec());
    w
}

/// Go back from the card as it is.
fn go_back(w: &mut World, trial: bool, f: Faults) -> (Result<(), PlanError>, Planner, bool) {
    let mut q = planner5();
    let get = |c: &Card, p: &[u8]| c.get(&s(p)).cloned().unwrap_or_default();
    q.set_kept(&get(&w.card, KEPT));
    let (i, v) = (get(&w.card, INSTALLED), get(&w.card, PREVIOUS));
    let r = if trial {
        q.trial_rollback(&i, &v, OK)
    } else {
        q.rollback(&i, &v, OK)
    };
    let mut again = false;
    if r.is_ok() {
        again = drive(&mut q, &mut w.card, &w.new, &w.new_m, f).restarted;
    }
    (r, q, again)
}

/// The next start's recovery, if one is due.
fn next_start(w: &mut World, f: Faults) -> Option<(State, Reason, bool)> {
    next_start_reads(w, f).map(|(s, r, again, _)| (s, r, again))
}

/// next_start, and how many whole-file reads it asked for.
fn next_start_reads(w: &mut World, f: Faults) -> Option<(State, Reason, bool, usize)> {
    let pend = w.card.get(&s(PENDING)).cloned()?;
    let mut q = planner();
    if let Some(k) = w.card.get(&s(KEPT)).cloned() {
        q.set_kept(&k);
    }
    let i = w.card.get(&s(INSTALLED)).cloned();
    let v = w.card.get(&s(PREVIOUS)).cloned();
    q.recover(&pend, i.as_deref(), v.as_deref()).unwrap();
    let r = drive(&mut q, &mut w.card, &w.new, &w.new_m, f);
    Some((q.state(), q.reason(), r.restarted, r.reads))
}

/// The old release whole, no mark of an update left.
fn back_to_old(w: &World, record: bool) {
    assert!(w.card.holds(&w.old), "not the old release");
    for p in w.new.keys().filter(|p| !w.old.contains_key(*p)) {
        assert!(w.card.get(p).is_none(), "{p} left");
    }
    for m in [PENDING, PREVIOUS, TRIAL, TRYCOUNT] {
        assert!(w.card.get(&s(m)).is_none(), "{} left", s(m));
    }
    let want = record.then_some(&w.old_m);
    assert_eq!(w.card.get(&s(INSTALLED)), want);
}

#[test]
fn the_first_online_update_can_be_gone_back_from() {
    // C1: no INSTALLD.TXT before it, so no PREVIOUS.TXT after it.
    for trial in [false, true] {
        for record in [false, true] {
            let mut w = updated(record);
            assert_eq!(w.card.get(&s(PREVIOUS)).is_some(), record);
            let (r, q, again) = go_back(&mut w, trial, Faults::default());
            assert_eq!(r, Ok(()));
            assert_eq!(q.state(), State::Done);
            assert!(again);
            back_to_old(&w, record);
            assert!(w.card.get(&s(KEPT)).is_none());
            // Nothing more to go back to.
            let (r, _, _) = go_back(&mut w, trial, Faults::default());
            assert_eq!(r, Err(PlanError::NothingToRollBack));
        }
    }
}

#[test]
fn a_hand_copied_old_version_is_what_going_back_gives() {
    // The card's INSTALLD.TXT says release 4, but the owner had put his own
    // APP.BIN over it before the update: his is what comes back.
    let mut w = world();
    w.card
        .put_by_hand("IC-705/APP.BIN", b"the owner's own build");
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    let (r, q, _) = go_back(&mut w, true, Faults::default());
    assert_eq!((r, q.state()), (Ok(()), State::Done));
    assert_eq!(
        w.card.get("IC-705/APP.BIN").map(Vec::as_slice),
        Some(&b"the owner's own build"[..])
    );
    assert_eq!(
        w.card.get("IC-705/DSPPROG.BIN"),
        w.old.get("IC-705/DSPPROG.BIN")
    );
}

#[test]
fn a_failed_write_anywhere_while_going_back_is_done_again_at_the_next_start() {
    // H-E: PENDING.TXT stays until every file is back.
    for trial in [false, true] {
        for record in [false, true] {
            let mut w = updated(record);
            let _ = go_back(&mut w, trial, Faults::default());
            let mut broken = 0;
            for k in 0..60 {
                let mut w = updated(record);
                let f = Faults {
                    card_fail: Some(k),
                    ..Faults::default()
                };
                let (_, q, _) = go_back(&mut w, trial, f);
                if w.card.holds(&w.new) && w.card.get(&s(INSTALLED)) == Some(&w.new_m) {
                    // The mark itself failed: nothing changed.
                    assert_eq!((q.state(), q.reason()), (State::Idle, Reason::CardError));
                    continue;
                }
                if q.state() == State::Broken {
                    broken += 1;
                    assert!(w.card.get(&s(PENDING)).is_some(), "write {k}: PENDING gone");
                    // It may fail there again, any number of times.
                    let st = next_start(&mut w, f);
                    assert!(st.is_some());
                    next_start(&mut w, Faults::default());
                }
                back_to_old(&w, record);
            }
            assert!(broken > 10, "{broken}");
        }
    }
}

#[test]
fn a_file_not_read_once_while_going_back_is_done_again_at_the_next_start() {
    // Never a mix with its marks gone: not one app or map of the new
    // release stays behind because the card missed one read.
    for trial in [false, true] {
        for record in [false, true] {
            let mut broken = 0;
            for k in 0..40 {
                let mut w = updated(record);
                let f = Faults {
                    read_fail: Some(k),
                    ..Faults::default()
                };
                let (_, q, _) = go_back(&mut w, trial, f);
                if q.state() == State::Idle {
                    assert_eq!(q.reason(), Reason::NotRestorable, "read {k}");
                    assert!(w.card.holds(&w.new));
                    continue;
                }
                if q.state() == State::Broken {
                    broken += 1;
                    assert!(w.card.get(&s(PENDING)).is_some(), "read {k}");
                    next_start(&mut w, f); // and once more there
                    next_start(&mut w, Faults::default());
                }
                back_to_old(&w, record);
            }
            assert!(broken > 3, "{broken}");
        }
    }
}

#[test]
fn a_power_cut_anywhere_while_going_back_is_done_again_at_the_next_start() {
    for trial in [false, true] {
        for record in [false, true] {
            for k in 0..90 {
                for j in [0, 1, 2, 3, 5, 8, 13, 21, 34, 1000] {
                    let mut w = updated(record);
                    let cut = |k| Faults {
                        power_cut: Some(k),
                        ..Faults::default()
                    };
                    let _ = go_back(&mut w, trial, cut(k));
                    if w.card.get(&s(PENDING)).is_none() && w.card.get(&s(TRIAL)).is_some() {
                        assert!(w.card.holds(&w.new), "cut {k}");
                        assert_eq!(w.card.get(&s(INSTALLED)), Some(&w.new_m));
                        break;
                    }
                    next_start(&mut w, cut(j)); // and cut again
                    next_start(&mut w, Faults::default());
                    back_to_old(&w, record);
                }
            }
        }
    }
}

#[test]
fn an_update_failing_or_cut_anywhere_is_undone_with_or_without_a_record() {
    for record in [false, true] {
        for k in 0..120 {
            for cut in [false, true] {
                let mut w = world();
                if !record {
                    w.card.files.remove(&s(INSTALLED));
                }
                let mut p = offered(&w);
                p.start(OK, Consent::default()).unwrap();
                let f = Faults {
                    card_fail: (!cut).then_some(k),
                    power_cut: cut.then_some(k),
                    ..Faults::default()
                };
                drive(&mut p, &mut w.card, &w.new, &w.new_m, f);
                next_start(&mut w, Faults::default());
                for t in w.card.temps() {
                    w.card.files.remove(&t); // DOWNLOAD.TXT's work
                }
                if w.card.get(&s(INSTALLED)) == Some(&w.new_m) {
                    assert!(w.card.holds(&w.new), "{k} {cut}");
                    assert!(w.card.get(&s(PENDING)).is_none());
                } else {
                    back_to_old(&w, record);
                }
            }
        }
    }
}

#[test]
fn a_file_that_went_bad_in_the_swap_never_stays_whatever_cuts_the_way_back() {
    // M-C: the after-swap check comes before the commit, so PENDING.TXT is
    // still there while the old release is put back.
    for bad in ["IC-705/APP.NBI", "IC-705/DSPPROG.NBI", "IC-705/WORLD.NMA"] {
        for k in 0..140 {
            let mut w = world();
            let mut p = offered(&w);
            p.start(OK, Consent::default()).unwrap();
            // Up to the first action after the swap's mark, then the card
            // turns one stored byte.
            let to_mark = {
                let mut w2 = world();
                let mut p2 = offered(&w2);
                p2.start(OK, Consent::default()).unwrap();
                let a = drive(&mut p2, &mut w2.card, &w2.new, &w2.new_m, Faults::default()).actions;
                a.iter().position(|a| a.kind == Kind::SavePending).unwrap() + 1
            };
            let f = |n| Faults {
                power_cut: Some(n),
                ..Faults::default()
            };
            drive(&mut p, &mut w.card, &w.new, &w.new_m, f(to_mark));
            w.card.files.get_mut(bad).unwrap()[3] ^= 0x40;
            drive(&mut p, &mut w.card, &w.new, &w.new_m, f(k));
            next_start(&mut w, Faults::default());
            back_to_old(&w, true);
        }
    }
}

#[test]
fn a_kept_copy_that_went_bad_is_never_put_back() {
    // M-B: checked against what the file was, with nothing changed.
    for record in [false, true] {
        for trial in [false, true] {
            for f in ["IC-705/APP.BIN", "IC-705/WORLD.MAP"] {
                let mut w = updated(record);
                w.card.files.get_mut(&kept_name(f)).unwrap()[5] ^= 1;
                let before = w.card.clone();
                let (r, q, again) = go_back(&mut w, trial, Faults::default());
                assert_eq!(r, Ok(()));
                assert_eq!(
                    (q.state(), q.reason()),
                    (State::Idle, Reason::NotRestorable)
                );
                assert!(!again);
                assert_eq!(w.card, before);
            }
        }
    }
    // Without KEPT.TXT, PREVIOUS.TXT's word is what it is checked against.
    let mut w = updated(true);
    w.card.files.remove(&s(KEPT));
    w.card.files.get_mut("IC-705/APP.PBI").unwrap()[5] ^= 1;
    let (_, q, _) = go_back(&mut w, false, Faults::default());
    assert_eq!(q.reason(), Reason::NotRestorable);
}

#[test]
fn a_kept_copy_made_wrong_stops_the_swap() {
    // The card stores the kept copy of file 0 wrong: seen before the file
    // it was made from is replaced.
    let mut w = world();
    let mut p = offered(&w);
    p.start(OK, Consent::default()).unwrap();
    let acts = {
        let mut w2 = world();
        let mut p2 = offered(&w2);
        p2.start(OK, Consent::default()).unwrap();
        drive(&mut p2, &mut w2.card, &w2.new, &w2.new_m, Faults::default()).actions
    };
    let at = acts
        .iter()
        .position(|a| a.kind == Kind::MoveIfExists)
        .unwrap()
        + 1;
    drive(
        &mut p,
        &mut w.card,
        &w.new,
        &w.new_m,
        Faults {
            power_cut: Some(at),
            ..Faults::default()
        },
    );
    let name = s(acts[at - 1].path2());
    // On the radio the file itself is copied, not renamed: still there.
    let live = s(acts[at - 1].path());
    w.card.files.insert(live.clone(), w.old[&live].clone());
    w.card.files.get_mut(&name).unwrap()[0] ^= 1;
    drive(&mut p, &mut w.card, &w.new, &w.new_m, Faults::default());
    assert_eq!(
        (p.state(), p.reason()),
        (State::RolledBack, Reason::CardError)
    );
    back_to_old(&w, true);
}

#[test]
fn the_owners_own_file_is_never_overwritten_without_his_touch() {
    // H-B. A cut swap at every point, then the owner copies a program file
    // of his own there: it stays, the marks go, nothing restarts.
    let mine = b"a newer build, copied by hand".to_vec();
    for core in ["IC-705/APP.BIN", "IC-705/DSPPROG.BIN"] {
        let mut seen = 0;
        for k in 0..120 {
            let mut w = world();
            let mut p = offered(&w);
            p.start(OK, Consent::default()).unwrap();
            let f = Faults {
                power_cut: Some(k),
                ..Faults::default()
            };
            drive(&mut p, &mut w.card, &w.new, &w.new_m, f);
            if w.card.get(&s(PENDING)).is_none() {
                continue;
            }
            seen += 1;
            w.card.put_by_hand(core, &mine);
            let all: Vec<_> = w.new.keys().map(|p| w.card.get(p).cloned()).collect();
            let (st, why, again) = next_start(&mut w, Faults::default()).unwrap();
            assert_eq!((st, why), (State::Idle, Reason::Replaced), "cut {k}");
            assert!(!again);
            let after: Vec<_> = w.new.keys().map(|p| w.card.get(p).cloned()).collect();
            assert_eq!(all, after, "cut {k}: a file changed");
            assert!(w.card.get(&s(PENDING)).is_none());
            assert!(w.card.get(&s(TRIAL)).is_none());
            assert!(w.card.temps().is_empty());
            assert!(w.card.get(&s(INSTALLED)).is_some());
        }
        assert!(seen > 20, "{seen}");
    }
    // The rollback of a trial: a map of the owner's stays, the rest goes back.
    let mut w = updated(true);
    w.card.put_by_hand("IC-705/WORLD.MAP", &mine);
    let (_, q, _) = go_back(&mut w, true, Faults::default());
    assert_eq!(q.state(), State::Done);
    assert_eq!(w.card.get("IC-705/WORLD.MAP"), Some(&mine));
    assert_eq!(w.card.get("IC-705/APP.BIN"), w.old.get("IC-705/APP.BIN"));
    // GO BACK, which he asked for, puts the old version back whole.
    let mut w = updated(true);
    w.card.put_by_hand("IC-705/APP.BIN", &mine);
    let (_, q, _) = go_back(&mut w, false, Faults::default());
    assert_eq!(q.state(), State::Done);
    back_to_old(&w, true);
}

#[test]
fn a_trial_ends_when_the_owner_replaces_a_core_file() {
    let check = |w: &mut World| {
        let mut q = planner5();
        let t = w.card.get(&s(TRIAL)).cloned().unwrap();
        q.trial_check(&t).unwrap();
        let r = drive(&mut q, &mut w.card, &w.new, &w.new_m, Faults::default());
        assert!(!r.restarted);
        assert_eq!(q.state(), State::Idle);
        q.reason()
    };
    let mut w = updated(true);
    let before = w.card.clone();
    assert_eq!(check(&mut w), Reason::None);
    assert_eq!(w.card, before, "still on trial, nothing touched");
    // A map of his own does not end it.
    w.card.put_by_hand("IC-705/WORLD.MAP", b"mine");
    assert_eq!(check(&mut w), Reason::None);
    for core in ["IC-705/APP.BIN", "IC-705/DSPPROG.BIN"] {
        let mut w = updated(true);
        w.card.put_by_hand(core, b"mine");
        assert_eq!(check(&mut w), Reason::Replaced);
        assert!(w.card.get(&s(TRIAL)).is_none());
        assert!(w.card.get(&s(TRYCOUNT)).is_none());
        assert_eq!(w.card.get(core).map(Vec::as_slice), Some(&b"mine"[..]));
        // GO BACK by hand is still there.
        let (_, q, _) = go_back(&mut w, false, Faults::default());
        assert_eq!(q.state(), State::Done);
        back_to_old(&w, true);
    }
    let mut q = planner5();
    assert!(matches!(
        q.trial_check(b"junk"),
        Err(PlanError::Manifest(_))
    ));
}

#[test]
fn a_kept_text_that_is_cut_damaged_or_anothers_is_not_used() {
    let w = updated(false);
    let good = w.card.get(&s(KEPT)).cloned().unwrap();
    let mut q = planner5();
    assert!(q.set_kept(&good));
    for n in 0..good.len() {
        assert!(!q.set_kept(&good[..n]), "cut at {n}");
        let mut b = good.clone();
        b[n] ^= 1;
        assert!(!q.set_kept(&b), "byte {n}");
    }
    // Another release's record: as none.
    let mut w2 = updated(false);
    let other = manifest(6, &w2.new);
    w2.card.files.insert(s(INSTALLED), other);
    let (r, _, _) = go_back(&mut w2, false, Faults::default());
    assert_eq!(r, Err(PlanError::NothingToRollBack));
    // The largest there can be fits.
    let names: Vec<String> = (0..update::manifest::MAX_FILES)
        .map(|i| format!("IC-705/APPS/A{i}.BIN"))
        .collect();
    let names: Vec<&str> = names.iter().map(String::as_str).collect();
    let big = release(5, &names);
    let line = 10 + 1 + 64 + 1;
    assert!(75 + big.len() * line + 69 <= KEPT_MAX);
}

#[test]
fn a_model_name_too_long_accepts_nothing_and_going_back_checks_the_model() {
    let w = world();
    let long = signed(
        &body(5, "release", 0, &w.new).replace("model IC-705", "model ABCDEFGHIJKLMNOP"),
        &test_secret(),
    );
    let mut p = Planner::new(
        &[test_pk()],
        b"ABCDEFGHIJKLMNOPQ",
        4,
        Channel::Release,
        false,
    );
    assert_eq!(p.offer(&long, None, 0), Err(PlanError::WrongModel));
    let other = signed(
        &body(5, "release", 0, &w.new).replace("model IC-705", "model IC-7110"),
        &test_secret(),
    );
    let mut q = planner5();
    assert_eq!(q.rollback(&other, &w.old_m, OK), Err(PlanError::WrongModel));
    assert_eq!(q.rollback(&w.new_m, &other, OK), Err(PlanError::WrongModel));
}

#[test]
fn a_cut_then_a_file_not_read_in_the_repair_never_leaves_a_mix() {
    // Re-review B2: a core file the repairing start cannot read was taken
    // for the owner's own, and the marks dropped with half the files back.
    // Every cut x every read, for an install, GO BACK and a trial's own way
    // back, the old files the update's or copied by hand.
    let whole = |w: &World| {
        let set = |r: &Release| {
            let all: std::collections::BTreeSet<_> = w.old.keys().chain(w.new.keys()).collect();
            all.iter().all(|p| w.card.get(p.as_str()) == r.get(*p))
        };
        set(&w.old) || set(&w.new)
    };
    let mut stopped = 0;
    for op in 0..3 {
        for by_hand in [false, true] {
            for record in [false, true] {
                for k in 0.. {
                    let mut w = if op == 0 { world() } else { updated(record) };
                    if op == 0 && !record {
                        w.card.files.remove(&s(INSTALLED));
                    }
                    if by_hand && op == 0 {
                        w.card.hand.extend(w.old.keys().cloned());
                    }
                    let cut = Faults {
                        power_cut: Some(k),
                        ..Faults::default()
                    };
                    let done = if op == 0 {
                        let mut p = offered(&w);
                        p.start(OK, Consent::default()).unwrap();
                        !drive(&mut p, &mut w.card, &w.new, &w.new_m, cut).powered_off
                    } else {
                        go_back(&mut w, op == 2, cut).2
                    };
                    if done {
                        break;
                    }
                    if w.card.get(&s(PENDING)).is_none() {
                        continue;
                    }
                    for n in 0.. {
                        let mut v = w.clone();
                        let f = Faults {
                            read_fail: Some(n),
                            ..Faults::default()
                        };
                        let reads = next_start_reads(&mut v, f).unwrap().3;
                        if v.card.get(&s(PENDING)).is_some() {
                            stopped += 1;
                        } else {
                            assert!(whole(&v), "{op} {by_hand} {record} cut {k} read {n}: a mix");
                        }
                        next_start(&mut v, Faults::default());
                        assert!(whole(&v), "{op} {by_hand} {record} cut {k} read {n}: a mix");
                        assert!(v.card.get(&s(PENDING)).is_none());
                        if reads <= n {
                            break;
                        }
                    }
                }
            }
        }
    }
    assert!(stopped > 100, "{stopped}");
}

#[test]
fn going_back_refused_leaves_the_offer_as_it_was() {
    let mut w = updated(true);
    let six = manifest(6, &w.new);
    let mut q = planner5();
    q.offer(&six, None, 0).unwrap();
    // No PREVIOUS, no KEPT; then another model; then too low a battery.
    assert_eq!(
        q.rollback(&w.new_m, b"", OK),
        Err(PlanError::NothingToRollBack)
    );
    let other = signed(
        &body(5, "release", 0, &w.new).replace("model IC-705", "model IC-7110"),
        &test_secret(),
    );
    assert_eq!(q.rollback(&w.new_m, &other, OK), Err(PlanError::WrongModel));
    assert_eq!(q.state(), State::Offer);
    assert_eq!(q.offered().map(|m| m.seq), Some(6));
    q.start(OK, Consent::default()).unwrap();
    drive(&mut q, &mut w.card, &w.new, &six, Faults::default());
    assert_eq!(q.state(), State::Done);
    assert_eq!(w.card.get(&s(INSTALLED)), Some(&six));
}

#[test]
fn a_kept_text_that_says_nothing_changed_is_no_way_back() {
    // Whole by its checksum, but what it names is what is installed:
    // refused, with the way back unspent; PREVIOUS, if there, is used.
    use webptt::sha256::Sha256;
    let hex = |b: &[u8]| {
        let mut h = Sha256::new();
        h.update(b);
        h.finish()
            .iter()
            .map(|x| format!("{x:02x}"))
            .collect::<String>()
    };
    for record in [false, true] {
        let mut w = updated(record);
        let mut t = format!("SBXKEPT 1 {}\n", hex(&w.new_m));
        for d in w.new.values() {
            t += &format!("{} {}\n", d.len(), hex(d));
        }
        t += &format!("sum {}\n", hex(t.as_bytes()));
        w.card.files.insert(s(KEPT), t.into_bytes());
        let before = w.card.clone();
        let (r, q, _) = go_back(&mut w, false, Faults::default());
        if record {
            assert_eq!((r, q.state()), (Ok(()), State::Done));
            back_to_old(&w, true);
        } else {
            assert_eq!(r, Err(PlanError::NothingToRollBack));
            assert_eq!(w.card, before);
        }
    }
}

#[test]
fn a_new_file_left_because_nothing_said_what_was_there_is_told() {
    let mut told = 0;
    for k in 0..120 {
        let mut w = world();
        w.card.files.remove(&s(INSTALLED));
        let mut p = offered(&w);
        p.start(OK, Consent::default()).unwrap();
        let f = Faults {
            power_cut: Some(k),
            ..Faults::default()
        };
        drive(&mut p, &mut w.card, &w.new, &w.new_m, f);
        w.card.files.remove(&s(KEPT));
        let Some((st, why, _)) = next_start(&mut w, Faults::default()) else {
            continue;
        };
        assert_eq!(st, State::Done);
        assert!(w.card.holds(&w.old), "cut {k}");
        let left = w
            .new
            .keys()
            .any(|p| !w.old.contains_key(p) && w.card.get(p).is_some());
        assert_eq!(why == Reason::Leftover, left, "cut {k}");
        assert_eq!(w.card.get(&s(MIXED)).is_some(), left, "cut {k}");
        told += usize::from(left);
    }
    assert!(told > 0);
}

#[test]
fn a_planner_made_in_place_does_not_depend_on_what_was_there() {
    use std::mem::MaybeUninit;
    let w = world();
    for fill in [0u8, 0xA5, 0xFF] {
        let mut slot: Box<MaybeUninit<Planner>> = Box::new(MaybeUninit::uninit());
        // SAFETY: plain bytes into the box's own memory.
        unsafe { slot.as_mut_ptr().write_bytes(fill, 1) };
        let mut card = w.card.clone();
        let p = Planner::init_in(
            &mut slot,
            &[test_pk()],
            TEST_MODEL.as_bytes(),
            4,
            Channel::Release,
            false,
        );
        assert_eq!((p.state(), p.reason()), (State::Idle, Reason::None));
        assert_eq!(p.progress(), (0, 0));
        assert!(p.offered().is_none());
        p.offer(&w.new_m, card.get(&s(INSTALLED)).map(Vec::as_slice), 0)
            .unwrap();
        p.start(OK, Consent::default()).unwrap();
        drive(p, &mut card, &w.new, &w.new_m, Faults::default());
        assert_eq!(p.state(), State::Done);
        assert!(card.holds(&w.new));
    }
}

/// The same, and the power goes again at any action of the start that mends
/// it: MIXED.TXT is there before PENDING.TXT goes, so it is still told.
#[test]
fn a_new_file_left_is_told_after_a_second_cut_too() {
    let mut told = 0;
    for k in 0..120 {
        for j in 0..60 {
            let mut w = world();
            w.card.files.remove(&s(INSTALLED));
            let mut p = offered(&w);
            p.start(OK, Consent::default()).unwrap();
            let f = Faults {
                power_cut: Some(k),
                ..Faults::default()
            };
            drive(&mut p, &mut w.card, &w.new, &w.new_m, f);
            w.card.files.remove(&s(KEPT));
            let f = Faults {
                power_cut: Some(j),
                ..Faults::default()
            };
            if next_start(&mut w, f).is_none() {
                break;
            }
            while next_start(&mut w, Faults::default()).is_some() {}
            assert!(w.card.holds(&w.old), "cut {k}, {j}");
            let left = w
                .new
                .keys()
                .any(|p| !w.old.contains_key(p) && w.card.get(p).is_some());
            assert!(
                !left || w.card.get(&s(MIXED)).is_some(),
                "cut {k}, {j}: not told"
            );
            told += usize::from(left);
        }
    }
    assert!(told > 0);
}
