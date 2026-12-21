//! ADIF MODE and SUBMODE for the log's mode names.
//!
//! The log keeps one short name per contact ([`crate::Qso::mode`], up to 8
//! characters): an ADIF mode ("CW", "FT8"), an ADIF submode ("FT4",
//! "PSK31", "USB", "DMR") or one of a few ShackBox names ("DV", "YSF",
//! "P25", "NXDN"). [`to_adif`] gives the MODE and SUBMODE to write for it,
//! [`from_adif`] turns a file's MODE and SUBMODE back into the name.
//!
//! The tables are ADIF 3.1.8's Mode Enumeration (III.B.10) and Submode
//! Enumeration (III.B.25), https://adif.org/318/ADIF_318.htm, read
//! 2026-12-20 (see docs/PROVENANCE.md). The rules used from it:
//!
//! - Import-only (deprecated) values are accepted when reading but never
//!   written (II.B). Every import-only MODE is also a submode in III.B.25
//!   (PSK31 is PSK/PSK31, DSTAR is DIGITALVOICE/DSTAR ...), so such a name
//!   is written as that mode and submode.
//! - MODE is an Enumeration, SUBMODE a String whose description says "use
//!   enumeration values for interoperability" (III.C.1). A digital voice
//!   system with no submode of its own (P25, NXDN) is written as MODE
//!   DIGITALVOICE with the system's name as SUBMODE; "DV" (digital voice,
//!   system not known) is DIGITALVOICE alone; "YSF" is the C4FM submode.
//! - Enumeration values are case-insensitive (III.A).
//!
//! A name found in none of these is written as MODE unchanged: nothing
//! ShackBox logs does that (the tests list every name it uses).

use crate::Field;

/// III.B.10 Mode Enumeration, the values that may be written, in the
/// spec's order, `,` between (one string, so no pointer per value).
const MODES: &[u8] =
    b"AM,ARDOP,ATV,CHIP,CLO,CONTESTI,CW,DIGITALVOICE,DOMINO,DYNAMIC,FAX,FM,FSK441,FSK,FT8,\
    HELL,ISCAT,JT4,JT6M,JT9,JT44,JT65,MFSK,MSK144,MTONE,MT63,OFDM,OLIVIA,OPERA,PAC,PAX,PKT,\
    PSK,PSK2K,Q15,QRA64,ROS,RTTY,RTTYM,SSB,SSTV,T10,THOR,THRB,TOR,V4,VOI,WINMOR,WSPR";

/// III.B.10 Mode Enumeration, the import-only values (read, never written).
pub const IMPORT_ONLY: [&str; 42] = [
    "AMTORFEC", "ASCI", "C4FM", "CHIP64", "CHIP128", "DOMINOF", "DSTAR", "FMHELL", "FSK31", "GTOR",
    "HELL80", "HFSK", "JT4A", "JT4B", "JT4C", "JT4D", "JT4E", "JT4F", "JT4G", "JT65A", "JT65B",
    "JT65C", "MFSK8", "MFSK16", "PAC2", "PAC3", "PAX2", "PCW", "PSK10", "PSK31", "PSK63", "PSK63F",
    "PSK125", "PSKAM10", "PSKAM31", "PSKAM50", "PSKFEC31", "PSKHELL", "QPSK31", "QPSK63",
    "QPSK125", "THRBX",
];

/// III.B.25 Submode Enumeration by mode: `MODE:SUB,SUB;MODE:...`, each
/// mode once, in the order of [`MODES`] (one string: no pointer, length
/// or mode name per submode).
const SUBMODES: &[u8] =
    b"CHIP:CHIP64,CHIP128;CW:PCW;DIGITALVOICE:C4FM,DMR,DSTAR,FREEDV,M17;DOMINO:DOM-M,DOM4,\
    DOM5,DOM8,DOM11,DOM16,DOM22,DOM44,DOM88,DOMINOEX,DOMINOF;DYNAMIC:FREEDATA,VARA HF,\
    VARA SATELLITE,VARA FM 1200,VARA FM 9600;FSK:SCAMP_FAST,SCAMP_SLOW,SCAMP_VSLOW;\
    HELL:FMHELL,FSKH105,FSKH245,FSKHELL,HELL80,HELLX5,HELLX9,HFSK,PSKHELL,SLOWHELL;\
    ISCAT:ISCAT-A,ISCAT-B;JT4:JT4A,JT4B,JT4C,JT4D,JT4E,JT4F,JT4G;JT9:JT9-1,JT9-2,JT9-5,\
    JT9-10,JT9-30,JT9A,JT9B,JT9C,JT9D,JT9E,JT9E FAST,JT9F,JT9F FAST,JT9G,JT9G FAST,JT9H,\
    JT9H FAST;JT65:JT65A,JT65B,JT65B2,JT65C,JT65C2;MFSK:FSQCALL,FST4,FST4W,FT2,FT4,JS8,JTMS,\
    JTTY,MFSK4,MFSK8,MFSK11,MFSK16,MFSK22,MFSK31,MFSK32,MFSK64,MFSK64L,MFSK128,MFSK128L,Q65;\
    MTONE:SCAMP_OO,SCAMP_OO_SLW;OFDM:RIBBIT_PIX,RIBBIT_SMS;OLIVIA:OLIVIA 4/125,OLIVIA 4/250,\
    OLIVIA 8/250,OLIVIA 8/500,OLIVIA 16/500,OLIVIA 16/1000,OLIVIA 32/1000;\
    OPERA:OPERA-BEACON,OPERA-QSO;PAC:PAC2,PAC3,PAC4;PAX:PAX2;PSK:8PSK125,8PSK125F,8PSK125FL,\
    8PSK250,8PSK250F,8PSK250FL,8PSK500,8PSK500F,8PSK1000,8PSK1000F,8PSK1200F,FSK31,PSK10,\
    PSK31,PSK63,PSK63F,PSK63RC10,PSK63RC20,PSK63RC32,PSK63RC4,PSK63RC5,PSK125,PSK125RC10,\
    PSK125RC12,PSK125RC16,PSK125RC4,PSK125RC5,PSK250,PSK250RC2,PSK250RC3,PSK250RC5,\
    PSK250RC6,PSK250RC7,PSK500,PSK500RC2,PSK500RC3,PSK500RC4,PSK800RC2,PSK1000,PSK1000RC2,\
    PSKAM10,PSKAM31,PSKAM50,PSKFEC31,QPSK31,QPSK63,QPSK125,QPSK250,QPSK500,SIM31;\
    QRA64:QRA64A,QRA64B,QRA64C,QRA64D,QRA64E;ROS:ROS-EME,ROS-HF,ROS-MF;RTTY:ASCI;SSB:LSB,\
    USB;THOR:THOR-M,THOR4,THOR5,THOR8,THOR11,THOR16,THOR22,THOR25X4,THOR50X1,THOR50X2,\
    THOR100;THRB:THRBX,THRBX1,THRBX2,THRBX4,THROB1,THROB2,THROB4;TOR:AMTORFEC,GTOR,NAVTEX,\
    SITORB";

/// III.B.10's modes that may be written, in the spec's order.
pub fn modes() -> impl Iterator<Item = &'static [u8]> {
    MODES.split(|&b| b == b',')
}

/// III.B.25: each (submode, its mode), grouped by mode.
pub fn submodes() -> impl Iterator<Item = (&'static [u8], &'static [u8])> {
    SUBMODES
        .split(|&b| b == b';')
        .filter_map(|g| {
            let mut half = g.splitn(2, |&b| b == b':');
            let (mode, subs) = (half.next()?, half.next()?);
            Some(subs.split(|&b| b == b',').map(move |s| (s, mode)))
        })
        .flatten()
}

/// ShackBox names that are neither an ADIF mode nor an ADIF submode:
/// (name, MODE, SUBMODE). See the module notes.
const OURS: [(&str, &str, &str); 4] = [
    ("DV", "DIGITALVOICE", ""),
    ("YSF", "DIGITALVOICE", "C4FM"),
    ("P25", "DIGITALVOICE", "P25"),
    ("NXDN", "DIGITALVOICE", "NXDN"),
];

fn eq(a: &[u8], b: &str) -> bool {
    a.eq_ignore_ascii_case(b.as_bytes())
}

/// The ADIF MODE and SUBMODE (empty: none) to write for a log mode name.
pub fn to_adif(name: &[u8]) -> (&[u8], &[u8]) {
    if let Some(m) = modes().find(|m| name.eq_ignore_ascii_case(m)) {
        return (m, b"");
    }
    if let Some((s, m)) = submodes().find(|s| name.eq_ignore_ascii_case(s.0)) {
        return (m, s);
    }
    if let Some(o) = OURS.iter().find(|o| eq(name, o.0)) {
        return (o.1.as_bytes(), o.2.as_bytes());
    }
    (name, b"")
}

/// The log mode name for a file's MODE and SUBMODE (either may be empty).
///
/// The submode is taken when it belongs to that mode (III.B.25, or a
/// DIGITALVOICE system as written by [`to_adif`]) and fits the log's
/// field; otherwise the mode is kept, so nothing is cut short.
pub fn from_adif(mode: &[u8], submode: &[u8], out: &mut Field<8>) {
    let fits = !submode.is_empty() && submode.len() <= 8;
    let belongs = submodes()
        .any(|(s, m)| submode.eq_ignore_ascii_case(s) && mode.eq_ignore_ascii_case(m))
        || OURS
            .iter()
            .any(|o| !o.2.is_empty() && eq(submode, o.2) && eq(mode, o.1));
    if fits && belongs {
        out.set_upper(submode);
    } else if eq(mode, "DIGITALVOICE") {
        out.set_upper(b"DV");
    } else {
        out.set_upper(mode);
    }
}
