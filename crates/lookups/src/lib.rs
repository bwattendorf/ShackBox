//! Online call lookups for ShackBox: the library side.
//!
//! Four services, each used only within its published terms and only with
//! the operator's own account (docs/cloud/lookups.md has the terms):
//!
//! - [`Service::Qrz`]: QRZ.com's XML data service. The operator's own QRZ
//!   login gives a session key ([`qrz::login_path`], [`qrz::parse_session`]);
//!   one request a call ([`qrz::call_path`], [`qrz::parse_call`]).
//! - [`Service::HamQth`]: HamQTH's XML callbook. The operator's own HamQTH
//!   login gives a session id good for an hour ([`hamqth`]).
//! - [`Service::RadioId`]: RadioID.net's DMR user records, ID to call and
//!   call to ID ([`radioid`]), and its bulk user list's CSV rows.
//! - [`Service::AprsFi`]: aprs.fi's API with the operator's own key,
//!   position (`loc`) and weather (`wx`) ([`aprsfi`]).
//!
//! The crate builds the request (host, path and query: [`url::Request`])
//! and reads the answer's body. It has no HTTP or TLS code: the firmware
//! fetches, over HTTPS only, with [`USER_AGENT`].
//!
//! The rules ([`policy`]): every service OFF until the operator turns it
//! on and (but RadioID) enters credentials; only stations actually heard
//! are asked about, one at a time; per-service gaps, daily caps and a
//! backoff after failures; answers cached ([`cache`]) and not asked again
//! while fresh. Passwords, session keys and API keys live in
//! [`secret::Secret`], whose `Debug` shows `***`, and request paths are
//! logged only through [`url::redact`].
//!
//! `no_std`, no allocation, no floating point; nothing here panics on any
//! input.
#![cfg_attr(not(test), no_std)]

pub mod aprsfi;
pub mod cache;
pub mod hamqth;
mod jtext;
pub mod policy;
pub mod qrz;
pub mod radioid;
pub mod record;
pub mod secret;
pub mod text;
pub mod url;
mod xml;

/// The program name sent to every service (QRZ's `agent`, HamQTH's `prg`).
/// No version, no call sign, no e-mail: nothing about the operator.
pub const PROGRAM: &str = "ShackBox";

/// The HTTP User-Agent for every request. aprs.fi's terms ask for the
/// program's name, version and a link to its home page; the project's
/// public page is the link (it is not anybody's contact data).
pub const USER_AGENT: &str = "ShackBox/0.1 (+https://github.com/bwattendorf/ShackBox)";

/// The online services.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Service {
    Qrz = 0,
    HamQth = 1,
    RadioId = 2,
    AprsFi = 3,
}

impl Service {
    pub const ALL: [Service; 4] = [
        Service::Qrz,
        Service::HamQth,
        Service::RadioId,
        Service::AprsFi,
    ];

    pub fn from_u8(v: u8) -> Option<Service> {
        Service::ALL.get(usize::from(v)).copied()
    }

    pub fn index(self) -> usize {
        self as usize
    }

    /// A short name for screens and the credit line.
    pub fn name(self) -> &'static str {
        match self {
            Service::Qrz => "QRZ",
            Service::HamQth => "HamQTH",
            Service::RadioId => "RadioID",
            Service::AprsFi => "aprs.fi",
        }
    }

    /// The host every request goes to (always HTTPS, port 443).
    pub fn host(self) -> &'static str {
        match self {
            Service::Qrz => "xmldata.qrz.com",
            Service::HamQth => "www.hamqth.com",
            Service::RadioId => "radioid.net",
            Service::AprsFi => "api.aprs.fi",
        }
    }

    /// Whether the service needs the operator's credentials (a login or an
    /// API key). RadioID's user lookup is public.
    pub fn needs_credentials(self) -> bool {
        !matches!(self, Service::RadioId)
    }

    /// Whether the service has a login step that gives a session.
    pub fn has_session(self) -> bool {
        matches!(self, Service::Qrz | Service::HamQth)
    }
}

/// Why an answer gave no record.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Fail {
    /// The service does not know the call (or ID).
    NotFound,
    /// The session key is no longer good: log in again, then retry once.
    SessionExpired,
    /// The login was refused (wrong user name, password or key).
    BadLogin,
    /// The service said something else went wrong (its words are in the
    /// answer; show them to the operator, QRZ's spec asks for that).
    Service,
    /// Not an answer of the expected shape.
    Malformed,
}

impl Fail {
    /// The C code (`SBX_LOOKUP_E_*`).
    pub fn code(self) -> i32 {
        match self {
            Fail::NotFound => -1,
            Fail::SessionExpired => -2,
            Fail::BadLogin => -3,
            Fail::Service => -4,
            Fail::Malformed => -5,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn services_round_trip_and_are_https_hosts() {
        for s in Service::ALL {
            assert_eq!(Service::from_u8(s as u8), Some(s));
            assert!(s.host().contains('.'));
        }
        assert_eq!(Service::from_u8(4), None);
        assert!(!Service::RadioId.needs_credentials());
        assert!(Service::AprsFi.needs_credentials() && !Service::AprsFi.has_session());
    }

    #[test]
    fn user_agent_names_the_program_and_nobody() {
        assert!(USER_AGENT.starts_with(PROGRAM));
        assert!(!USER_AGENT.contains('@'));
        assert!(!PROGRAM.contains(' '));
    }
}
