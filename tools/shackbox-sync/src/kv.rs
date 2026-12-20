//! `name = value` text files (the settings and the secrets file).
//!
//! One item per line; `#` starts a comment line; blank lines are skipped;
//! names are not case sensitive; the value is the rest of the line with
//! spaces trimmed (no quoting). A line without `=` is an error with its
//! line number. Error messages name the line, never its value (it may be a
//! secret).

use crate::Error;
use std::collections::BTreeMap;

pub fn parse(text: &str) -> Result<BTreeMap<String, String>, Error> {
    let mut m = BTreeMap::new();
    for (i, line) in text.lines().enumerate() {
        let line = line.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        let Some((k, v)) = line.split_once('=') else {
            return Err(Error::Config(format!("line {}: no '='", i + 1)));
        };
        let k = k.trim().to_ascii_lowercase();
        if k.is_empty() {
            return Err(Error::Config(format!("line {}: no name", i + 1)));
        }
        m.insert(k, v.trim().to_string());
    }
    Ok(m)
}
