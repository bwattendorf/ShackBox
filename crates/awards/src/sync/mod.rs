//! Log sync: everything that turns the log into what another program or
//! service takes, and back. Pure functions on caller buffers: there is no
//! network code here, and no secret is stored or logged. A password or key
//! is passed in by the caller for the one payload that needs it and ends up
//! only in the caller's output buffer.
//!
//! - [`export`]: ADIF of the contacts after a sync marker, each once, in
//!   contact-number order, resumable when the buffer or the link runs out.
//! - [`lotw`]: reading a LoTW QSL report and marking the log's contacts
//!   confirmed.
//! - [`confirm`]: confirmations from any ADIF download (Club Log, QRZ,
//!   another logger) applied to the log.
//! - [`export::export_tqsl`]: ADIF for ARRL's TQSL to sign and upload
//!   (ShackBox never signs).
//! - [`upload`]: Club Log, QRZ Logbook and eQSL request bodies and replies,
//!   URL encoding, and a redactor for logging a body safely.
//! - [`proto`]: the frames of the PC companion sync (see
//!   `docs/LOGSYNC.md`), with [`sha256`] for their authentication.

pub mod confirm;
pub mod export;
pub mod lotw;
pub mod proto;
pub mod sha256;
pub mod upload;
