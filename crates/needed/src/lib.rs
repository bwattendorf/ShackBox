//! "Is this station needed?" — the one place that knows which contact
//! counts for which award and why not.
//!
//! - [`rule`]: a data table, one row per award and variant (DXCC, WAS,
//!   VUCC, FFMA, WAC, Triple Play, America 250, POTA, SOTA, WWFF checked;
//!   WAZ, WPX, IOTA, USA-CA with strict defaults and marked not checked).
//! - [`classify`]: the stateless [`classify`](classify::classify) — does a
//!   contact count toward an award, and if not, one [`reason`] why.
//! - [`store`]: a compact record of worked and confirmed units per award
//!   slot, in memory the caller lends, saved and loaded as bytes with a
//!   version, the log id it is good through and a CRC.
//! - [`evaluate`]: for a candidate, the status of every award that is on
//!   and the single flag worth showing.
//! - [`awardsfile`]: the operator's AWARDS.TXT (which awards and variants
//!   are on), read so a damaged file never fails.
//!
//! `no_std`, no allocation, no floating point. It only reads the log and
//! reports; nothing here transmits and there is no network code.
#![cfg_attr(not(test), no_std)]

pub mod awardsfile;
pub mod classify;
pub mod evaluate;
pub mod geo;
pub mod mode;
pub mod reason;
pub mod rule;
pub mod store;

pub use awards::{AwardQso, QSL_CARD, QSL_EQSL, QSL_LOTW};
pub use classify::{classify, Contact, Credit, Verdict};
pub use evaluate::{AwardStatus, Candidate, Flag, On, Outcome};
pub use geo::Loc;
pub use reason::Reason;
pub use rule::{Award, Family, Rule, AWARDS, RULES};
pub use store::Needed;
