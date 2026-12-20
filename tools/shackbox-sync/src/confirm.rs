//! Confirmations for the radio: a LoTW QSL report (fetched, or a file the
//! operator saved) applied to the pulled log; each contact it newly
//! confirms is queued for the radio, which gets it in the next session's
//! CONFIRM.

use crate::config::Secrets;
use crate::http::{HttpRequest, Method};
use crate::store::Store;
use crate::Error;
use awards::sync::lotw;
use awards::QSL_LOTW;

pub const LOTW_REPORT_URL: &str = "https://lotw.arrl.org/lotwuser/lotwreport.adi";

/// The report request (confirmations since `since`, with details). The
/// address holds the password: LoTW's interface takes it there. Print it
/// only through [`crate::http::show`].
pub fn lotw_request(s: &Secrets, since: &str) -> Result<HttpRequest, Error> {
    let (login, pass) = (s.need("lotw_login")?, s.need("lotw_password")?);
    let mut q = vec![0u8; 1024];
    let n = lotw::query(
        login.expose().as_bytes(),
        pass.expose().as_bytes(),
        since.as_bytes(),
        &mut q,
    )
    .ok_or_else(|| Error::Config("LoTW login too long".into()))?;
    let query = String::from_utf8_lossy(q.get(..n).unwrap_or(&[])).into_owned();
    Ok(HttpRequest {
        method: Method::Get,
        url: format!("{LOTW_REPORT_URL}?{query}"),
        headers: vec![("User-Agent".into(), awards::sync::upload::USER_AGENT.into())],
        body: Vec::new(),
    })
}

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Applied {
    /// Confirmations in the report.
    pub qsls: u32,
    /// Contacts newly queued for the radio.
    pub queued: u32,
    /// Matching contacts the log already had as LoTW-confirmed.
    pub already: u32,
    /// Confirmations matching no pulled contact.
    pub unmatched: u32,
    /// The report's `APP_LoTW_LASTQSL` (kept to ask from next time).
    pub last_qsl: String,
}

/// Apply a LoTW report to the pulled log and queue what it confirms.
pub fn apply_lotw(store: &mut Store, report: &[u8]) -> Result<Applied, Error> {
    let mut log = store.contacts()?;
    let before: Vec<u8> = log.iter().map(|q| q.qsl).collect();
    let a = lotw::apply(report, &mut log)
        .map_err(|_| Error::Refused("not a LoTW report (a login error page?)".into()))?;
    let mut queued = 0;
    for (q, b) in log.iter().zip(before) {
        if q.qsl & QSL_LOTW != 0 && b & QSL_LOTW == 0 && q.id != 0 {
            let had = store.state.pending.get(&q.id).copied().unwrap_or(0)
                | store.state.delivered.get(&q.id).copied().unwrap_or(0);
            store.queue_confirm(q.id, QSL_LOTW);
            if had & QSL_LOTW == 0 {
                queued += 1;
            }
        }
    }
    let last = a.last_qsl.as_str().to_string();
    if !last.is_empty() {
        store.state.lotw_last_qsl = last.clone();
    }
    store.save()?;
    Ok(Applied {
        qsls: a.qsls,
        queued,
        already: a.already,
        unmatched: a.unmatched,
        last_qsl: last,
    })
}
