//! The on-radio half of the one-click bug report: assemble one small text
//! file for the SD card and redact every secret as it is written, so the
//! file that lands on the card is already safe to attach to a public issue.
//!
//! This is the counterpart to the PC validator/scrubber `tools/bug_scrub.py`
//! (the folder bundle in `docs/BUG_BUNDLE.md`): that one strips a folder the
//! radio wrote *afterwards*; this crate strips at the source, so the single
//! file never holds a secret in the first place. The never-share list and
//! the grid rule are the same (`docs/BUG_REPORT.md`). The PC side that turns
//! the file into a readable report is `tools/bugreport_render.py`.
//!
//! # The bundle is one text file
//!
//! [`Builder`] writes, into a caller-owned buffer, a file of the shape in
//! `docs/BUG_REPORT.md`:
//!
//! ```text
//! SHACKBOX-BUGREPORT 1
//! [VERSION]
//! ...
//! [WHERE]
//! ...
//! [SETTINGS]
//! key: value
//! ...
//! [STARTLOG]
//! ...
//! [LOG]
//! ...
//! [SCREENSHOT]
//! file: \SHACKBOX\BUGS\BUG0001\SCREEN.BMP
//! ```
//!
//! # Redaction (two nets, both in the engine, never the UI)
//!
//! 1. **By value.** The radio knows its own secret values, so [`Secrets`]
//!    carries the literal bytes of each (the Wi-Fi name and password, the
//!    console password, the Winlink key, the serial number, the EEPROM tag,
//!    …). Every occurrence of any of them, in any line of any section, is
//!    replaced by `***`. This catches a secret in any shape, even a bare
//!    serial with no label, which the key/pattern PC scrubber would miss.
//! 2. **By key.** A `key: value` (or `key=value`) line whose key names a
//!    secret ([`key_rule`] → [`KeyRule::Drop`]) is dropped whole, even if
//!    the firmware forgot to list its value. A grid/locator key
//!    ([`KeyRule::GridTo4`]) keeps only the first four characters of its
//!    value.
//!
//! The station grid in [`Secrets::grid`] is trimmed to its first four
//! characters wherever it appears by value, so `FN42` is kept and
//! `FN42ab`/`FN42ab12` becomes `FN42`. Callsigns are public and are kept.
//!
//! `no_std`, no allocation, never panics on any input. Everything writes
//! into the caller's buffer and reports an overflow rather than growing.

#![no_std]
#![forbid(unsafe_code)]

/// The most characters of a Maidenhead grid ever kept (field + square).
pub const GRID_KEEP: usize = 4;

/// The first line of every bundle, and the current format version.
pub const MAGIC: &[u8] = b"SHACKBOX-BUGREPORT 1";

/// What to do with a `key: value` line, decided from its key alone.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum KeyRule {
    /// A normal line: keep it (its value is still value-scrubbed).
    Keep,
    /// A secret-bearing key: drop the whole line.
    Drop,
    /// A grid/locator key: keep only the first [`GRID_KEEP`] characters of
    /// the value.
    GridTo4,
}

/// Lower-case ASCII in place into `buf`, returning the filled slice. Bytes
/// past `buf` are dropped (keys are short; callers pass an ample buffer).
fn lower<'a>(key: &[u8], buf: &'a mut [u8]) -> &'a [u8] {
    let mut n = 0usize;
    for &b in key {
        match buf.get_mut(n) {
            Some(d) => {
                *d = b.to_ascii_lowercase();
                n += 1;
            }
            None => break,
        }
    }
    buf.get(..n).unwrap_or(&[])
}

/// Is `needle` a substring of `hay`? (Both already lower-case.)
fn has(hay: &[u8], needle: &[u8]) -> bool {
    if needle.is_empty() || needle.len() > hay.len() {
        return needle.is_empty();
    }
    let last = hay.len() - needle.len();
    (0..=last).any(|i| hay.get(i..i + needle.len()) == Some(needle))
}

/// Keys whose line is dropped whole. Lower-case; matched as substrings, so
/// each is chosen not to collide with a real, non-secret setting name:
/// `passw` (not `passband`), `pwd`, `psk`, `ssid`, `wifi`, `wlan`, `wpa`,
/// `secret`, `token`, the API-key spellings, `auth`, `serial`, `s/n`,
/// `eeprom`, the address spellings and the home-position keys. `mac` on its
/// own is not here (it is a substring of `macro`); only `mac addr`/`macaddr`
/// is. `key` on its own is not here (`keyer`, `key speed`); the Winlink key
/// is caught by [`is_winlink_key`].
const DROP_KEYS: &[&[u8]] = &[
    b"passw",
    b"pwd",
    b"psk",
    b"ssid",
    b"wifi",
    b"wlan",
    b"wpa",
    b"secret",
    b"token",
    b"apikey",
    b"api key",
    b"api_key",
    b"api-key",
    b"auth",
    b"serial",
    b"s/n",
    b"eeprom",
    b"mac addr",
    b"macaddr",
    b"bluetooth",
    b"bt addr",
    b"btaddr",
    b"usb id",
    b"usbid",
    b"latitude",
    b"longitude",
    b"position",
];

/// Grid/locator keys: keep only the first [`GRID_KEEP`] characters.
const GRID_KEYS: &[&[u8]] = &[b"grid", b"locator", b"maidenhead", b"qth loc"];

/// The Winlink key: a key mentioning Winlink together with a key/password
/// word. `winlink gateway`/`winlink route` stay (useful, not secret).
fn is_winlink_key(lk: &[u8]) -> bool {
    has(lk, b"winlink") && (has(lk, b"key") || has(lk, b"passw") || has(lk, b"pwd"))
}

/// Decide a key's rule. Case-insensitive; the key is the text before the
/// first `:` or `=` of a line (pass it without that separator).
pub fn key_rule(key: &[u8]) -> KeyRule {
    let mut buf = [0u8; 64];
    let lk = lower(key, &mut buf);
    if DROP_KEYS.iter().any(|k| has(lk, k)) || is_winlink_key(lk) {
        return KeyRule::Drop;
    }
    if GRID_KEYS.iter().any(|k| has(lk, k)) {
        return KeyRule::GridTo4;
    }
    KeyRule::Keep
}

/// The literal secret values the radio knows about, scrubbed wherever they
/// appear, plus the station grid (trimmed to four characters wherever it
/// appears). The caller fills these from the radio's own settings; an empty
/// list still leaves the by-key net in force.
#[derive(Clone, Copy, Default)]
pub struct Secrets<'a> {
    /// Exact byte strings never allowed in the output; each occurrence
    /// becomes `***`. Empty entries are ignored.
    pub values: &'a [&'a [u8]],
    /// The station's Maidenhead grid; every occurrence is cut to its first
    /// [`GRID_KEEP`] characters. `None` leaves grids to the by-key rule.
    pub grid: Option<&'a [u8]>,
}

impl<'a> Secrets<'a> {
    /// The replacement for the grid: its first [`GRID_KEEP`] characters.
    fn grid_prefix(&self) -> Option<&'a [u8]> {
        self.grid
            .map(|g| g.get(..GRID_KEEP.min(g.len())).unwrap_or(g))
    }

    /// Would the grid, replaced by its 4-char prefix, change here? Only when
    /// the full grid is longer than what is kept.
    fn grid_is_long(&self) -> bool {
        self.grid.map(|g| g.len() > GRID_KEEP).unwrap_or(false)
    }

    /// The longest secret (or the long grid) that starts exactly at `s`:
    /// returns (matched length, replacement bytes).
    fn match_at(&self, s: &[u8]) -> Option<(usize, &'a [u8])> {
        let mut best: Option<(usize, &'a [u8])> = None;
        if self.grid_is_long() {
            if let (Some(g), Some(p)) = (self.grid, self.grid_prefix()) {
                if s.len() >= g.len() && s.get(..g.len()) == Some(g) {
                    best = Some((g.len(), p));
                }
            }
        }
        for v in self.values {
            if v.is_empty() || s.len() < v.len() {
                continue;
            }
            if s.get(..v.len()) == Some(*v) {
                let better = best.map(|(n, _)| v.len() > n).unwrap_or(true);
                if better {
                    best = Some((v.len(), b"***"));
                }
            }
        }
        best
    }
}

/// A bounds-checked append-only writer over the caller's buffer.
struct Out<'a> {
    buf: &'a mut [u8],
    n: usize,
    ok: bool,
}

impl<'a> Out<'a> {
    fn new(buf: &'a mut [u8]) -> Self {
        Out {
            buf,
            n: 0,
            ok: true,
        }
    }

    fn put(&mut self, s: &[u8]) {
        if !self.ok {
            return;
        }
        match self
            .n
            .checked_add(s.len())
            .and_then(|end| self.buf.get_mut(self.n..end))
        {
            Some(d) => {
                d.copy_from_slice(s);
                self.n += s.len();
            }
            None => self.ok = false,
        }
    }

    /// Write `v` with every secret and the long grid scrubbed.
    fn put_scrubbed(&mut self, v: &[u8], secrets: &Secrets) {
        let mut i = 0usize;
        while let Some(rest) = v.get(i..) {
            if rest.is_empty() {
                break;
            }
            match secrets.match_at(rest) {
                Some((len, rep)) if len > 0 => {
                    self.put(rep);
                    i += len;
                }
                _ => {
                    // Copy one byte; a non-empty rest always has a first.
                    if let Some(&b) = rest.first() {
                        self.put(&[b]);
                    }
                    i += 1;
                }
            }
        }
    }

    fn done(self) -> Option<usize> {
        self.ok.then_some(self.n)
    }
}

/// Split a line into (key, value) at the first `:` or `=`, trimming one
/// space after the separator. `None` when the line is not `key sep value`.
fn split_kv(line: &[u8]) -> Option<(&[u8], &[u8])> {
    let pos = line.iter().position(|&c| c == b':' || c == b'=')?;
    let key = line.get(..pos)?;
    if key.is_empty() {
        return None;
    }
    let mut val = line.get(pos + 1..)?;
    if val.first() == Some(&b' ') {
        val = val.get(1..).unwrap_or(&[]);
    }
    Some((key, val))
}

/// Keep the first [`GRID_KEEP`] non-space characters of a grid value.
fn grid_trim(val: &[u8]) -> &[u8] {
    let start = val.iter().take_while(|&&c| c == b' ').count();
    let g = val.get(start..).unwrap_or(&[]);
    g.get(..GRID_KEEP.min(g.len())).unwrap_or(g)
}

// ----- the shared emit helpers: one place per kind of line -----

/// `[NAME]\n`.
fn emit_section(out: &mut Out, name: &[u8]) {
    out.put(b"[");
    out.put(name);
    out.put(b"]\n");
}

/// A `key: value` setting: the key rule decides, then the value is
/// value-scrubbed; the key is written verbatim.
fn emit_setting(out: &mut Out, key: &[u8], value: &[u8], secrets: &Secrets) {
    match key_rule(key) {
        KeyRule::Drop => (),
        KeyRule::GridTo4 => {
            out.put(key);
            out.put(b": ");
            out.put_scrubbed(grid_trim(value), secrets);
            out.put(b"\n");
        }
        KeyRule::Keep => {
            out.put(key);
            out.put(b": ");
            out.put_scrubbed(value, secrets);
            out.put(b"\n");
        }
    }
}

/// A version/info line: scrubbed by value; dropped whole if its key is a
/// secret key; a grid-keyed line trimmed to four characters.
fn emit_info(out: &mut Out, line: &[u8], secrets: &Secrets) {
    if let Some((key, value)) = split_kv(line) {
        match key_rule(key) {
            KeyRule::Drop => return,
            KeyRule::GridTo4 => {
                emit_setting(out, key, value, secrets);
                return;
            }
            KeyRule::Keep => {}
        }
    }
    out.put_scrubbed(line, secrets);
    out.put(b"\n");
}

/// A free-text log line: scrubbed by value; dropped if it parses as a
/// secret-keyed `key: value`.
fn emit_log(out: &mut Out, line: &[u8], secrets: &Secrets) {
    if let Some((key, _)) = split_kv(line) {
        if key_rule(key) == KeyRule::Drop {
            return;
        }
    }
    out.put_scrubbed(line, secrets);
    out.put(b"\n");
}

/// Builds one bug-report file into the caller's buffer, redacting as it
/// writes. Create it with [`Builder::new`] (which writes the first line),
/// add sections and lines, then [`Builder::finish`].
pub struct Builder<'a, 'b> {
    out: Out<'a>,
    secrets: Secrets<'b>,
}

impl<'a, 'b> Builder<'a, 'b> {
    /// Start a bundle in `buf`, writing the magic line.
    pub fn new(buf: &'a mut [u8], secrets: Secrets<'b>) -> Self {
        let mut out = Out::new(buf);
        out.put(MAGIC);
        out.put(b"\n");
        Builder { out, secrets }
    }

    /// Write a `[NAME]` section header. Use the SECTION_* constants.
    pub fn section(&mut self, name: &[u8]) {
        emit_section(&mut self.out, name);
    }

    /// A version/info line: secrets and the long grid are scrubbed; a
    /// secret-keyed line (a stray `serial: ...`) is dropped.
    pub fn line(&mut self, line: &[u8]) {
        emit_info(&mut self.out, line, &self.secrets);
    }

    /// A `key: value` setting line (the key decides; see [`key_rule`]).
    pub fn setting(&mut self, key: &[u8], value: &[u8]) {
        emit_setting(&mut self.out, key, value, &self.secrets);
    }

    /// A free-text log line (start log or run log).
    pub fn log_line(&mut self, line: &[u8]) {
        emit_log(&mut self.out, line, &self.secrets);
    }

    /// The screenshot reference section: a card path, value-scrubbed in
    /// case a secret leaked into a file name.
    pub fn screenshot(&mut self, path: &[u8]) {
        emit_section(&mut self.out, SECTION_SCREENSHOT);
        self.out.put(b"file: ");
        self.out.put_scrubbed(path, &self.secrets);
        self.out.put(b"\n");
    }

    /// The bundle's length so far, or `None` if the buffer overflowed (then
    /// nothing written is valid: give a bigger buffer).
    pub fn finish(self) -> Option<usize> {
        self.out.done()
    }
}

/// The outcome of appending one unit to a buffer, for a caller (such as the
/// C interface) that keeps its own running offset.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Append {
    /// `n` bytes were written.
    Wrote(usize),
    /// Nothing was written: a secret-keyed line, dropped whole.
    Dropped,
    /// The buffer was too small; nothing usable was written.
    NoRoom,
}

fn appended(out: Out, before_empty: bool) -> Append {
    match out.done() {
        Some(0) if !before_empty => Append::Dropped,
        Some(n) => Append::Wrote(n),
        None => Append::NoRoom,
    }
}

/// Append a `[name]\n` section header into `out` (the unused tail of a
/// bundle buffer). Returns how many bytes were written.
pub fn append_section(name: &[u8], out: &mut [u8]) -> Append {
    let mut o = Out::new(out);
    emit_section(&mut o, name);
    appended(o, true)
}

/// Append a redacted version/info line (with its newline) into `out`.
pub fn append_info(line: &[u8], secrets: &Secrets, out: &mut [u8]) -> Append {
    let mut o = Out::new(out);
    emit_info(&mut o, line, secrets);
    appended(o, false)
}

/// Append a redacted `key: value` setting line (with its newline).
pub fn append_setting(key: &[u8], value: &[u8], secrets: &Secrets, out: &mut [u8]) -> Append {
    let mut o = Out::new(out);
    emit_setting(&mut o, key, value, secrets);
    appended(o, false)
}

/// Append a redacted free-text log line (with its newline).
pub fn append_log(line: &[u8], secrets: &Secrets, out: &mut [u8]) -> Append {
    let mut o = Out::new(out);
    emit_log(&mut o, line, secrets);
    appended(o, false)
}

/// Section names used in the bundle.
pub const SECTION_VERSION: &[u8] = b"VERSION";
pub const SECTION_WHERE: &[u8] = b"WHERE";
pub const SECTION_SETTINGS: &[u8] = b"SETTINGS";
pub const SECTION_STARTLOG: &[u8] = b"STARTLOG";
pub const SECTION_LOG: &[u8] = b"LOG";
pub const SECTION_SCREENSHOT: &[u8] = b"SCREENSHOT";

/// Redact one line on its own (for callers that do not use [`Builder`] and
/// for tests): `None` if the line is dropped, otherwise the scrubbed line
/// written into `out` (no trailing newline) and its length.
///
/// `kv` chooses the treatment: `true` for a settings line (grid keys are
/// trimmed), `false` for free text (only secret-keyed lines are dropped).
pub fn redact_line(line: &[u8], secrets: &Secrets, kv: bool, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    if kv {
        let (key, value) = split_kv(line)?;
        match key_rule(key) {
            KeyRule::Drop => return None,
            KeyRule::GridTo4 => {
                o.put(key);
                o.put(b": ");
                o.put_scrubbed(grid_trim(value), secrets);
            }
            KeyRule::Keep => {
                o.put(key);
                o.put(b": ");
                o.put_scrubbed(value, secrets);
            }
        }
    } else {
        if let Some((key, _)) = split_kv(line) {
            if key_rule(key) == KeyRule::Drop {
                return None;
            }
        }
        o.put_scrubbed(line, secrets);
    }
    o.done()
}
