//! The sweep stays inside its limits, keys and unkeys correctly, and the
//! analysis finds a dip in a made-up antenna response.
use antenna::analysis::summarize;
use antenna::sweep::{Cmd, Error, Plan, Range, State, Sweep, MAX_ON_AIR_MS};

const TWO_M: Range = Range {
    low_hz: 144_000_000,
    high_hz: 148_000_000,
};
const SEVENTY_CM: Range = Range {
    low_hz: 420_000_000,
    high_hz: 450_000_000,
};
const ALLOWED: [Range; 2] = [TWO_M, SEVENTY_CM];

/// A made-up antenna: SWR (tenths) is 10 at `f0` and rises with distance.
fn response(f: u32, f0: u32) -> u16 {
    let d = f.abs_diff(f0) / 25_000; // one tenth every 25 kHz
    (10 + d).min(200) as u16
}

/// Run a sweep against `meter(freq)`, answering what the radio would.
fn run(plan: Plan, meter: impl Fn(u32) -> u16) -> (Sweep, Vec<Cmd>) {
    let mut s = Sweep::new();
    s.start(plan);
    let (mut f, mut cmds) = (0u32, Vec::new());
    for _ in 0..100_000 {
        match s.tick(5, meter(f)) {
            Cmd::Idle => {}
            c => {
                if let Cmd::Key(hz) = c {
                    f = hz;
                }
                cmds.push(c);
            }
        }
        if cmds.last() == Some(&Cmd::Unkey) {
            break;
        }
    }
    (s, cmds)
}

#[test]
fn plan_refuses_what_is_out_of_bounds() {
    let ok = Plan::new(144_000_000, 146_000_000, 41, 30, &ALLOWED);
    assert!(ok.is_ok());
    // Not in any allowed range, or straddling two.
    assert_eq!(
        Plan::new(100_000_000, 101_000_000, 11, 30, &ALLOWED),
        Err(Error::OutsideAllowed)
    );
    assert_eq!(
        Plan::new(147_000_000, 421_000_000, 11, 30, &ALLOWED),
        Err(Error::OutsideAllowed)
    );
    // Nothing allowed means nothing sent.
    assert_eq!(
        Plan::new(144_000_000, 146_000_000, 41, 30, &[]),
        Err(Error::OutsideAllowed)
    );
    // Bad shape, and too much carrier.
    assert_eq!(
        Plan::new(146_000_000, 144_000_000, 41, 30, &ALLOWED),
        Err(Error::BadShape)
    );
    assert_eq!(
        Plan::new(144_000_000, 146_000_000, 1, 30, &ALLOWED),
        Err(Error::BadShape)
    );
    assert_eq!(
        Plan::new(144_000_000, 146_000_000, 102, 30, &ALLOWED),
        Err(Error::BadShape)
    );
    assert_eq!(
        Plan::new(144_000_000, 146_000_000, 101, 100, &ALLOWED),
        Err(Error::TooLong)
    );
    let p = Plan::new(144_000_000, 146_000_000, 100, 100, &ALLOWED).unwrap();
    assert!(p.points as u32 * p.settle_ms as u32 <= MAX_ON_AIR_MS);
}

#[test]
fn frequencies_cover_the_sweep_in_order() {
    let p = Plan::new(144_000_000, 148_000_000, 41, 30, &ALLOWED).unwrap();
    assert_eq!(p.freq_hz(0), 144_000_000);
    assert_eq!(p.freq_hz(40), 148_000_000);
    assert!((1..41).all(|i| p.freq_hz(i) > p.freq_hz(i - 1)));
}

#[test]
fn sweep_keys_every_point_inside_the_plan_and_ends_unkeyed() {
    let plan = Plan::new(144_000_000, 146_000_000, 21, 30, &ALLOWED).unwrap();
    let (s, cmds) = run(plan, |f| response(f, 145_000_000));
    assert_eq!(s.state(), State::Done);
    // One key per point, in order, then exactly one unkey, last.
    let keys: Vec<u32> = cmds
        .iter()
        .filter_map(|c| if let Cmd::Key(f) = c { Some(*f) } else { None })
        .collect();
    assert_eq!(keys.len(), 21);
    assert!(keys
        .iter()
        .all(|&f| (144_000_000..=146_000_000).contains(&f)));
    assert!(keys.windows(2).all(|w| w[1] > w[0]));
    assert_eq!(cmds.iter().filter(|c| **c == Cmd::Unkey).count(), 1);
    assert_eq!(cmds.last(), Some(&Cmd::Unkey));
    // Each reading is taken at its own point's frequency.
    for (i, &r) in s.readings().iter().enumerate() {
        assert_eq!(r, response(plan.freq_hz(i), 145_000_000));
    }
}

#[test]
fn analysis_finds_the_dip_and_its_width() {
    let plan = Plan::new(144_000_000, 148_000_000, 81, 30, &ALLOWED).unwrap();
    let (s, _) = run(plan, |f| response(f, 146_000_000));
    let sum = summarize(&plan, s.readings()).unwrap();
    assert!(sum.min_hz.abs_diff(146_000_000) <= 50_000);
    assert!(sum.min_swr_x10 <= 11);
    // Less than 2:1 over a stretch around the dip, narrower for 1.5:1.
    assert!(sum.bw_2_hz > sum.bw_15_hz && sum.bw_15_hz > 0);
    assert!(!sum.bw_2_clipped);
}

#[test]
fn a_dip_at_the_edge_is_reported_clipped() {
    let plan = Plan::new(144_000_000, 148_000_000, 81, 30, &ALLOWED).unwrap();
    let (s, _) = run(plan, |f| response(f, 144_000_000));
    let sum = summarize(&plan, s.readings()).unwrap();
    assert!(sum.bw_2_clipped);
    // A response that is never under 2:1 has no 2:1 width.
    let (s, _) = run(plan, |_| 35);
    assert_eq!(summarize(&plan, s.readings()).unwrap().bw_2_hz, 0);
    assert!(summarize(&plan, &[]).is_none());
}

#[test]
fn no_antenna_stops_the_sweep_early_and_unkeys() {
    let plan = Plan::new(144_000_000, 148_000_000, 81, 30, &ALLOWED).unwrap();
    let (s, cmds) = run(plan, |_| 999);
    assert_eq!(s.state(), State::Tripped);
    assert!(
        s.readings().len() < 10,
        "stopped after {}",
        s.readings().len()
    );
    assert_eq!(cmds.last(), Some(&Cmd::Unkey));
}

#[test]
fn abort_unkeys_once() {
    let plan = Plan::new(144_000_000, 148_000_000, 81, 30, &ALLOWED).unwrap();
    let mut s = Sweep::new();
    assert_eq!(s.tick(5, 10), Cmd::Idle); // nothing running, nothing sent
    s.start(plan);
    assert!(matches!(s.tick(5, 10), Cmd::Key(_)));
    s.abort();
    assert_eq!(s.state(), State::Aborted);
    assert_eq!(s.tick(5, 10), Cmd::Unkey);
    assert_eq!(s.tick(5, 10), Cmd::Idle);
}
