//! LoTW through the operator's own TQSL: the companion writes the new
//! contacts to an ADIF file and runs TQSL's documented command line on it,
//! so the LoTW certificate never leaves TQSL. Options used (ARRL, "TQSL
//! command line", lotw.arrl.org/lotw-help/cmdline/):
//!
//! - `-x`: batch mode (status on standard error, then TQSL exits)
//! - `-d`: no QSO date-range dialog
//! - `-a compliant`: skip duplicates and out-of-range contacts, sign the rest
//! - `-l <station location>`: the operator's Station Location in TQSL
//! - `-u`: upload the signed log to LoTW (only on a real send)
//! - the ADIF file last
//!
//! No password is passed (`-p` would put it on the command line): the
//! operator's certificate must open without a prompt, or TQSL asks.

use crate::Error;
use std::ffi::OsString;
use std::path::{Path, PathBuf};
use std::process::Command;

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Tqsl {
    pub path: PathBuf,
    pub location: String,
}

/// TQSL's documented status codes.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Status {
    /// 0: every contact signed and saved or uploaded.
    Success,
    /// 1: cancelled by the user.
    Cancelled,
    /// 2: rejected by LoTW.
    Rejected,
    /// 3: unexpected response from the TQSL server.
    ServerResponse,
    /// 4: TQSL error.
    TqslError,
    /// 5: TQSLlib error.
    LibError,
    /// 6: unable to open the input file.
    InputFile,
    /// 7: unable to open the output file.
    OutputFile,
    /// 8: nothing processed: all duplicates or out of date range.
    AllDuplicates,
    /// 9: some processed, some ignored as duplicates or out of range.
    SomeDuplicates,
    /// 10: command syntax error.
    Syntax,
    /// 11: LoTW connection error.
    Connection,
    /// Any other code, or killed (`None`).
    Other(Option<i32>),
}

impl Status {
    pub fn from_code(c: Option<i32>) -> Status {
        match c {
            Some(0) => Status::Success,
            Some(1) => Status::Cancelled,
            Some(2) => Status::Rejected,
            Some(3) => Status::ServerResponse,
            Some(4) => Status::TqslError,
            Some(5) => Status::LibError,
            Some(6) => Status::InputFile,
            Some(7) => Status::OutputFile,
            Some(8) => Status::AllDuplicates,
            Some(9) => Status::SomeDuplicates,
            Some(10) => Status::Syntax,
            Some(11) => Status::Connection,
            c => Status::Other(c),
        }
    }

    /// Are this file's contacts with LoTW now (so the LoTW marker may
    /// move)? Duplicates count: LoTW already has them.
    pub fn handed_over(self) -> bool {
        matches!(
            self,
            Status::Success | Status::AllDuplicates | Status::SomeDuplicates
        )
    }

    /// Worth trying again later unchanged (network trouble)?
    pub fn retry_later(self) -> bool {
        matches!(self, Status::ServerResponse | Status::Connection)
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Outcome {
    pub status: Status,
    /// TQSL's last line on standard error ("Final Status: ...").
    pub last_line: String,
}

impl Tqsl {
    /// The arguments for signing `file` (and uploading it with `upload`).
    pub fn args(&self, file: &Path, upload: bool) -> Vec<OsString> {
        let mut a: Vec<OsString> = ["-x", "-d", "-a", "compliant", "-l"]
            .iter()
            .map(OsString::from)
            .collect();
        a.push(OsString::from(&self.location));
        if upload {
            a.push(OsString::from("-u"));
        }
        a.push(file.as_os_str().to_os_string());
        a
    }

    /// The command as text, for a dry run.
    pub fn command_line(&self, file: &Path, upload: bool) -> String {
        let q = |s: &std::ffi::OsStr| {
            let s = s.to_string_lossy();
            if s.contains(' ') {
                format!("\"{s}\"")
            } else {
                s.into_owned()
            }
        };
        let mut t = q(self.path.as_os_str());
        for a in self.args(file, upload) {
            t.push(' ');
            t += &q(&a);
        }
        t
    }

    /// Run TQSL and wait for it.
    pub fn run(&self, file: &Path, upload: bool) -> Result<Outcome, Error> {
        if self.location.trim().is_empty() {
            return Err(Error::Config(
                "set tqsl_location (a TQSL Station Location)".into(),
            ));
        }
        let out = Command::new(&self.path)
            .args(self.args(file, upload))
            .output()
            .map_err(|e| {
                Error::Config(format!("cannot run TQSL ({}): {e}", self.path.display()))
            })?;
        let err = String::from_utf8_lossy(&out.stderr);
        Ok(Outcome {
            status: Status::from_code(out.status.code()),
            last_line: err
                .lines()
                .rev()
                .find(|l| !l.trim().is_empty())
                .unwrap_or("")
                .trim()
                .to_string(),
        })
    }
}
