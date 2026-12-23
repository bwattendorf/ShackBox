//! The SWPC readers on small made-up files laid out as SWPC publishes them
//! (tests/data, listed in docs/PROVENANCE.md).

use hamclock::solar::{
    daily_geomag_txt, daily_solar_txt, f107_json, kp_json, xray_json, At, Solar, Xray,
};
use hamclock::time::unix;

const KP_OBJ: &[u8] = include_bytes!("data/kp_objects.json");
const KP_ROWS: &[u8] = include_bytes!("data/kp_rows.json");
const F107: &[u8] = include_bytes!("data/f107.json");
const XRAY: &[u8] = include_bytes!("data/xray.json");
const DSI: &[u8] = include_bytes!("data/daily-solar-indices.txt");
const DGI: &[u8] = include_bytes!("data/daily-geomagnetic-indices.txt");

fn t(y: i32, m: u32, d: u32, h: u32, mi: u32) -> u32 {
    unix(y, m, d, h, mi, 0).unwrap()
}

#[test]
fn kp_from_both_layouts() {
    // The newest Kp that is not missing (-1.00 at 00:00 is skipped).
    let s = kp_json(KP_OBJ).unwrap();
    assert_eq!(
        s.kp_x100,
        Some(At {
            v: 167,
            t: t(2026, 12, 17, 21, 0)
        })
    );
    assert_eq!((s.sfi_x10, s.ssn, s.a, s.xray), (None, None, None, None));
    // Rows with a header row, quoted numbers, out of order.
    let s = kp_json(KP_ROWS).unwrap();
    assert_eq!(
        s.kp_x100,
        Some(At {
            v: 467,
            t: t(2026, 12, 17, 21, 0)
        })
    );
}

#[test]
fn flux_newest_of_the_day() {
    let s = f107_json(F107).unwrap();
    assert_eq!(
        s.sfi_x10,
        Some(At {
            v: 910,
            t: t(2026, 12, 17, 22, 0)
        })
    );
    // Another frequency's row is not taken.
    let other = br#"[{"time_tag":"2026-12-18T00:00:00","frequency":1415,"flux":50.0}]"#;
    assert!(f107_json(other).is_none());
}

#[test]
fn xray_long_band_only() {
    let s = xray_json(XRAY).unwrap();
    assert_eq!(
        s.xray,
        Some(At {
            v: Xray {
                letter: b'M',
                tenths: 56
            },
            t: t(2026, 12, 18, 11, 10)
        })
    );
}

#[test]
fn daily_text_files() {
    let s = daily_solar_txt(DSI).unwrap();
    let day = t(2026, 12, 17, 0, 0);
    assert_eq!(s.sfi_x10, Some(At { v: 920, t: day }));
    assert_eq!(s.ssn, Some(At { v: 37, t: day }));
    let g = daily_geomag_txt(DGI).unwrap();
    // 12-18's A is not in yet (-1): 12-17's 5. Its newest Kp: 12:00-15:00 UTC.
    assert_eq!(g.a, Some(At { v: 5, t: day }));
    assert_eq!(
        g.kp_x100,
        Some(At {
            v: 33,
            t: t(2026, 12, 18, 12, 0)
        })
    );
}

#[test]
fn all_merged() {
    let mut s = Solar::new();
    for f in [
        kp_json(KP_OBJ),
        f107_json(F107),
        xray_json(XRAY),
        daily_solar_txt(DSI),
        daily_geomag_txt(DGI),
    ] {
        s.merge(&f.unwrap());
    }
    // The 22:00 flux is newer than the daily file's 00:00 value.
    assert_eq!(s.sfi_x10.map(|v| v.v), Some(910));
    // The geomagnetic file's 12:00 Kp is newer than the JSON's 21:00.
    assert_eq!(s.kp_x100.map(|v| v.v), Some(33));
    assert_eq!(s.ssn.map(|v| v.v), Some(37));
    assert_eq!(s.a.map(|v| v.v), Some(5));
    assert_eq!(s.xray.map(|v| (v.v.letter, v.v.tenths)), Some((b'M', 56)));
}

#[test]
fn wrong_or_broken_files_are_refused_not_misread() {
    // Each reader given another file's text.
    assert!(daily_solar_txt(KP_OBJ).is_none());
    assert!(daily_geomag_txt(DSI).is_none());
    assert!(kp_json(F107).is_none());
    assert!(kp_json(DSI).is_none());
    assert!(xray_json(KP_OBJ).is_none());
    assert!(daily_solar_txt(b"#\n:x\n\n").is_none(), "no data line");
    // Every cut of the JSON files is refused or gives only values present in
    // the whole file; never a panic.
    let whole = [kp_json(KP_OBJ), f107_json(F107), xray_json(XRAY)];
    type Reader = fn(&[u8]) -> Option<Solar>;
    let readers: [Reader; 3] = [kp_json, f107_json, xray_json];
    for ((f, r), w) in [KP_OBJ, F107, XRAY].iter().zip(readers).zip(whole) {
        for n in 0..f.len() {
            if let Some(s) = r(&f[..n]) {
                assert!(n >= f.len() - 2, "a cut JSON file is refused (cut at {n})");
                assert_eq!(Some(s), w);
            }
        }
    }
    // A cut text file gives only values of lines it holds whole.
    for n in 0..DSI.len() {
        if let Some(s) = daily_solar_txt(&DSI[..n]) {
            assert!(
                s.sfi_x10.is_none_or(|v| [1010, 970, 920].contains(&v.v)),
                "cut at {n}"
            );
            assert!(
                s.ssn.is_none_or(|v| [55, 41, 37].contains(&v.v)),
                "cut at {n}"
            );
        }
    }
    for n in 0..DGI.len() {
        if let Some(s) = daily_geomag_txt(&DGI[..n]) {
            assert!(s.a.is_none_or(|v| [7, 5].contains(&v.v)), "cut at {n}");
            assert!(
                s.kp_x100.is_none_or(|v| v.t <= t(2026, 12, 18, 12, 0)),
                "cut at {n}"
            );
        }
    }
    // Every flipped byte of the text files: no panic.
    for f in [DSI, DGI] {
        for i in 0..f.len() {
            let mut g = f.to_vec();
            g[i] ^= 0x55;
            let _ = daily_solar_txt(&g);
            let _ = daily_geomag_txt(&g);
        }
    }
}

/// Real SWPC files, read in place: `HAMCLOCK_SWPC_DIR=dir cargo test -p
/// hamclock -- --ignored` with the five files under their SWPC names in
/// `dir` (not in the repository). Each must read and give sane values.
#[test]
#[ignore]
fn real_swpc_files() {
    let dir = std::env::var("HAMCLOCK_SWPC_DIR").expect("HAMCLOCK_SWPC_DIR");
    let read = |n: &str| std::fs::read(std::path::Path::new(&dir).join(n)).unwrap();
    let kp = kp_json(&read("noaa-planetary-k-index.json"))
        .expect("k index")
        .kp_x100
        .unwrap();
    let sfi = f107_json(&read("f107_cm_flux.json"))
        .expect("flux")
        .sfi_x10
        .unwrap();
    let x = xray_json(&read("xrays-6-hour.json"))
        .expect("x-ray")
        .xray
        .unwrap();
    let d = daily_solar_txt(&read("daily-solar-indices.txt")).expect("daily solar");
    let g = daily_geomag_txt(&read("daily-geomagnetic-indices.txt")).expect("daily geomagnetic");
    assert!(kp.v <= 900 && (500..=4000).contains(&sfi.v));
    assert!(b"ABCMX".contains(&x.v.letter));
    let (ds, dn, ga, gk) = (
        d.sfi_x10.unwrap(),
        d.ssn.unwrap(),
        g.a.unwrap(),
        g.kp_x100.unwrap(),
    );
    println!(
        "Kp {} at {}, SFI {} at {}, X-ray {}{}.{} at {}, daily SFI {} SSN {} at {}, A {} at {}, Kp {} at {}",
        kp.v, kp.t, sfi.v, sfi.t, x.v.letter as char, x.v.tenths / 10, x.v.tenths % 10, x.t, ds.v, dn.v, ds.t, ga.v, ga.t, gk.v, gk.t
    );
}
