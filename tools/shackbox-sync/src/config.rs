//! Settings (`config.txt`) and secrets (`secrets.txt`), both in the
//! companion's own folder outside any repository.
//!
//! The folder is `--home DIR`, else `SHACKBOX_SYNC_HOME`, else
//! `%APPDATA%\ShackBox\sync` on Windows and `$XDG_CONFIG_HOME/shackbox-sync`
//! or `~/.config/shackbox-sync` elsewhere.
//!
//! `config.txt` (nothing secret):
//! ```text
//! my_call = N0CALL
//! port = 52706
//! bind = 0.0.0.0
//! tqsl = C:\Program Files (x86)\TrustedQSL\tqsl.exe
//! tqsl_location = Home
//! curl = curl
//! chunk = 2048
//! pace_ms = 1000
//! ```
//! `secrets.txt` (the operator writes it; never commit, never share):
//! `clublog_email`, `clublog_password` (Club Log's application password),
//! `clublog_api_key`, `qrz_api_key`, `eqsl_user`, `eqsl_password`,
//! `lotw_login`, `lotw_password`.

use crate::kv;
use crate::{Error, Secret};
use std::collections::BTreeMap;
use std::path::{Path, PathBuf};

/// The default TCP port the companion listens on for the radio. The
/// protocol draft names none; the radio side must use the same.
pub const DEFAULT_PORT: u16 = 52706;

#[derive(Clone, Debug)]
pub struct Config {
    pub my_call: String,
    pub port: u16,
    /// Address to listen on (all of this PC's by default; 127.0.0.1 for
    /// tests on one machine).
    pub bind: String,
    pub tqsl: Option<PathBuf>,
    pub tqsl_location: Option<String>,
    pub curl: PathBuf,
    /// Most ADIF bytes asked for in one RECORDS frame.
    pub chunk: u16,
    /// Wait between two upload requests to one service, in ms.
    pub pace_ms: u64,
}

impl Default for Config {
    fn default() -> Self {
        Config {
            my_call: String::new(),
            port: DEFAULT_PORT,
            bind: "0.0.0.0".into(),
            tqsl: None,
            tqsl_location: None,
            curl: PathBuf::from("curl"),
            chunk: 2048,
            pace_ms: 1000,
        }
    }
}

/// Largest `chunk`: the frame payload less the RECORDS header.
pub const MAX_CHUNK: u16 = (awards::sync::proto::MAX_PAYLOAD - 8) as u16;

impl Config {
    pub fn parse(text: &str) -> Result<Config, Error> {
        let m = kv::parse(text)?;
        let mut c = Config::default();
        for (k, v) in &m {
            match k.as_str() {
                "my_call" => c.my_call = v.to_ascii_uppercase(),
                "port" => c.port = num(k, v)?,
                "bind" => c.bind = v.clone(),
                "tqsl" => c.tqsl = Some(PathBuf::from(v)),
                "tqsl_location" => c.tqsl_location = Some(v.clone()),
                "curl" => c.curl = PathBuf::from(v),
                "chunk" => {
                    let n: u16 = num(k, v)?;
                    if !(256..=MAX_CHUNK).contains(&n) {
                        return Err(Error::Config(format!("chunk must be 256..={MAX_CHUNK}")));
                    }
                    c.chunk = n;
                }
                "pace_ms" => c.pace_ms = num(k, v)?,
                _ => return Err(Error::Config(format!("unknown setting '{k}'"))),
            }
        }
        Ok(c)
    }

    /// `config.txt` in `home`; defaults when there is none.
    pub fn load(home: &Path) -> Result<Config, Error> {
        match std::fs::read_to_string(home.join("config.txt")) {
            Ok(t) => Config::parse(&t),
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(Config::default()),
            Err(e) => Err(e.into()),
        }
    }
}

fn num<T: std::str::FromStr>(k: &str, v: &str) -> Result<T, Error> {
    v.parse()
        .map_err(|_| Error::Config(format!("{k}: not a number")))
}

/// The names `secrets.txt` may hold.
pub const SECRET_NAMES: [&str; 8] = [
    "clublog_email",
    "clublog_password",
    "clublog_api_key",
    "qrz_api_key",
    "eqsl_user",
    "eqsl_password",
    "lotw_login",
    "lotw_password",
];

#[derive(Clone, Debug, Default)]
pub struct Secrets {
    map: BTreeMap<String, Secret>,
}

impl Secrets {
    pub fn parse(text: &str) -> Result<Secrets, Error> {
        let mut map = BTreeMap::new();
        for (k, v) in kv::parse(text)? {
            if !SECRET_NAMES.contains(&k.as_str()) {
                return Err(Error::Config(format!("secrets: unknown name '{k}'")));
            }
            if !v.is_empty() {
                map.insert(k, Secret::new(v));
            }
        }
        Ok(Secrets { map })
    }

    /// `secrets.txt` in `home` (or the file given); empty when there is
    /// none.
    pub fn load(path: &Path) -> Result<Secrets, Error> {
        match std::fs::read_to_string(path) {
            Ok(t) => Secrets::parse(&t),
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(Secrets::default()),
            Err(e) => Err(e.into()),
        }
    }

    pub fn get(&self, name: &str) -> Option<&Secret> {
        self.map.get(name)
    }

    /// The secret, or an error naming what to add to `secrets.txt`.
    pub fn need(&self, name: &str) -> Result<&Secret, Error> {
        self.get(name)
            .ok_or_else(|| Error::Config(format!("add {name} to secrets.txt")))
    }

    /// Every secret held, for masking printed text.
    pub fn all(&self) -> Vec<&Secret> {
        self.map.values().collect()
    }
}

/// The companion's folder (see the module notes).
pub fn default_home() -> Option<PathBuf> {
    if let Some(h) = std::env::var_os("SHACKBOX_SYNC_HOME") {
        return Some(PathBuf::from(h));
    }
    if cfg!(windows) {
        return std::env::var_os("APPDATA").map(|a| PathBuf::from(a).join("ShackBox").join("sync"));
    }
    if let Some(x) = std::env::var_os("XDG_CONFIG_HOME") {
        return Some(PathBuf::from(x).join("shackbox-sync"));
    }
    std::env::var_os("HOME").map(|h| PathBuf::from(h).join(".config").join("shackbox-sync"))
}
