#![allow(clippy::unwrap_used, clippy::indexing_slicing)]
//! Memory: the planner's size, and a whole check-and-update fitting in a
//! small thread stack (on the PC; the ARM's frames differ).

mod common;
use common::*;
use update::{Channel, Consent, Planner, State};

#[test]
fn sizes() {
    let p = std::mem::size_of::<Planner>();
    let m = std::mem::size_of::<update::Manifest>();
    println!("Planner {p} bytes, Manifest {m} bytes");
    // Two manifests of 64 files; the firmware asks for its size at run time
    // (sbx_upd_work_size) and takes it from the heap while updating.
    assert!(p < 14 * 1024, "Planner {p}");
}

#[test]
fn a_whole_update_fits_in_a_24k_stack() {
    // A core install (APP.BIN + DSPPROG.BIN), so the trial path runs too;
    // BOOT.BIN is never updated online (H1).
    let old = release(1, &["IC-705/APP.BIN", "IC-705/DSPPROG.BIN"]);
    let new = release(2, &["IC-705/APP.BIN", "IC-705/DSPPROG.BIN"]);
    let om = manifest(1, &old);
    let nm = manifest(2, &new);
    let mut card = Card::with_release(&old, Some(&om));
    // The planner itself lives in the firmware's heap, not on the stack.
    let mut p = Box::new(Planner::new(
        &[test_pk()],
        TEST_MODEL.as_bytes(),
        1,
        Channel::Release,
        false,
    ));
    let h = std::thread::Builder::new()
        .stack_size(24 * 1024)
        .spawn(move || {
            p.offer(&nm, Some(&om), 0).unwrap();
            p.start(OK, Consent::default()).unwrap();
            drive(&mut p, &mut card, &new, &nm, Faults::default());
            p.state()
        })
        .unwrap();
    assert_eq!(h.join().unwrap(), State::Done);
}
