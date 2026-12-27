//! The EchoLink card settings file, `\SHACKBOX\CONFIG\ECHOLINK.TXT`.
//!
//! EchoLink keeps its settings in a file on the card (job 22 takes no
//! settings bytes). The file is plain `KEY=VALUE` lines, one per line;
//! blank lines and lines beginning with `#` are ignored; unknown keys are
//! skipped (so a newer file still loads on an older build). Keys:
//!
//! ```text
//! ENABLE=0            # 0 = off (the default), 1 = the operator turned it on
//! CALL=Q9ABC          # the operator's own validated EchoLink callsign
//! PASS=................# the account password (masked on screen, never logged)
//! NAME=Jo             # the operator's name shown in the directory
//! LOC=RV, New England  # free-text location / description
//! SERVER=naeast.echolink.org   # addressing server (blank = firmware default)
//! PORT=5200           # directory port (blank = 5200)
//! PROXY=              # optional EchoLink proxy host[:port] for NAT/CGNAT
//! ```
//!
//! `ENABLE` defaults to **off**: a missing file, a blank file, a damaged
//! value or `ENABLE=0` all leave EchoLink off, and nothing connects until
//! the operator sets `ENABLE=1`. The password is held so the firmware can
//! use it, but [`Config`]'s `Debug` never prints it and it must never reach
//! a log, a screenshot or a bug report (the same rule as `WIFI.TXT`).

/// Largest callsign kept.
pub const CALL_MAX: usize = 16;
/// Largest password kept.
pub const PASS_MAX: usize = 32;
/// Largest name kept.
pub const NAME_MAX: usize = 24;
/// Largest location string kept.
pub const LOC_MAX: usize = 32;
/// Largest server hostname kept.
pub const HOST_MAX: usize = 48;

/// The parsed EchoLink settings.
#[derive(Clone)]
pub struct Config {
    /// Whether the operator turned EchoLink on. Off unless `ENABLE=1`.
    pub enabled: bool,
    call: Field<CALL_MAX>,
    pass: Field<PASS_MAX>,
    name: Field<NAME_MAX>,
    loc: Field<LOC_MAX>,
    server: Field<HOST_MAX>,
    proxy: Field<HOST_MAX>,
    /// Directory port (defaults to [`crate::dir::PORT`]).
    pub port: u16,
}

impl Default for Config {
    fn default() -> Self {
        Config {
            enabled: false,
            call: Field::new(),
            pass: Field::new(),
            name: Field::new(),
            loc: Field::new(),
            server: Field::new(),
            proxy: Field::new(),
            port: crate::dir::PORT,
        }
    }
}

impl Config {
    /// Parse the whole file text. Never fails: unknown keys and malformed
    /// lines are ignored, and anything absent keeps its safe default (off,
    /// empty, port 5200). This matches the card rule that a damaged value is
    /// harmless.
    pub fn parse(text: &str) -> Config {
        let mut c = Config::default();
        for raw in text.split(|ch| ch == '\n' || ch == '\r') {
            let line = raw.trim();
            if line.is_empty() || line.starts_with('#') {
                continue;
            }
            let Some(eq) = line.find('=') else { continue };
            let key = line.get(..eq).unwrap_or("").trim();
            let val = line.get(eq + 1..).unwrap_or("").trim();
            match key {
                "ENABLE" => c.enabled = val == "1",
                "CALL" => c.call.set(val),
                "PASS" => c.pass.set(val),
                "NAME" => c.name.set(val),
                "LOC" => c.loc.set(val),
                "SERVER" => c.server.set(val),
                "PROXY" => c.proxy.set(val),
                "PORT" => {
                    if let Ok(p) = val.parse::<u16>() {
                        if p != 0 {
                            c.port = p;
                        }
                    }
                }
                _ => {}
            }
        }
        c
    }

    /// Whether the config is usable for a connection: on, with a callsign
    /// and a password. (The firmware still checks Wi-Fi and validation.)
    pub fn is_ready(&self) -> bool {
        self.enabled && !self.call.is_empty() && !self.pass.is_empty()
    }

    /// The operator's callsign.
    pub fn call(&self) -> &str {
        self.call.as_str()
    }
    /// The account password. Caller must never log or display it.
    pub fn password(&self) -> &str {
        self.pass.as_str()
    }
    /// The operator's name.
    pub fn name(&self) -> &str {
        self.name.as_str()
    }
    /// The free-text location.
    pub fn location(&self) -> &str {
        self.loc.as_str()
    }
    /// The addressing server, or `""` to mean the firmware default.
    pub fn server(&self) -> &str {
        self.server.as_str()
    }
    /// The optional proxy `host[:port]`, or `""` for none.
    pub fn proxy(&self) -> &str {
        self.proxy.as_str()
    }
}

impl core::fmt::Debug for Config {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        // Never reveal the password: show only whether one is set.
        f.debug_struct("Config")
            .field("enabled", &self.enabled)
            .field("call", &self.call.as_str())
            .field("password_set", &!self.pass.is_empty())
            .field("name", &self.name.as_str())
            .field("location", &self.loc.as_str())
            .field("server", &self.server.as_str())
            .field("proxy", &self.proxy.as_str())
            .field("port", &self.port)
            .finish()
    }
}

#[derive(Clone)]
struct Field<const N: usize> {
    buf: [u8; N],
    len: usize,
}

impl<const N: usize> Field<N> {
    const fn new() -> Self {
        Field {
            buf: [0; N],
            len: 0,
        }
    }
    fn set(&mut self, s: &str) {
        self.len = 0;
        for &b in s.as_bytes() {
            if (0x20..=0x7E).contains(&b) {
                match self.buf.get_mut(self.len) {
                    Some(p) => {
                        *p = b;
                        self.len += 1;
                    }
                    None => break,
                }
            }
        }
    }
    fn is_empty(&self) -> bool {
        self.len == 0
    }
    fn as_str(&self) -> &str {
        match self.buf.get(..self.len).and_then(|s| core::str::from_utf8(s).ok()) {
            Some(s) => s,
            None => "",
        }
    }
}
