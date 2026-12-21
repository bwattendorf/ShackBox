//! Winlink mail for ShackBox, with no computer: the B2F forwarding
//! session a client runs with a Winlink gateway (RMS) over a reliable byte
//! link, which on the radio is the ARDOP ARQ session (`ardop::arq`) or an
//! AX.25 connected-mode link (`ax25link`).
//!
//! - [`session`]: the B2F state machine: handshake (SID, `;FW`, the
//!   gateway's `;PQ` challenge and our `;PR` answer), `FC` proposals with
//!   the `F>` checksum, `FS` answers (accept, reject, defer, resume at an
//!   offset), the compressed data blocks with their checksum, `FF`/`FQ`
//!   and turnover, timeouts. Bytes in, bytes out; it never touches a
//!   radio. It can also play the gateway (or the called station of a
//!   peer-to-peer session).
//! - [`store`]: the outbox and inbox, behind a trait the firmware backs
//!   with files on the SD card.
//! - [`mailbox`]: that store on the SD card: the outbox, drafts, sent
//!   and inbox in `\SHACKBOX\WINLINK`, crash-safe, through file
//!   callbacks.
//! - [`message`]: the Winlink message format (headers, body, attachments),
//!   writing and reading, and message IDs.
//! - [`lzhuf`]: the compression B2F uses, with its CRC.
//! - [`secure`]: the secure-login answer.
//! - [`zero`]: clearing memory that held a secret.
//! - [`telnet`]: the login to the CMS over TCP ("telnet"), before the
//!   B2F session runs over the same connection.
//!
//! Nothing here keys a transmitter: the link underneath does, and it goes
//! through the firmware's transmit switch, power cap, SWR trip and
//! watchdog. The operator's password is lent by the caller for the moment
//! it is needed and is never kept or logged.
//!
//! `no_std`, no allocation.
#![cfg_attr(not(test), no_std)]

pub mod crc;
pub mod lzhuf;
pub mod mailbox;
pub mod md5;
pub mod message;
pub mod proto;
pub mod secure;
pub mod session;
pub mod store;
pub mod telnet;
pub mod zero;
