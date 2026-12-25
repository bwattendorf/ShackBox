//! The 38 worked rows of the order, one test each, plus the reason and
//! confirmation cases. Home is in the USA; contacts are LoTW-confirmed
//! unless the row says otherwise. Calls are made up (K1ABC and friends).

use needed::classify::{classify, endorsement_band, was_sticker, Contact, Credit};
use needed::reason::Reason;
use needed::rule::Award::{self, *};
use needed::{AwardQso, QSL_EQSL, QSL_LOTW};

const USA: u16 = 291;
const ALASKA: u16 = 6;
const GERMANY: u16 = 230;
const ENGLAND: u16 = 223;
const SPAIN: u16 = 281;
const FRANCE: u16 = 227;
const CANADA: u16 = 1;
const PY: u16 = 108; // Brazil
const ZL: u16 = 170; // New Zealand
const JA: u16 = 339; // Japan
const VK: u16 = 150; // Australia

fn q(call: &[u8], band: &[u8], mode: &[u8]) -> AwardQso {
    let mut a = AwardQso::new();
    a.base.call.set_upper(call);
    a.base.band.set_upper(band);
    a.base.mode.set_upper(mode);
    a.base.date = 20261102;
    a.base.time = 12_00_00;
    a.qsl = QSL_LOTW;
    a
}

/// Does the contact count for the award (worked)?
fn c(a: &AwardQso, aw: Award) -> bool {
    classify(&Contact::new(a), aw.rule(), Credit::Worked).counts()
}

/// The reason the contact does not count (panics if it counts).
fn why(a: &AwardQso, aw: Award) -> Reason {
    classify(&Contact::new(a), aw.rule(), Credit::Worked).reason()
}

/// Assert the contact counts for nothing in the table.
fn nothing(a: &AwardQso) {
    for r in needed::RULES.iter() {
        assert!(
            !classify(&Contact::new(a), r, Credit::Worked).counts(),
            "{:?} should not count",
            r.award
        );
    }
}

// 1: 20M SSB direct Germany
#[test]
fn row01() {
    let mut a = q(b"DL1ABC", b"20M", b"SSB");
    a.dxcc = GERMANY;
    a.cont.set_upper(b"EU");
    assert!(c(&a, DxccMixed));
    assert!(c(&a, DxccPhone));
    assert_eq!(
        endorsement_band(&Contact::new(&a), DxccMixed),
        awards::band::index(b"20M")
    );
    assert!(c(&a, DxccChallenge));
    assert!(c(&a, WacPhone));
    assert!(!c(&a, WasMixed));
    assert!(!c(&a, Vucc));
    assert_eq!(why(&a, Vucc), Reason::Hf);
}

// 2: 20M FT8 direct K1ABC CA
#[test]
fn row02() {
    let mut a = q(b"K1ABC", b"20M", b"FT8");
    a.dxcc = USA;
    a.state.set_upper(b"CA");
    assert!(c(&a, DxccMixed));
    assert!(c(&a, DxccDigital));
    assert!(c(&a, WasMixed));
    assert!(c(&a, WasDigital));
    assert_eq!(was_sticker(&Contact::new(&a)), Some("FT8"));
    // Triple Play digital leg (LoTW, after 2009).
    assert!(c(&a, WasTriplePlay));
}

// 3: 2M D-STAR simplex W1ABC VT FN34
#[test]
fn row03() {
    let mut a = q(b"W1ABC", b"2M", b"DSTAR");
    a.dxcc = USA;
    a.state.set_upper(b"VT");
    a.base.grid.set_upper(b"FN34");
    assert!(c(&a, DxccPhone));
    assert!(c(&a, WasPhone));
    assert!(c(&a, Vucc));
}

// 4: 2M D-STAR repeater W1ABC VT -> via repeater
#[test]
fn row04() {
    let mut a = q(b"W1ABC", b"2M", b"DSTAR");
    a.dxcc = USA;
    a.state.set_upper(b"VT");
    a.prop.set_upper(b"RPT");
    nothing(&a);
    assert_eq!(why(&a, DxccPhone), Reason::ViaRepeater);
}

// 5: 70CM DMR hotspot VK2ABC -> via link
#[test]
fn row05() {
    let mut a = q(b"VK2ABC", b"70CM", b"DMR");
    a.dxcc = VK;
    a.prop.set_upper(b"INTERNET");
    nothing(&a);
    assert_eq!(why(&a, DxccPhone), Reason::ViaLink);
}

// 6: 70CM C4FM repeater linked to a room -> nothing
#[test]
fn row06() {
    let mut a = q(b"JA1ABC", b"70CM", b"C4FM");
    a.dxcc = JA;
    a.prop.set_upper(b"RPT");
    nothing(&a);
}

// 7: 10M FreeDV direct England -> Phone, not Digital
#[test]
fn row07() {
    let mut a = q(b"G4ABC", b"10M", b"FREEDV");
    a.dxcc = ENGLAND;
    a.cont.set_upper(b"EU");
    assert!(c(&a, DxccMixed));
    assert!(c(&a, DxccPhone));
    assert_eq!(
        endorsement_band(&Contact::new(&a), DxccMixed),
        awards::band::index(b"10M")
    );
    assert!(c(&a, DxccChallenge));
    assert!(!c(&a, DxccDigital));
    assert_eq!(why(&a, DxccDigital), Reason::DigitalVoiceIsPhone);
    assert!(c(&a, WacPhone));
}

// 8: 20M FreeDV direct K7ABC OR
#[test]
fn row08() {
    let mut a = q(b"K7ABC", b"20M", b"FREEDV");
    a.dxcc = USA;
    a.state.set_upper(b"OR");
    assert!(c(&a, WasPhone));
    assert!(c(&a, WasTriplePlay)); // phone leg
}

// 9: 60M SSB direct GA -> no DXCC, no WAS; POTA counts in a park
#[test]
fn row09() {
    let mut a = q(b"K4ABC", b"60M", b"SSB");
    a.dxcc = USA;
    a.state.set_upper(b"GA");
    assert!(!c(&a, DxccMixed));
    assert_eq!(why(&a, DxccMixed), Reason::SixtyMeters);
    assert!(!c(&a, WasMixed));
    assert_eq!(why(&a, WasMixed), Reason::SixtyMeters);
    // in a park: POTA counts on 60 m
    a.pota.set_upper(b"US-1234");
    assert!(c(&a, PotaHunter));
}

// 10: 60M FT8 direct Spain -> no DXCC; no WAC band endorsement
#[test]
fn row10() {
    let mut a = q(b"EA1ABC", b"60M", b"FT8");
    a.dxcc = SPAIN;
    a.cont.set_upper(b"EU");
    assert!(!c(&a, DxccDigital));
    assert_eq!(why(&a, DxccDigital), Reason::SixtyMeters);
    assert_eq!(endorsement_band(&Contact::new(&a), WacDigital), None);
}

// 11: 30M CW direct KS
#[test]
fn row11() {
    let mut a = q(b"N0ABC", b"30M", b"CW");
    a.dxcc = USA;
    a.state.set_upper(b"KS");
    assert!(c(&a, DxccCw));
    assert!(c(&a, WasCw));
    assert_eq!(
        endorsement_band(&Contact::new(&a), WasCw),
        awards::band::index(b"30M")
    );
}

// 12: satellite SO-50 FM W5ABC TX EM12
#[test]
fn row12() {
    let mut a = q(b"W5ABC", b"2M", b"FM");
    a.dxcc = USA;
    a.state.set_upper(b"TX");
    a.base.grid.set_upper(b"EM12");
    a.prop.set_upper(b"SAT");
    a.sat.set_upper(b"SO-50");
    assert!(c(&a, DxccSat));
    assert!(!c(&a, DxccMixed));
    assert_eq!(why(&a, DxccMixed), Reason::SatelliteOnlyForSatAward);
    assert!(c(&a, WasSat));
    assert!(!c(&a, WasMixed));
    assert!(c(&a, Vucc)); // satellite slot
    a.my_pota.set_upper(b"US-1234");
    assert!(c(&a, PotaActivator));
    a.my_sota.set_upper(b"W5/XX-001");
    assert!(c(&a, SotaActivator));
    assert!(!c(&a, Ffma));
}

// 13: 2M FM repeater NY -> nothing
#[test]
fn row13() {
    let mut a = q(b"K2ABC", b"2M", b"FM");
    a.dxcc = USA;
    a.state.set_upper(b"NY");
    a.prop.set_upper(b"RPT");
    nothing(&a);
}

// 14: 2M SSB direct NY FN32
#[test]
fn row14() {
    let mut a = q(b"K2ABC", b"2M", b"SSB");
    a.dxcc = USA;
    a.state.set_upper(b"NY");
    a.base.grid.set_upper(b"FN32");
    assert!(c(&a, DxccPhone));
    assert!(c(&a, WasPhone));
    assert!(c(&a, Vucc));
}

// 15: 6M FT8 direct 2026-06-20 TX EM12
#[test]
fn row15() {
    let mut a = q(b"K5ABC", b"6M", b"FT8");
    a.base.date = 20260620;
    a.dxcc = USA;
    a.state.set_upper(b"TX");
    a.base.grid.set_upper(b"EM12");
    assert!(c(&a, DxccDigital));
    assert!(c(&a, DxccChallenge));
    assert!(c(&a, WasDigital));
    assert!(c(&a, Vucc));
    assert!(c(&a, Ffma));
}

// 16: 6M SSB direct K5ABC/AM -> nothing (aircraft)
#[test]
fn row16() {
    let mut a = q(b"K5ABC/AM", b"6M", b"SSB");
    a.dxcc = USA;
    a.state.set_upper(b"TX");
    a.base.grid.set_upper(b"EM12");
    assert!(!c(&a, DxccPhone));
    assert_eq!(why(&a, DxccPhone), Reason::ShipOrAircraft);
    assert!(!c(&a, WasPhone));
    assert!(!c(&a, Vucc));
    assert_eq!(why(&a, Vucc), Reason::ShipOrAircraft);
}

// 17: 2M SSB direct K1ABC/MM FN41 -> VUCC counts, no DXCC/WAS
#[test]
fn row17() {
    let mut a = q(b"K1ABC/MM", b"2M", b"SSB");
    a.dxcc = USA;
    a.base.grid.set_upper(b"FN41");
    assert!(!c(&a, DxccPhone));
    assert_eq!(why(&a, DxccPhone), Reason::ShipOrAircraft);
    assert!(c(&a, Vucc));
}

// 18: 20M CW direct 1974 France -> Mixed and 20M, not CW (before 1975)
#[test]
fn row18() {
    let mut a = q(b"F1ABC", b"20M", b"CW");
    a.base.date = 19740601;
    a.dxcc = FRANCE;
    a.cont.set_upper(b"EU");
    a.qsl = QSL_LOTW;
    assert!(c(&a, DxccMixed));
    assert_eq!(
        endorsement_band(&Contact::new(&a), DxccMixed),
        awards::band::index(b"20M")
    );
    assert!(!c(&a, DxccCw));
    assert_eq!(why(&a, DxccCw), Reason::BeforeFirstDay);
}

// 19: 40M RTTY direct 2008-12-31 IL -> Digital, RTTY; not Triple Play
#[test]
fn row19() {
    let mut a = q(b"K9ABC", b"40M", b"RTTY");
    a.base.date = 20081231;
    a.dxcc = USA;
    a.state.set_upper(b"IL");
    assert!(c(&a, WasDigital));
    assert!(c(&a, WasRtty));
    assert!(!c(&a, WasTriplePlay));
    assert_eq!(why(&a, WasTriplePlay), Reason::BeforeFirstDay);
}

// 20: 40M SSB direct in DC -> WAS Maryland
#[test]
fn row20() {
    let mut a = q(b"K3ABC", b"40M", b"SSB");
    a.dxcc = USA;
    a.state.set_upper(b"DC");
    assert!(c(&a, WasMixed));
    assert_eq!(needed::classify::state_code(&a), b"MD");
}

// 21: 40M SSB direct KL7ABC Alaska -> DXCC Alaska, WAS AK
#[test]
fn row21() {
    let mut a = q(b"KL7ABC", b"40M", b"SSB");
    a.dxcc = ALASKA;
    a.state.set_upper(b"AK");
    assert!(c(&a, DxccMixed));
    assert!(c(&a, WasMixed));
}

// 22: 20M FT4 direct VE3 Canada -> DXCC, no WAS
#[test]
fn row22() {
    let mut a = q(b"VE3ABC", b"20M", b"FT4");
    a.dxcc = CANADA;
    a.cont.set_upper(b"NA");
    assert!(c(&a, DxccDigital));
    assert!(!c(&a, WasDigital));
    assert_eq!(why(&a, WasDigital), Reason::NotThisUnit);
}

// 23: 20M SSTV direct OH -> Mixed (image class)
#[test]
fn row23() {
    let mut a = q(b"K8ABC", b"20M", b"SSTV");
    a.dxcc = USA;
    a.state.set_upper(b"OH");
    a.cont.set_upper(b"NA");
    assert!(c(&a, DxccMixed));
    assert!(c(&a, WasMixed));
    assert_eq!(needed::mode::class(b"SSTV"), needed::mode::IMAGE);
    assert!(c(&a, WacImage));
}

// 24: 40M JS8 direct CA -> Digital, no sticker
#[test]
fn row24() {
    let mut a = q(b"K6ABC", b"40M", b"JS8");
    a.dxcc = USA;
    a.state.set_upper(b"CA");
    assert!(c(&a, DxccDigital));
    assert!(c(&a, WasDigital));
    assert_eq!(was_sticker(&Contact::new(&a)), None);
}

// 25: 2M up 70CM down FM cross-band -> VUCC nothing
#[test]
fn row25() {
    let mut a = q(b"K1ABC", b"2M", b"FM");
    a.dxcc = USA;
    a.base.grid.set_upper(b"FN31");
    let mut ct = Contact::new(&a);
    ct.cross_band = true;
    assert!(!classify(&ct, Vucc.rule(), Credit::Worked).counts());
    assert_eq!(
        classify(&ct, Vucc.rule(), Credit::Worked).reason(),
        Reason::CrossBand
    );
}

// 26: 20M we SSB they CW -> DXCC nothing (cross-mode)
#[test]
fn row26() {
    let mut a = q(b"PY2ABC", b"20M", b"SSB");
    a.dxcc = PY;
    a.cont.set_upper(b"SA");
    let mut ct = Contact::new(&a);
    ct.cross_mode = true;
    for r in needed::RULES.iter() {
        assert!(!classify(&ct, r, Credit::Worked).counts());
    }
    assert_eq!(
        classify(&ct, DxccMixed.rule(), Credit::Worked).reason(),
        Reason::CrossMode
    );
}

// 27: 15M SSB direct ZL eQSL only -> DXCC worked, not confirmed
#[test]
fn row27() {
    let mut a = q(b"ZL1ABC", b"15M", b"SSB");
    a.dxcc = ZL;
    a.cont.set_upper(b"OC");
    a.qsl = QSL_EQSL;
    assert!(classify(&Contact::new(&a), DxccMixed.rule(), Credit::Worked).counts());
    assert!(!classify(&Contact::new(&a), DxccMixed.rule(), Credit::Confirmed).counts());
    assert_eq!(
        classify(&Contact::new(&a), DxccMixed.rule(), Credit::Confirmed).reason(),
        Reason::ConfirmNotAccepted
    );
}

// 28: 40M SSB direct GA at park US-1234 -> WAS GA; POTA new park
#[test]
fn row28() {
    let mut a = q(b"K4ABC", b"40M", b"SSB");
    a.dxcc = USA;
    a.state.set_upper(b"GA");
    a.pota.set_upper(b"US-1234");
    assert!(c(&a, WasMixed));
    assert!(c(&a, PotaHunter));
}

// 29: 2M FM repeater at a park -> POTA nothing (relayed)
#[test]
fn row29() {
    let mut a = q(b"K4ABC", b"2M", b"FM");
    a.dxcc = USA;
    a.pota.set_upper(b"US-1234");
    a.my_pota.set_upper(b"US-5678");
    a.prop.set_upper(b"RPT");
    assert!(!c(&a, PotaHunter));
    assert!(!c(&a, PotaActivator));
}

// 30: 2M FM direct on a summit -> SOTA chaser counts
#[test]
fn row30() {
    let mut a = q(b"W1ABC", b"2M", b"FM");
    a.dxcc = USA;
    a.sota.set_upper(b"W1/XX-001");
    assert!(c(&a, SotaChaser));
}

// 31: 2M FM repeater on a summit -> SOTA nothing
#[test]
fn row31() {
    let mut a = q(b"W1ABC", b"2M", b"FM");
    a.dxcc = USA;
    a.sota.set_upper(b"W1/XX-001");
    a.prop.set_upper(b"RPT");
    assert!(!c(&a, SotaChaser));
}

// 32: 70CM FM EchoLink at a WWFF reference -> WWFF nothing
#[test]
fn row32() {
    let mut a = q(b"DL1ABC", b"70CM", b"FM");
    a.dxcc = GERMANY;
    a.prop.set_upper(b"ECH");
    assert!(!c(&a, Wwff));
    assert_eq!(why(&a, Wwff), Reason::ViaLink);
}

// 33: 20M SSB direct WA, 120 miles from home -> DXCC counts; home WAS does not
#[test]
fn row33() {
    let mut a = q(b"K7ABC", b"20M", b"SSB");
    a.dxcc = USA;
    a.state.set_upper(b"WA");
    let home = needed::Loc::at(41_700_000, -71_500_000);
    let away = needed::Loc::at(44_500_000, -71_500_000); // ~2.8 deg north
    let ct = Contact {
        q: &a,
        cross_band: false,
        cross_mode: false,
        here: away,
        home,
    };
    assert!(classify(&ct, DxccMixed.rule(), Credit::Worked).counts());
    assert!(!classify(&ct, WasMixed.rule(), Credit::Worked).counts());
    assert_eq!(
        classify(&ct, WasMixed.rule(), Credit::Worked).reason(),
        Reason::OutsideLocationCircle
    );
}

// 34: 10M D-STAR direct Japan -> Mixed, Phone, 10M, Challenge; WAC Asia Phone
#[test]
fn row34() {
    let mut a = q(b"JA1ABC", b"10M", b"DSTAR");
    a.dxcc = JA;
    a.cont.set_upper(b"AS");
    assert!(c(&a, DxccMixed));
    assert!(c(&a, DxccPhone));
    assert_eq!(
        endorsement_band(&Contact::new(&a), DxccMixed),
        awards::band::index(b"10M")
    );
    assert!(c(&a, DxccChallenge));
    assert!(c(&a, WacPhone));
}

// 35: 70CM DMR simplex NH FN43 -> Phone 70CM; WAS NH Phone; VUCC
#[test]
fn row35() {
    let mut a = q(b"K1ABC", b"70CM", b"DMR");
    a.dxcc = USA;
    a.state.set_upper(b"NH");
    a.base.grid.set_upper(b"FN43");
    assert!(c(&a, DxccPhone));
    assert_eq!(
        endorsement_band(&Contact::new(&a), DxccPhone),
        awards::band::index(b"70CM")
    );
    assert!(c(&a, WasPhone));
    assert!(c(&a, Vucc));
}

// 36: 20M SSB direct 2026-07-04 MN -> WAS MN; America250 counts
#[test]
fn row36() {
    let mut a = q(b"K0ABC", b"20M", b"SSB");
    a.base.date = 20260704;
    a.dxcc = USA;
    a.state.set_upper(b"MN");
    assert!(c(&a, WasMixed));
    assert!(c(&a, WasAmerica250));
}

// 37: 20M SSB direct 2027-01-01 MN -> WAS MN; America250 does not
#[test]
fn row37() {
    let mut a = q(b"K0ABC", b"20M", b"SSB");
    a.base.date = 20270101;
    a.dxcc = USA;
    a.state.set_upper(b"MN");
    assert!(c(&a, WasMixed));
    assert!(!c(&a, WasAmerica250));
    assert_eq!(why(&a, WasAmerica250), Reason::AfterLastDay);
}

// 38 is an evaluate test (maybe-new); see tests/evaluate.rs.
