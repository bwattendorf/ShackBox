//! Award tracking and log-sync formats for ShackBox.
//!
//! - [`AwardQso`]: a contact with the fields awards need on top of
//!   [`logbook::Qso`] (DXCC entity, zones, state, IOTA, POTA and SOTA
//!   references, VUCC grids, propagation mode and how it was confirmed),
//!   read from and written to ADIF by [`adif`].
//! - [`call`] and [`table`]: callsign to DXCC entity, CQ and ITU zone and
//!   continent, from a prefix table the user supplies (no third-party table
//!   ships with ShackBox; the file format is in `docs/LOGSYNC.md`).
//! - [`tracker::Awards`]: DXCC, WAS, WAZ, VUCC, IOTA, POTA and SOTA counts,
//!   worked and confirmed, by band and mode; what is still needed; and a
//!   "new one?" check for a decoded call, grid, park or summit.
//! - [`sync`]: ADIF export of contacts since a sync marker (each once,
//!   resumable), LoTW report import, Club Log / QRZ / eQSL upload payloads
//!   (pure functions: no network code, no stored secrets), and the frames
//!   of the PC companion sync protocol.
//!
//! `no_std`, no allocation, no floating point. Memory for the prefix table
//! is lent by the caller.
#![cfg_attr(not(test), no_std)]

pub mod adif;
pub mod band;
pub mod bits;
pub mod call;
pub mod entities;
pub mod states;
pub mod sync;
pub mod table;
pub mod time;
pub mod tracker;

pub use logbook::{mode_group, Field, ModeGroup, Qso};

/// Confirmed by a paper QSL card (ADIF `QSL_RCVD` Y, or V).
pub const QSL_CARD: u8 = 1;
/// Confirmed by ARRL Logbook of the World (`LOTW_QSL_RCVD`).
pub const QSL_LOTW: u8 = 2;
/// Confirmed by eQSL (`EQSL_QSL_RCVD`).
pub const QSL_EQSL: u8 = 4;

/// A contact as the awards see it.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct AwardQso {
    /// ShackBox's own contact number (ADIF `APP_SHACKBOX_ID`), given in
    /// increasing order as contacts are logged. 0 = none; the log sync
    /// needs one.
    pub id: u32,
    /// Call, date, time, frequency and band, mode, reports, grid.
    pub base: Qso,
    /// ADIF DXCC entity code (0 = not known: look the call up).
    pub dxcc: u16,
    /// CQ zone 1..=40 (0 = not known).
    pub cqz: u8,
    /// ITU zone 1..=90 (0 = not known).
    pub ituz: u8,
    /// Continent, two letters (NA, SA, EU, AF, OC, AS, AN).
    pub cont: Field<2>,
    /// Primary administrative subdivision (a US state for WAS).
    pub state: Field<4>,
    /// IOTA group, "NA-001".
    /// (One longer than a group, so an over-long value is kept and refused.)
    pub iota: Field<7>,
    /// Their POTA reference(s), comma separated, as ADIF `POTA_REF`.
    pub pota: Field<48>,
    /// Our POTA reference(s) when activating (`MY_POTA_REF`).
    pub my_pota: Field<48>,
    /// Their SOTA summit (`SOTA_REF`, "W2/WE-003").
    pub sota: Field<16>,
    /// Our summit when activating (`MY_SOTA_REF`).
    pub my_sota: Field<16>,
    /// Their VUCC grids when they sat on a line or corner (`VUCC_GRIDS`).
    pub vucc: Field<24>,
    /// ADIF propagation mode ("SAT", "RPT", "INTERNET" ...).
    pub prop: Field<8>,
    /// Satellite name (`SAT_NAME`, "AO-91"), needed by LoTW for a
    /// satellite contact.
    pub sat: Field<16>,
    /// How it was confirmed: [`QSL_CARD`], [`QSL_LOTW`], [`QSL_EQSL`].
    pub qsl: u8,
}

impl AwardQso {
    pub const fn new() -> Self {
        AwardQso {
            id: 0,
            base: Qso::new(),
            dxcc: 0,
            cqz: 0,
            ituz: 0,
            cont: Field::new(),
            state: Field::new(),
            iota: Field::new(),
            pota: Field::new(),
            my_pota: Field::new(),
            sota: Field::new(),
            my_sota: Field::new(),
            vucc: Field::new(),
            prop: Field::new(),
            sat: Field::new(),
            qsl: 0,
        }
    }

    /// The award fields of a plain log record: the POTA parks it carries.
    pub fn from_qso(q: &Qso) -> Self {
        let mut a = AwardQso::new();
        a.base = *q;
        a.pota.set_upper(q.their_park.as_bytes());
        a.my_pota.set_upper(q.my_park.as_bytes());
        a
    }

    /// Was it made through a repeater, the internet or another relay that
    /// the ARRL awards do not count (satellites aside)?
    pub fn relayed(&self) -> bool {
        let p = self.prop.as_bytes();
        ["RPT", "INTERNET", "ECH", "IRL"]
            .iter()
            .any(|m| p.eq_ignore_ascii_case(m.as_bytes()))
    }

    /// Through a satellite?
    pub fn satellite(&self) -> bool {
        self.prop.as_bytes().eq_ignore_ascii_case(b"SAT")
    }
}
