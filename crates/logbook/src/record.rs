//! The full contact record for ShackBox's one logbook.
//!
//! [`Qso`](crate::Qso) is the small record the contest and POTA pages use.
//! [`Record`] is the whole thing: every ADIF 3.1.8 field the logbook keeps,
//! the three fields of our own that the on-card journal needs (id, revision,
//! the time source), the "deleted" mark, and the confirmation bits. It is a
//! plain value: no heap, `Copy` where its fields allow, built with
//! [`Record::new`].
//!
//! This module also holds the two classifications the logbook and the award
//! engine ask of a mode:
//!
//! - [`mode_class`]: four classes (CW, PHONE, IMAGE, DATA), a wider split
//!   than [`crate::mode_group`]'s three (that one is kept for the contest and
//!   POTA dupe rules and is not changed).
//! - [`service_mode`] and [`lotw_prop`]: what the ARRL's Logbook of the World
//!   makes of a mode and a propagation mode. The tables are from the design
//!   note `docs/LOGGING_DESIGN.md` section B3 (TQSL's own configuration data
//!   and the LoTW help pages, cited there); nothing of TQSL's is copied, the
//!   rules are rebuilt here.

use crate::Field;

/// Where the time on a record came from (`APP_SHACKBOX_TSRC`).
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub enum TimeSrc {
    /// GPS time, current.
    Gps,
    /// Network time (SNTP).
    Net,
    /// The last good time of this power-on, carried on by the tick.
    Held,
    /// The operator typed it.
    #[default]
    Manual,
}

impl TimeSrc {
    /// The one letter written in `APP_SHACKBOX_TSRC`.
    pub fn letter(self) -> u8 {
        match self {
            TimeSrc::Gps => b'G',
            TimeSrc::Net => b'N',
            TimeSrc::Held => b'H',
            TimeSrc::Manual => b'M',
        }
    }

    /// From the letter; anything else is [`TimeSrc::Manual`].
    pub fn from_letter(b: u8) -> TimeSrc {
        match b.to_ascii_uppercase() {
            b'G' => TimeSrc::Gps,
            b'N' => TimeSrc::Net,
            b'H' => TimeSrc::Held,
            _ => TimeSrc::Manual,
        }
    }

    /// Is this time trustworthy enough to upload without the operator saying
    /// so? GPS and network time are; held and typed time are not.
    pub fn trusted(self) -> bool {
        matches!(self, TimeSrc::Gps | TimeSrc::Net)
    }
}

/// Where a contact's state (province/state) came from. Not written to the
/// journal as a field of its own; it rides on which confirmation flags are
/// set and is kept in RAM for the award engine's "how sure are we?".
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub enum StateSrc {
    /// Confirmed by a QSL (card or LoTW): counts for an award.
    Confirmed,
    /// The other station said it on the air.
    Stated,
    /// Worked out from the grid square.
    Grid,
    /// From an online or card lookup.
    Lookup,
    /// Not known.
    #[default]
    None,
}

/// Confirmation flags (a record may carry more than one).
pub const CONF_CARD: u8 = 1 << 0;
pub const CONF_LOTW: u8 = 1 << 1;
pub const CONF_EQSL: u8 = 1 << 2;

/// One contact, every field the logbook keeps.
///
/// Numbers are whole: dates `YYYYMMDD`, times `HHMMSS`, frequency in Hz, no
/// floating point. Text is upper-case printable ASCII in a fixed buffer (see
/// [`Field`]).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Record {
    // --- ours (the journal) ---
    /// `APP_SHACKBOX_ID`: the number that only rises, for the sync marker.
    pub id: u32,
    /// `APP_SHACKBOX_REV`: 0, then 1, 2 ... for each edit. The highest wins.
    pub rev: u16,
    /// `APP_SHACKBOX_DEL`: the contact was removed.
    pub deleted: bool,
    /// `APP_SHACKBOX_TSRC`: where the time came from.
    pub tsrc: TimeSrc,
    /// Confirmation flags ([`CONF_CARD`] | [`CONF_LOTW`] | [`CONF_EQSL`]).
    pub conf: u8,
    /// Where the state field came from (RAM only, not a journal field).
    pub state_src: StateSrc,

    // --- the contact ---
    pub call: Field<13>,
    /// UTC date, `YYYYMMDD`.
    pub date: u32,
    /// UTC time on, `HHMMSS`.
    pub time: u32,
    /// Transmit frequency in Hz (0 = not known).
    pub freq_hz: u32,
    /// Receive frequency in Hz for split (0 = same as transmit).
    pub freq_rx_hz: u32,
    pub band: Field<6>,
    pub band_rx: Field<6>,
    /// ADIF `MODE` ("CW", "SSB", "FT8", "DIGITALVOICE" ...).
    pub mode: Field<12>,
    /// ADIF `SUBMODE` ("USB", "FT4", "DMR" ...), empty if none.
    pub submode: Field<16>,
    pub rst_sent: Field<8>,
    pub rst_rcvd: Field<8>,
    pub name: Field<24>,
    pub grid: Field<8>,
    /// `VUCC_GRIDS`: up to four grids, comma separated.
    pub vucc_grids: Field<35>,
    pub state: Field<8>,
    /// `CNTY` ("MA,Franklin").
    pub cnty: Field<24>,
    /// ADIF `DXCC` entity code (0 = none).
    pub dxcc: u16,
    pub cq_zone: u8,
    pub itu_zone: u8,
    /// `CONT` (continent: NA, SA, EU ...).
    pub cont: Field<2>,
    /// `IOTA` ("NA-001").
    pub iota: Field<8>,
    pub pota_ref: Field<16>,
    pub my_pota_ref: Field<16>,
    pub sota_ref: Field<10>,
    pub my_sota_ref: Field<10>,
    pub wwff_ref: Field<12>,
    pub my_wwff_ref: Field<12>,
    pub sig: Field<8>,
    pub sig_info: Field<24>,
    pub my_sig: Field<8>,
    pub my_sig_info: Field<24>,
    /// `PROP_MODE` (RPT, SAT, INTERNET ...), empty if none.
    pub prop_mode: Field<10>,
    pub sat_name: Field<16>,
    /// `TX_PWR` as written (watts; kept as text so it round-trips exactly).
    pub tx_pwr: Field<8>,
    pub station_callsign: Field<13>,
    pub operator: Field<13>,
    pub my_gridsquare: Field<8>,
    pub my_state: Field<8>,
    pub my_cnty: Field<24>,
    pub my_dxcc: u16,
    pub my_cq_zone: u8,
    pub my_itu_zone: u8,
    pub my_iota: Field<8>,
    pub contest_id: Field<16>,
    pub comment: Field<40>,
}

impl Record {
    pub const fn new() -> Self {
        Record {
            id: 0,
            rev: 0,
            deleted: false,
            tsrc: TimeSrc::Manual,
            conf: 0,
            state_src: StateSrc::None,
            call: Field::new(),
            date: 0,
            time: 0,
            freq_hz: 0,
            freq_rx_hz: 0,
            band: Field::new(),
            band_rx: Field::new(),
            mode: Field::new(),
            submode: Field::new(),
            rst_sent: Field::new(),
            rst_rcvd: Field::new(),
            name: Field::new(),
            grid: Field::new(),
            vucc_grids: Field::new(),
            state: Field::new(),
            cnty: Field::new(),
            dxcc: 0,
            cq_zone: 0,
            itu_zone: 0,
            cont: Field::new(),
            iota: Field::new(),
            pota_ref: Field::new(),
            my_pota_ref: Field::new(),
            sota_ref: Field::new(),
            my_sota_ref: Field::new(),
            wwff_ref: Field::new(),
            my_wwff_ref: Field::new(),
            sig: Field::new(),
            sig_info: Field::new(),
            my_sig: Field::new(),
            my_sig_info: Field::new(),
            prop_mode: Field::new(),
            sat_name: Field::new(),
            tx_pwr: Field::new(),
            station_callsign: Field::new(),
            operator: Field::new(),
            my_gridsquare: Field::new(),
            my_state: Field::new(),
            my_cnty: Field::new(),
            my_dxcc: 0,
            my_cq_zone: 0,
            my_itu_zone: 0,
            my_iota: Field::new(),
            contest_id: Field::new(),
            comment: Field::new(),
        }
    }

    /// Set the transmit frequency and fill the band from it.
    pub fn set_freq(&mut self, hz: u32) {
        self.freq_hz = hz;
        self.band.set(crate::band::name(hz).as_bytes());
    }

    /// Set the receive frequency and fill the receive band from it.
    pub fn set_freq_rx(&mut self, hz: u32) {
        self.freq_rx_hz = hz;
        self.band_rx.set(crate::band::name(hz).as_bytes());
    }

    /// Mark the station we worked as activating a park, filling both the
    /// `POTA_REF` and the `SIG`/`SIG_INFO` pair so an uploader that reads
    /// either finds it. Likewise [`Record::set_my_park`] for our own park,
    /// and the SOTA and WWFF forms.
    pub fn set_their_park(&mut self, reference: &[u8]) {
        self.pota_ref.set_upper(reference);
        self.sig.set_upper(b"POTA");
        self.sig_info.set_upper(reference);
    }

    pub fn set_my_park(&mut self, reference: &[u8]) {
        self.my_pota_ref.set_upper(reference);
        self.my_sig.set_upper(b"POTA");
        self.my_sig_info.set_upper(reference);
    }

    pub fn set_their_sota(&mut self, reference: &[u8]) {
        self.sota_ref.set_upper(reference);
        self.sig.set_upper(b"SOTA");
        self.sig_info.set_upper(reference);
    }

    pub fn set_my_sota(&mut self, reference: &[u8]) {
        self.my_sota_ref.set_upper(reference);
        self.my_sig.set_upper(b"SOTA");
        self.my_sig_info.set_upper(reference);
    }

    pub fn set_their_wwff(&mut self, reference: &[u8]) {
        self.wwff_ref.set_upper(reference);
        self.sig.set_upper(b"WWFF");
        self.sig_info.set_upper(reference);
    }

    pub fn set_my_wwff(&mut self, reference: &[u8]) {
        self.my_wwff_ref.set_upper(reference);
        self.my_sig.set_upper(b"WWFF");
        self.my_sig_info.set_upper(reference);
    }

    /// The four-class kind of this contact's mode.
    pub fn class(&self) -> ModeClass {
        mode_class(self.mode.as_bytes(), self.submode.as_bytes())
    }

    /// Do two records count as the same contact for an import or a dupe
    /// check: same call, same band, same mode class, times within 30
    /// minutes? (Band is the transmit band; a satellite split keeps the
    /// transmit band, as ADIF matching does.)
    pub fn same_import(&self, other: &Record) -> bool {
        self.call == other.call
            && self.band == other.band
            && self.class() == other.class()
            && within_30_min(self.date, self.time, other.date, other.time)
    }
}

impl Default for Record {
    fn default() -> Self {
        Record::new()
    }
}

/// Minutes from midnight UTC, or `None` for a time that is not a real clock.
fn minute_of_day(time: u32) -> Option<u32> {
    let (h, m, s) = (time / 10_000, time / 100 % 100, time % 100);
    if h >= 24 || m >= 60 || s >= 60 {
        return None;
    }
    Some(h * 60 + m)
}

/// Days since an epoch for a `YYYYMMDD` date (a count, only for differences).
fn day_number(date: u32) -> Option<i64> {
    let (y, m, d) = (
        (date / 10_000) as i64,
        (date / 100 % 100) as i64,
        (date % 100) as i64,
    );
    if !(1900..=2999).contains(&y) || !(1..=12).contains(&m) || !(1..=31).contains(&d) {
        return None;
    }
    // Howard Hinnant's days-from-civil (public domain algorithm).
    let y = if m <= 2 { y - 1 } else { y };
    let era = if y >= 0 { y } else { y - 399 } / 400;
    let yoe = y - era * 400;
    let mp = (m + 9) % 12;
    let doy = (153 * mp + 2) / 5 + d - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    Some(era * 146_097 + doe - 719_468)
}

/// Are two UTC date-times within 30 minutes of each other? A time or date
/// that is not a real clock never matches (safer than a wrong match).
/// A linear seconds count for a `YYYYMMDD` date and `HHMMSS` time, so two
/// contacts are "within 30 minutes" when their stamps differ by 1800 or less
/// (the same measure [`within_30_min`] uses). `None` for a date or time that
/// is not real. The LOG app's import dedup keys on it.
pub fn import_stamp(date: u32, time: u32) -> Option<i64> {
    Some(day_number(date)? * 86_400 + minute_of_day(time)? as i64 * 60 + (time % 100) as i64)
}

pub fn within_30_min(d1: u32, t1: u32, d2: u32, t2: u32) -> bool {
    let (Some(day1), Some(day2), Some(min1), Some(min2)) = (
        day_number(d1),
        day_number(d2),
        minute_of_day(t1),
        minute_of_day(t2),
    ) else {
        return false;
    };
    let s1 = day1 * 86_400 + (min1 as i64) * 60 + (t1 % 100) as i64;
    let s2 = day2 * 86_400 + (min2 as i64) * 60 + (t2 % 100) as i64;
    (s1 - s2).abs() <= 30 * 60
}

/// The four classes a mode falls in, wider than [`crate::ModeGroup`].
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub enum ModeClass {
    Cw,
    /// Voice: SSB, AM, FM and every digital-voice submode.
    Phone,
    /// Picture: SSTV, FAX, ATV.
    Image,
    /// Everything else (FT8, RTTY, PSK, packet ...).
    #[default]
    Data,
}

fn eqi(a: &[u8], b: &str) -> bool {
    a.eq_ignore_ascii_case(b.as_bytes())
}

/// The four-class kind of an ADIF mode and submode. The submode is used
/// only where the mode alone does not say (none today: digital voice is all
/// PHONE whatever the submode, and the picture and CW modes have no voice
/// submodes), but it is taken so the rule is easy to extend.
pub fn mode_class(mode: &[u8], _submode: &[u8]) -> ModeClass {
    if eqi(mode, "CW") {
        return ModeClass::Cw;
    }
    // Voice: the plain phone modes, ADIF's DIGITALVOICE, and the digital
    // voice systems whether they arrive as a mode or (normally) as a submode.
    const PHONE: [&str; 15] = [
        "SSB",
        "USB",
        "LSB",
        "AM",
        "FM",
        "DIGITALVOICE",
        "DV",
        "DSTAR",
        "DMR",
        "C4FM",
        "YSF",
        "M17",
        "FREEDV",
        "P25",
        "NXDN",
    ];
    if PHONE.iter().any(|m| eqi(mode, m)) || eqi(mode, "DPMR") {
        return ModeClass::Phone;
    }
    const IMAGE: [&str; 3] = ["SSTV", "FAX", "ATV"];
    if IMAGE.iter().any(|m| eqi(mode, m)) {
        return ModeClass::Image;
    }
    ModeClass::Data
}

/// The mode name the ARRL's Logbook of the World uses for an ADIF mode and
/// submode, or `None` when LoTW has no mode for it (the record cannot be
/// matched by LoTW and the writer leaves it out). See `docs/LOGGING_DESIGN.md`
/// section B3.
pub fn service_mode(mode: &[u8], submode: &[u8]) -> Option<&'static [u8]> {
    let sub = |s: &str| eqi(submode, s);
    let m = |s: &str| eqi(mode, s);
    if m("CW") {
        Some(b"CW")
    } else if m("SSB") || m("USB") || m("LSB") {
        Some(b"SSB")
    } else if m("AM") {
        Some(b"AM")
    } else if m("FM") {
        Some(b"FM")
    } else if m("DIGITALVOICE") {
        Some(b"DIGITALVOICE")
    } else if m("FT8") {
        Some(b"FT8")
    } else if m("MFSK") {
        if sub("FT4") {
            Some(b"FT4")
        } else if sub("FST4") {
            Some(b"FST4")
        } else if sub("Q65") {
            Some(b"Q65")
        } else {
            // JS8 and any other MFSK submode: LoTW has no mode of its own.
            Some(b"DATA")
        }
    } else if m("MSK144") {
        Some(b"MSK144")
    } else if m("JT65") {
        Some(b"JT65")
    } else if m("JT9") {
        Some(b"JT9")
    } else if m("PSK") {
        if sub("PSK31") {
            Some(b"PSK31")
        } else if sub("PSK63") {
            Some(b"PSK63")
        } else {
            None
        }
    } else if m("RTTY") {
        Some(b"RTTY")
    } else if m("HELL") {
        Some(b"HELL")
    } else if m("OLIVIA") {
        Some(b"OLIVIA")
    } else if m("ARDOP") {
        Some(b"ARDOP")
    } else if m("PKT") {
        Some(b"PACKET")
    } else if m("SSTV") {
        Some(b"SSTV")
    } else if m("FAX") {
        Some(b"FAX")
    } else if m("WSPR") {
        Some(b"WSPR")
    } else {
        None
    }
}

/// What the LoTW writer does with a `PROP_MODE` value.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum PropForLotw {
    /// Keep the value: it is in LoTW's list (or there is no prop mode).
    Keep,
    /// Drop the field but still send the record (ADIF has it, LoTW has not).
    Drop,
    /// Leave the whole contact out: it counts for no award (repeater,
    /// internet, EchoLink, IRLP).
    ExcludeContact,
}

/// What LoTW makes of a `PROP_MODE`. LoTW's own list is shorter than ADIF's:
/// RPT, INTERNET, ECH and IRL count for nothing (the contact is left out);
/// LOS and GWAVE are dropped from the signed record; everything else (and an
/// empty value) is kept. See `docs/LOGGING_DESIGN.md` section B3.
pub fn lotw_prop(prop: &[u8]) -> PropForLotw {
    if eqi(prop, "RPT") || eqi(prop, "INTERNET") || eqi(prop, "ECH") || eqi(prop, "IRL") {
        PropForLotw::ExcludeContact
    } else if eqi(prop, "LOS") || eqi(prop, "GWAVE") {
        PropForLotw::Drop
    } else {
        PropForLotw::Keep
    }
}

/// LoTW refuses `PROP_MODE` SAT without a `SAT_NAME`, and a `SAT_NAME`
/// without `PROP_MODE` SAT. True when the pair is allowed (both set, or
/// neither "SAT" and no name).
pub fn lotw_sat_ok(prop: &[u8], sat_name: &[u8]) -> bool {
    let is_sat = eqi(prop, "SAT");
    let has_name = !sat_name.is_empty();
    is_sat == has_name
}
