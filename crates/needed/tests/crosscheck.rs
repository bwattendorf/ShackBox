//! One log through both counters: `awards::tracker` (what the AWARDS app
//! uses) must credit a contact exactly where `needed::classify` does (the
//! rules the main program's `needed` store counts by). This is the single
//! source of the award rules; the tracker may not have a rule of its own.
//!
//! Calls are made up (K1ABC and friends). DXCC, state, zone and grid are
//! set on each contact, so the tracker needs no prefix table; `Contact::new`
//! carries no cross-band and no operating position, so the WAS 50-mile
//! circle passes (the tracker cannot see position anyway).

use awards::band;
use awards::tracker::{Award as T, Awards, Slot};
use awards::{AwardQso, ModeGroup};
use needed::classify::{classify, Contact, Credit};
use needed::rule::Award as N;

type Tracker = Awards<64, 16, 16, 8>;

const USA: u16 = 291;
const GERMANY: u16 = 230;
const FRANCE: u16 = 227;

fn qso(call: &[u8], band: &[u8], mode: &[u8], date: u32) -> AwardQso {
    let mut a = AwardQso::new();
    a.base.call.set_upper(call);
    a.base.band.set_upper(band);
    a.base.mode.set_upper(mode);
    a.base.date = date;
    a.base.time = 120000;
    a
}

/// Does `classify` count this contact for a needed award variant (worked)?
fn classify_counts(q: &AwardQso, a: N) -> bool {
    classify(&Contact::new(q), a.rule(), Credit::Worked).counts()
}

/// Did a fresh tracker credit this one contact in the award's slot?
fn tracker_has(q: &AwardQso, a: T, slot: Slot) -> bool {
    let mut t = Tracker::new();
    t.add(q, None);
    t.count(a, slot, false) > 0
}

/// Compare the tracker and classify on every dimension both can express.
fn check(label: &str, q: &AwardQso) {
    let bs = band::of(q);

    // DXCC: the mixed slot, the three mode slots, and the band slot.
    assert_eq!(
        tracker_has(q, T::Dxcc, Slot::Mixed),
        classify_counts(q, N::DxccMixed),
        "{label}: DXCC mixed"
    );
    assert_eq!(
        tracker_has(q, T::Dxcc, Slot::Mode(ModeGroup::Cw)),
        classify_counts(q, N::DxccCw),
        "{label}: DXCC CW"
    );
    assert_eq!(
        tracker_has(q, T::Dxcc, Slot::Mode(ModeGroup::Phone)),
        classify_counts(q, N::DxccPhone),
        "{label}: DXCC phone"
    );
    assert_eq!(
        tracker_has(q, T::Dxcc, Slot::Mode(ModeGroup::Data)),
        classify_counts(q, N::DxccDigital),
        "{label}: DXCC data"
    );
    if let Some(b) = bs {
        // A non-satellite band credit comes from DXCC Mixed; the satellite
        // band slot from DXCC Satellite (the two never both apply to one b).
        let want = classify_counts(q, N::DxccMixed) || classify_counts(q, N::DxccSat);
        assert_eq!(
            tracker_has(q, T::Dxcc, Slot::Band(b)),
            want,
            "{label}: DXCC band {b}"
        );
    }

    // WAS: the mixed slot and the mode slots.
    assert_eq!(
        tracker_has(q, T::Was, Slot::Mixed),
        classify_counts(q, N::WasMixed),
        "{label}: WAS mixed"
    );
    assert_eq!(
        tracker_has(q, T::Was, Slot::Mode(ModeGroup::Cw)),
        classify_counts(q, N::WasCw),
        "{label}: WAS CW"
    );
    assert_eq!(
        tracker_has(q, T::Was, Slot::Mode(ModeGroup::Phone)),
        classify_counts(q, N::WasPhone),
        "{label}: WAS phone"
    );
    assert_eq!(
        tracker_has(q, T::Was, Slot::Mode(ModeGroup::Data)),
        classify_counts(q, N::WasDigital),
        "{label}: WAS data"
    );

    // WAZ (one variant).
    assert_eq!(
        tracker_has(q, T::Waz, Slot::Mixed),
        classify_counts(q, N::Waz),
        "{label}: WAZ"
    );

    // VUCC: the band slot.
    if let Some(b) = bs {
        assert_eq!(
            tracker_has(q, T::Vucc, Slot::Band(b)),
            classify_counts(q, N::Vucc),
            "{label}: VUCC band {b}"
        );
    }

    // IOTA, POTA hunter, SOTA chaser.
    assert_eq!(
        tracker_has(q, T::Iota, Slot::Mixed),
        classify_counts(q, N::Iota),
        "{label}: IOTA"
    );
    assert_eq!(
        tracker_has(q, T::PotaHunter, Slot::Mixed),
        classify_counts(q, N::PotaHunter),
        "{label}: POTA hunter"
    );
    assert_eq!(
        tracker_has(q, T::SotaChaser, Slot::Mixed),
        classify_counts(q, N::SotaChaser),
        "{label}: SOTA chaser"
    );

    // Activators: the tracker counts valid activations (10 / 4 contacts), so
    // after one contact compare "progress started" with classify's credit.
    let act_started = |sota: bool| {
        let mut t = Tracker::new();
        t.add(q, None);
        let r = if sota {
            q.my_sota.as_bytes()
        } else {
            q.my_pota.as_bytes()
        };
        !r.is_empty() && t.activation_progress(sota, r, q.base.date) > 0
    };
    assert_eq!(
        act_started(false),
        classify_counts(q, N::PotaActivator),
        "{label}: POTA activator"
    );
    assert_eq!(
        act_started(true),
        classify_counts(q, N::SotaActivator),
        "{label}: SOTA activator"
    );
}

#[test]
fn tracker_credits_a_contact_where_classify_does() {
    // 1: plain HF data contact in the USA.
    let mut a = qso(b"K1ABC", b"20M", b"FT8", 20261102);
    a.dxcc = USA;
    a.state.set_upper(b"CA");
    a.cqz = 3;
    check("1 20m ft8 CA", &a);

    // 2: 2 m digital voice with a grid (VUCC, phone).
    let mut a = qso(b"W1ABC", b"2M", b"DSTAR", 20261102);
    a.dxcc = USA;
    a.state.set_upper(b"VT");
    a.base.grid.set_upper(b"FN34");
    check("2 2m dstar VT", &a);

    // 3: 60 m — in no ARRL award, but POTA counts at a park.
    let mut a = qso(b"K4ABC", b"60M", b"SSB", 20261102);
    a.dxcc = USA;
    a.state.set_upper(b"GA");
    a.cqz = 5;
    a.pota.set_upper(b"US-1234");
    check("3 60m ssb GA park", &a);

    // 4: satellite — only its own slot.
    let mut a = qso(b"W5ABC", b"2M", b"FM", 20261102);
    a.dxcc = USA;
    a.state.set_upper(b"TX");
    a.cqz = 4;
    a.base.grid.set_upper(b"EM12");
    a.prop.set_upper(b"SAT");
    a.sat.set_upper(b"SO-50");
    check("4 satellite", &a);

    // 5: SSTV is image, never data.
    let mut a = qso(b"K8ABC", b"20M", b"SSTV", 20261102);
    a.dxcc = USA;
    a.state.set_upper(b"OH");
    a.cqz = 4;
    check("5 20m sstv OH", &a);

    // 6: aeronautical mobile counts for nothing.
    let mut a = qso(b"K5ABC/AM", b"6M", b"SSB", 20261102);
    a.dxcc = USA;
    a.state.set_upper(b"TX");
    a.cqz = 4;
    a.base.grid.set_upper(b"EM12");
    check("6 /AM", &a);

    // 7: maritime mobile — nothing except VUCC (which allows /MM).
    let mut a = qso(b"K1ABC/MM", b"2M", b"SSB", 20261102);
    a.dxcc = USA;
    a.cqz = 5;
    a.base.grid.set_upper(b"FN41");
    check("7 /MM", &a);

    // 8: DC counts for WAS as Maryland.
    let mut a = qso(b"K3ABC", b"40M", b"SSB", 20261102);
    a.dxcc = USA;
    a.state.set_upper(b"DC");
    a.cqz = 5;
    check("8 DC", &a);

    // 9: CW before 1975 — DXCC mixed, not DXCC CW.
    let mut a = qso(b"F1ABC", b"20M", b"CW", 19740601);
    a.dxcc = FRANCE;
    a.cont.set_upper(b"EU");
    a.cqz = 14;
    check("9 1974 cw", &a);

    // 10: a VUCC grid before 1983 — DXCC digital, not VUCC.
    let mut a = qso(b"K5ABC", b"6M", b"FT8", 19820601);
    a.dxcc = USA;
    a.state.set_upper(b"TX");
    a.cqz = 4;
    a.base.grid.set_upper(b"EM12");
    check("10 1982 6m vucc", &a);

    // 11: IOTA.
    let mut a = qso(b"G4ABC", b"20M", b"SSB", 20261102);
    a.dxcc = GERMANY;
    a.cont.set_upper(b"EU");
    a.cqz = 14;
    a.iota.set_upper(b"EU-005");
    check("11 iota", &a);

    // 12: POTA/SOTA activator and SOTA chaser.
    let mut a = qso(b"K1ABC", b"40M", b"CW", 20261102);
    a.dxcc = USA;
    a.state.set_upper(b"NH");
    a.cqz = 5;
    a.my_pota.set_upper(b"US-1234");
    a.my_sota.set_upper(b"W1/XX-001");
    a.sota.set_upper(b"W2/XX-002");
    check("12 activators", &a);

    // 13: WAZ on 60 m and via satellite — neither counts.
    let mut a = qso(b"K1ABC", b"60M", b"CW", 20261102);
    a.dxcc = USA;
    a.cqz = 5;
    check("13 60m waz", &a);
    let mut a = qso(b"W5ABC", b"2M", b"FM", 20261102);
    a.dxcc = USA;
    a.cqz = 4;
    a.prop.set_upper(b"SAT");
    a.sat.set_upper(b"SO-50");
    check("13b sat waz", &a);
}
