#![allow(clippy::unwrap_used, clippy::expect_used, clippy::indexing_slicing)]
//! The stock plans (crates/civ/src/bandplan.rs) against ShackBox firmware's
//! own transmit table (firmware/src/board/ic705/board_tx_bands_*.h, which
//! firmware/src/drivers/tx_guard.c includes, read as text; the
//! firmware is not changed). Prints every difference by region:
//!
//!     cargo test -p civ --release --test bandplan -- --nocapture
//!
//! The asserts guard only what must hold for safety: ShackBox's default
//! US table never transmits where a stock US radio does not, and its
//! Japanese table never where any stock plan with the same bands does
//! not. Everything else is printed for Bruce (docs/cloud/civ-safety.md).

use civ::bandplan::{
    effective_allows, intersect, plan, plan_for_destination, ranges_allow, Plan, Range,
    DEST_EUROPE, DEST_USA, PLANS, PLAN_NARROWEST,
};

/// Inclusive Hz spans.
type Spans = Vec<(u32, u32)>;

fn spans(rs: &[Range]) -> Spans {
    let mut v: Spans = rs.iter().map(|r| (r.lo, r.hi)).collect();
    v.sort_unstable();
    // Merge touching or overlapping spans.
    let mut out: Spans = Vec::new();
    for (lo, hi) in v {
        match out.last_mut() {
            Some(last) if lo <= last.1.saturating_add(1) => last.1 = last.1.max(hi),
            _ => out.push((lo, hi)),
        }
    }
    out
}

/// What of `a` is not in `b`.
fn minus(a: &Spans, b: &Spans) -> Spans {
    let mut out = Vec::new();
    for &(lo, hi) in a {
        let mut cur = lo;
        let mut done = false;
        for &(blo, bhi) in b {
            if bhi < cur || blo > hi {
                continue;
            }
            if blo > cur {
                out.push((cur, blo - 1));
            }
            if bhi >= hi {
                done = true;
                break;
            }
            cur = bhi + 1;
        }
        if !done && cur <= hi {
            out.push((cur, hi));
        }
    }
    out
}

fn mhz(hz: u32) -> String {
    let s = format!("{}.{:06}", hz / 1_000_000, hz % 1_000_000);
    s.trim_end_matches('0').trim_end_matches('.').to_string()
}

fn show(v: &Spans) -> String {
    if v.is_empty() {
        return "none".into();
    }
    v.iter()
        .map(|&(lo, hi)| format!("{}-{}", mhz(lo), mhz(hi)))
        .collect::<Vec<_>>()
        .join(", ")
}

/// A firmware table, both build variants of any `#if ... #else ... #endif`.
#[derive(Debug)]
struct FwTable {
    name: &'static str,
    /// Bands with the `#if` branch, and with the `#else` branch.
    if_true: Vec<Range>,
    if_false: Vec<Range>,
    flag: Option<String>,
}

/// The entries of a board's band file (firmware/src/board/NAME/
/// board_tx_bands_*.h: entry lines and `#if` lines only, after a comment),
/// which tx_guard.c includes inside its table's initializer.
fn parse_entries(body: &str, name: &'static str) -> FwTable {
    let (mut t, mut f) = (Vec::new(), Vec::new());
    let mut flag = None;
    // 0: both, 1: #if branch, 2: #else branch
    let mut state = 0;
    for line in body.lines() {
        let l = line.trim();
        if let Some(rest) = l.strip_prefix("#if ") {
            flag = Some(rest.trim().to_string());
            state = 1;
            continue;
        }
        if l.starts_with("#else") {
            state = 2;
            continue;
        }
        if l.starts_with("#endif") {
            state = 0;
            continue;
        }
        let Some(inner) = l.strip_prefix('{') else {
            continue;
        };
        let parts: Vec<&str> = inner.split(',').map(str::trim).collect();
        let lo: u32 = parts[0].parse().unwrap();
        let hi: u32 = parts[1].parse().unwrap();
        let nm = parts[2]
            .trim_start_matches('"')
            .split('"')
            .next()
            .unwrap()
            .to_string();
        let r = Range {
            lo,
            hi,
            name: Box::leak(nm.into_boxed_str()),
        };
        if state != 2 {
            t.push(r);
        }
        if state != 1 {
            f.push(r);
        }
    }
    FwTable {
        name,
        if_true: t,
        if_false: f,
        flag,
    }
}

fn firmware() -> (FwTable, FwTable, String) {
    // tx_guard.c takes its entries from the board (docs/PORTING.md): the
    // IC-705's, the default board, are what it transmits by
    let dir = concat!(env!("CARGO_MANIFEST_DIR"), "/../../firmware/src");
    let read = |rel: &str| {
        std::fs::read_to_string(format!("{dir}/{rel}"))
            .unwrap_or_else(|e| panic!("firmware/src/{rel}: {e}"))
    };
    let guard = read("drivers/tx_guard.c");
    for (symbol, file) in [
        ("tx_guard_bands", "board_tx_bands_us.h"),
        ("tx_guard_bands_jp", "board_tx_bands_jp.h"),
    ] {
        assert!(
            guard.contains(&format!("{symbol}[] = {{\n#include \"{file}\"\n}};")),
            "tx_guard.c: {symbol} no longer from {file}"
        );
    }
    let us = read("board/ic705/board_tx_bands_us.h");
    let jp = read("board/ic705/board_tx_bands_jp.h");
    let hdr = read("drivers/tx_guard.h");
    (
        parse_entries(&us, "US (TXG_REGION_US)"),
        parse_entries(&jp, "Japan (TXG_REGION_JP)"),
        hdr,
    )
}

/// The build default of a `#define FLAG n` in the header.
fn default_flag(hdr: &str, flag: &str) -> bool {
    hdr.lines()
        .filter_map(|l| l.trim().strip_prefix("#define "))
        .find_map(|l| l.strip_prefix(flag).map(|v| v.trim() != "0"))
        .unwrap_or(false)
}

fn report(fw: &Spans, label: &str, p: &Plan) -> (Spans, Spans) {
    let stock = spans(p.ranges);
    let extra = minus(fw, &stock);
    let missing = minus(&stock, fw);
    println!("  vs stock plan {} ({}):", p.number, p.region);
    println!(
        "    ShackBox {label} may transmit where stock does NOT: {}",
        show(&extra)
    );
    println!(
        "    stock transmits where ShackBox {label} refuses:     {}",
        show(&missing)
    );
    (extra, missing)
}

#[test]
fn plans_are_sane() {
    assert_eq!(PLANS.len(), 5);
    for p in PLANS {
        for r in p.ranges {
            assert!(r.lo < r.hi, "plan {} {}", p.number, r.name);
        }
        // Sorted and not overlapping.
        for w in p.ranges.windows(2) {
            assert!(
                w[0].hi < w[1].lo,
                "plan {} {} / {}",
                p.number,
                w[0].name,
                w[1].name
            );
        }
        // The shared HF bands are in every plan.
        for f in [
            10_100_000, 14_200_000, 18_100_000, 21_200_000, 24_900_000, 28_500_000,
        ] {
            assert!(p.allows(f, f), "plan {} {f}", p.number);
        }
        // 60 m everywhere but plan 4; 4 m only in plans 2 and 3.
        assert_eq!(p.allows(5_300_000, 5_300_000), p.number != 4);
        assert_eq!(p.allows(70_200_000, 70_200_000), matches!(p.number, 2 | 3));
        // Nothing between the 2 m and 70 cm bands, nothing above 450 MHz.
        assert!(!p.allows(222_000_000, 222_000_000));
        assert!(!p.allows(451_000_000, 451_000_000));
    }
    assert!(plan(1).unwrap().allows(146_520_000, 146_520_000));
    assert!(!plan(0).unwrap().allows(146_520_000, 146_520_000));
    // A span across a gap is not allowed even if both ends are.
    assert!(!plan(1).unwrap().allows(14_300_000, 18_100_000));
}

#[test]
fn span_arithmetic() {
    let a = vec![(10, 20), (30, 40)];
    assert_eq!(
        minus(&a, &vec![(12, 15)]),
        vec![(10, 11), (16, 20), (30, 40)]
    );
    assert_eq!(minus(&a, &vec![(0, 100)]), vec![]);
    assert_eq!(minus(&a, &vec![]), a);
    assert_eq!(minus(&a, &vec![(20, 30)]), vec![(10, 19), (31, 40)]);
    assert_eq!(
        spans(&[
            Range {
                lo: 5,
                hi: 9,
                name: ""
            },
            Range {
                lo: 1,
                hi: 4,
                name: ""
            }
        ]),
        vec![(1, 9)]
    );
}

#[test]
fn firmware_band_table_against_stock() {
    let (us, jp, hdr) = firmware();
    assert!(
        us.if_false.len() >= 12 && jp.if_false.len() >= 15,
        "firmware table parse: {us:?} {jp:?}"
    );
    println!("\nShackBox firmware tx_guard vs stock IC-705 plans (sq6emm FREQUENCY_RANGES.md)");
    println!("Edges inclusive, MHz.");
    for t in [&us, &jp] {
        let variants: Vec<(String, &Vec<Range>)> = match &t.flag {
            Some(flag) if t.if_true != t.if_false => {
                let def = default_flag(&hdr, flag);
                vec![
                    (
                        format!("{flag}=0{}", if def { "" } else { " (default)" }),
                        &t.if_false,
                    ),
                    (
                        format!("{flag}=1{}", if def { " (default)" } else { "" }),
                        &t.if_true,
                    ),
                ]
            }
            _ => vec![("".into(), &t.if_false)],
        };
        for (v, bands) in variants {
            println!("\n{} {v}", t.name);
            let fw = spans(bands);
            for p in PLANS {
                report(&fw, if t.name.starts_with("US") { "US" } else { "JP" }, p);
            }
        }
    }
    println!(
        "\nNo stock plan for Japanese radios is in the source; JP is compared with all five.\n"
    );

    // Safety facts: the default US table is inside stock's US plan, and
    // the Japanese table inside stock plan 0 and plan 1.
    let def420 = us.flag.as_deref().is_some_and(|f| default_flag(&hdr, f));
    let us_default = spans(if def420 { &us.if_true } else { &us.if_false });
    assert_eq!(
        minus(&us_default, &spans(plan(1).unwrap().ranges)),
        vec![],
        "ShackBox US transmits outside stock's US plan"
    );
    let jp_t = spans(&jp.if_false);
    for n in [0, 1] {
        assert_eq!(
            minus(&jp_t, &spans(plan(n).unwrap().ranges)),
            vec![],
            "ShackBox JP outside stock plan {n}"
        );
    }
}

// -- destination code -> stock plan, and the effective (intersected) table.

/// Read one firmware tx_guard table by its C symbol name: its entries are
/// written in tx_guard.c's initializer, or that initializer is one
/// `#include "board_tx_bands_*.h"` of the IC-705's board file.
fn fw_named(symbol: &str, name: &'static str) -> FwTable {
    let dir = concat!(env!("CARGO_MANIFEST_DIR"), "/../../firmware/src");
    let read = |rel: &str| {
        std::fs::read_to_string(format!("{dir}/{rel}"))
            .unwrap_or_else(|e| panic!("firmware/src/{rel}: {e}"))
    };
    let src = read("drivers/tx_guard.c");
    let start = src
        .find(&format!("{symbol}[] = {{"))
        .unwrap_or_else(|| panic!("{symbol} not found"));
    let body = &src[start..];
    let body = &body[..body
        .find("};")
        .unwrap_or_else(|| panic!("{symbol}: no end"))];
    let body = body.split_once('\n').map_or("", |(_, rest)| rest);
    match body
        .trim()
        .strip_prefix("#include \"")
        .and_then(|r| r.strip_suffix('"'))
    {
        Some(file) => parse_entries(&read(&format!("board/ic705/{file}")), name),
        None => parse_entries(body, name),
    }
}

#[test]
fn destination_maps_to_the_right_plan() {
    // The two destinations the source names, and the narrowest plan for
    // every other (unknown) destination.
    assert_eq!(plan_for_destination(DEST_USA).number, 1);
    assert_eq!(plan_for_destination(DEST_EUROPE).number, 0);
    assert_eq!(DEST_USA, 12);
    assert_eq!(DEST_EUROPE, 13);
    for dest in [0u8, 1, 2, 3, 4, 11, 14, 99, 200, 255] {
        assert_eq!(
            plan_for_destination(dest).number,
            PLAN_NARROWEST.number,
            "unknown destination {dest} must get the narrowest plan"
        );
    }
    // The narrowest plan is not one of the five stock plans.
    assert!(!PLANS.iter().any(|p| p.number == PLAN_NARROWEST.number));
}

#[test]
fn narrowest_is_the_intersection_of_all_plans() {
    // Fold the five stock plans together with `intersect` and compare with
    // the hand-written PLAN_NARROWEST, so neither can drift from the other.
    let mut acc: Vec<Range> = PLANS[0].ranges.to_vec();
    for p in PLANS.iter().skip(1) {
        let mut out = vec![
            Range {
                lo: 0,
                hi: 0,
                name: ""
            };
            acc.len() + p.ranges.len()
        ];
        let n = intersect(&acc, p.ranges, &mut out);
        assert!(n <= out.len(), "intersection overflowed the buffer");
        out.truncate(n);
        acc = out;
    }
    let got: Vec<(u32, u32)> = acc.iter().map(|r| (r.lo, r.hi)).collect();
    let want: Vec<(u32, u32)> = PLAN_NARROWEST.ranges.iter().map(|r| (r.lo, r.hi)).collect();
    assert_eq!(
        got, want,
        "PLAN_NARROWEST must equal the live intersection of plans 0..=4"
    );
}

#[test]
fn every_plan_edge_plus_and_minus_one_hz() {
    // The task's edge test: for each plan (the five stock plans and the
    // narrowest), each band [lo,hi] is allowed at lo, at hi and one hertz
    // inside each edge; one hertz outside each edge is refused, unless that
    // hertz happens to fall inside another of the plan's bands (it never
    // does here, but the guard keeps the test honest if the data changes).
    let all: Vec<&Plan> = PLANS
        .iter()
        .chain(std::iter::once(&PLAN_NARROWEST))
        .collect();
    for p in all {
        for band in p.ranges {
            let (lo, hi) = (band.lo, band.hi);
            assert!(
                p.allows(lo, lo),
                "plan {} {} lo inside",
                p.number,
                band.name
            );
            assert!(
                p.allows(hi, hi),
                "plan {} {} hi inside",
                p.number,
                band.name
            );
            assert!(
                p.allows(lo, hi),
                "plan {} {} whole span",
                p.number,
                band.name
            );
            if lo < hi {
                assert!(
                    p.allows(lo + 1, lo + 1),
                    "plan {} {} lo+1 inside",
                    p.number,
                    band.name
                );
                assert!(
                    p.allows(hi - 1, hi - 1),
                    "plan {} {} hi-1 inside",
                    p.number,
                    band.name
                );
            }
            let covers = |f: u32| p.ranges.iter().any(|r| r.lo <= f && f <= r.hi);
            if lo > 0 && !covers(lo - 1) {
                assert!(
                    !p.allows(lo - 1, lo - 1),
                    "plan {} {} lo-1 outside must be refused",
                    p.number,
                    band.name
                );
            }
            if !covers(hi + 1) {
                assert!(
                    !p.allows(hi + 1, hi + 1),
                    "plan {} {} hi+1 outside must be refused",
                    p.number,
                    band.name
                );
            }
        }
    }
}

#[test]
fn effective_table_is_the_intersection_and_never_widens() {
    // For each firmware region table and the stock plan it sits under, the
    // effective transmit table is the intersection: inside the plan AND
    // inside the legal table. It can only be narrower than either.
    let plan0 = plan(0).expect("plan 0");
    let plan1 = plan(1).expect("plan 1");
    let plan2 = plan(2).expect("plan 2");
    let pairs: [(&str, &Plan); 4] = [
        ("tx_guard_bands", plan1),    // US legal table under stock plan 1
        ("tx_guard_bands_eu", plan0), // EU legal table under stock plan 0
        ("tx_guard_bands_uk", plan2), // UK legal table under stock plan 2 (UK/EU + 4 m)
        ("tx_guard_bands_narrow", &PLAN_NARROWEST), // narrow table under the narrowest plan
    ];
    for (symbol, p) in pairs {
        let legal_fw = fw_named(symbol, "region");
        let legal = &legal_fw.if_false; // default build branch
        let mut out = vec![
            Range {
                lo: 0,
                hi: 0,
                name: ""
            };
            legal.len() + p.ranges.len()
        ];
        let n = intersect(p.ranges, legal, &mut out);
        assert!(n <= out.len(), "{symbol}: intersection overflowed");
        out.truncate(n);
        // Every effective range is inside both inputs: nothing was widened.
        for r in &out {
            assert!(
                p.allows(r.lo, r.hi),
                "{symbol}: effective {}-{} outside stock plan {}",
                r.lo,
                r.hi,
                p.number
            );
            assert!(
                ranges_allow(legal, r.lo, r.hi),
                "{symbol}: effective {}-{} outside the legal table",
                r.lo,
                r.hi
            );
        }
        // The firmware's legal table already lies inside its stock plan
        // (the HIGH fix), so here the intersection equals the legal table.
        let eff = spans(&out);
        let leg = spans(legal);
        assert_eq!(eff, leg, "{symbol}: the legal table is already inside stock plan {}, so the effective table equals it", p.number);
        // The point form (effective_allows) agrees with the table form.
        for r in p.ranges {
            for f in [r.lo, r.hi, r.lo.saturating_add(1), r.hi.saturating_sub(1)] {
                let point = effective_allows(p, legal, f, f);
                let in_table = out.iter().any(|e| e.lo <= f && f <= e.hi);
                assert_eq!(point, in_table, "{symbol}: {f} Hz point vs table");
            }
        }
    }
}

#[test]
fn intersect_handles_gaps_and_the_point_form() {
    // A single plan band split by a legal table with a gap gives two
    // effective ranges (as the UK/narrow 70 cm 430-431 / 432-440 does), and
    // a frequency in the gap is refused.
    let plan_band = [Range {
        lo: 430_000_000,
        hi: 440_000_000,
        name: "70 cm",
    }];
    let legal = [
        Range {
            lo: 430_000_000,
            hi: 431_000_000,
            name: "70 cm",
        },
        Range {
            lo: 432_000_000,
            hi: 440_000_000,
            name: "70 cm",
        },
    ];
    let mut out = [Range {
        lo: 0,
        hi: 0,
        name: "",
    }; 4];
    let n = intersect(&plan_band, &legal, &mut out);
    assert_eq!(n, 2);
    assert_eq!((out[0].lo, out[0].hi), (430_000_000, 431_000_000));
    assert_eq!((out[1].lo, out[1].hi), (432_000_000, 440_000_000));
    assert!(ranges_allow(&legal, 430_500_000, 430_500_000));
    assert!(!ranges_allow(&legal, 431_500_000, 431_500_000));
    // A whole span that crosses the legal table's gap is refused as one
    // span, while each piece on its own is allowed. Plan 2 (UK/EU + 4 m)
    // allows the whole 430-440 MHz, so the plan is not what refuses it.
    let plan2 = plan(2).expect("plan 2");
    assert!(plan2.allows(430_000_000, 440_000_000));
    assert!(
        !effective_allows(plan2, &legal, 430_000_000, 440_000_000),
        "a span across the legal gap must be refused"
    );
    assert!(effective_allows(plan2, &legal, 430_500_000, 430_500_000));
    assert!(effective_allows(plan2, &legal, 439_000_000, 439_000_000));
    assert!(!effective_allows(plan2, &legal, 431_500_000, 431_500_000));
    // Empty intersection: disjoint ranges give nothing.
    let a = [Range {
        lo: 1_000,
        hi: 2_000,
        name: "a",
    }];
    let b = [Range {
        lo: 3_000,
        hi: 4_000,
        name: "b",
    }];
    let mut none = [Range {
        lo: 0,
        hi: 0,
        name: "",
    }; 2];
    assert_eq!(intersect(&a, &b, &mut none), 0);
}
