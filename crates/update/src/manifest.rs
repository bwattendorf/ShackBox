//! The signed update manifest (docs/UPDATE_MANIFEST.md) and its strict,
//! bounded reader.
//!
//! The signature is checked first, over the bytes from the start to the
//! end of the `end` line, before any field is read; only then is the
//! text parsed, and anything unexpected refuses the whole manifest.

use crate::ed25519;

/// The first line: the format and its version. Any other is refused.
pub const MAGIC: &[u8] = b"SBXUPD 1";
/// Longest manifest accepted, signature line included.
pub const MAX_LEN: usize = 8192;
/// Most files in one manifest (v1.0.0-rc.1 has 46).
pub const MAX_FILES: usize = 64;
/// Longest card path, e.g. `SHACKBOX/MAPS/ABCDEFGH.MAP` is 26.
pub const PATH_MAX: usize = 40;
/// Largest single file (APP.BIN is about 1.7 MB today).
pub const MAX_FILE: u32 = 16 * 1024 * 1024;
/// Largest total of all files.
pub const MAX_TOTAL: u64 = 64 * 1024 * 1024;
/// Longest version label.
pub const LABEL_MAX: usize = 32;
/// Longest radio-model name (e.g. `IC-705`). A signed `model` line, so a
/// release for one radio cannot be offered to another (M1).
pub const MODEL_MAX: usize = 16;
/// Most trusted keys (an old and a new release key while changing over).
pub const MAX_KEYS: usize = 4;
/// Longest `notes` text (the optional line after `min-seq`: what the
/// release changes, one line on the radio's update page).
pub const NOTES_MAX: usize = 64;

const SIG_LINE: usize = 4 + 128 + 1; // "sig " + hex + LF

/// Why a manifest was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MfError {
    /// Longer than [`MAX_LEN`], or empty.
    Size,
    /// No `sig` line at the end, or no `end` line before it.
    NoSignature,
    /// The signature is not by any trusted key (or no key was given).
    Signature,
    /// The first line is not `SBXUPD 1`: an unknown format version.
    UnknownFormat,
    /// A line is not what the format says at that place (1-based line).
    Format(u16),
    /// A path that is not a card path (bad characters, not 8.3).
    BadPath(u16),
    /// A path outside the files an update may replace (an Icom file,
    /// settings, EEPROM backups, WIFI.TXT, logs, user files ...).
    Forbidden(u16),
    /// `IC-705/BOOT.BIN`: the loader is installed from the card only,
    /// never over the air (H1). A manifest that lists it is refused so a
    /// bad BOOT.BIN can never reach a radio where only a card reader
    /// could recover it.
    BootOta(u16),
    /// The same file twice (or two whose temporary names would clash).
    Duplicate(u16),
    /// More than [`MAX_FILES`] files, or none.
    FileCount,
    /// A size of 0, above [`MAX_FILE`], or a total above [`MAX_TOTAL`].
    FileSize(u16),
}

/// Which stream of releases.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Channel {
    Release,
    Beta,
}

/// One file of a release.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Entry {
    path: [u8; PATH_MAX],
    plen: u8,
    /// Size in bytes.
    pub size: u32,
    /// SHA-256 of the whole file.
    pub sha256: [u8; 32],
}

impl Entry {
    const EMPTY: Entry = Entry {
        path: [0; PATH_MAX],
        plen: 0,
        size: 0,
        sha256: [0; 32],
    };

    /// The card path, `/` between folders, from the card's root
    /// (e.g. `IC-705/APP.BIN`).
    pub fn path(&self) -> &[u8] {
        self.path.get(..usize::from(self.plen)).unwrap_or(&[])
    }

    /// APP.BIN or DSPPROG.BIN: a release that replaces one is on trial.
    pub fn is_core(&self) -> bool {
        self.path() == APP_PATH || self.path() == DSPPROG_PATH
    }

    /// The temporary name a download is written to: the same folder and
    /// name, extension `N` + the first two letters of its own
    /// (`IC-705/APP.BIN` -> `IC-705/APP.NBI`).
    pub fn temp_path(&self) -> ([u8; PATH_MAX], usize) {
        self.sibling(b'N')
    }

    /// Where the replaced file is kept to go back to: extension `P` + the
    /// first two letters (`IC-705/APP.BIN` -> `IC-705/APP.PBI`).
    pub fn prev_path(&self) -> ([u8; PATH_MAX], usize) {
        self.sibling(b'P')
    }

    fn sibling(&self, c: u8) -> ([u8; PATH_MAX], usize) {
        let p = self.path();
        let mut o = [0u8; PATH_MAX];
        let Some(dot) = p.iter().rposition(|&b| b == b'.') else {
            return (o, 0);
        };
        let (Some(head), Some(e1), Some(e2)) = (p.get(..=dot), p.get(dot + 1), p.get(dot + 2))
        else {
            return (o, 0);
        };
        let n = head.len() + 3;
        if let Some(d) = o.get_mut(..head.len()) {
            d.copy_from_slice(head);
        }
        if let Some(d) = o.get_mut(head.len()..n) {
            d.copy_from_slice(&[c, *e1, *e2]);
        }
        (o, n)
    }
}

/// A checked manifest.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Manifest {
    /// Release number: rises by at least one with every release; the only
    /// thing compared to decide newer or older.
    pub seq: u32,
    /// The oldest installed release this one may update from.
    pub min_seq: u32,
    pub channel: Channel,
    label: [u8; LABEL_MAX],
    label_len: u8,
    model: [u8; MODEL_MAX],
    model_len: u8,
    files: [Entry; MAX_FILES],
    nfiles: u8,
}

impl Manifest {
    pub(crate) const EMPTY: Manifest = Manifest {
        seq: 0,
        min_seq: 0,
        channel: Channel::Release,
        label: [0; LABEL_MAX],
        label_len: 0,
        model: [0; MODEL_MAX],
        model_len: 0,
        files: [Entry::EMPTY; MAX_FILES],
        nfiles: 0,
    };

    /// The version text shown to the operator (e.g. `0.5.0-beta3`).
    pub fn label(&self) -> &[u8] {
        self.label.get(..usize::from(self.label_len)).unwrap_or(&[])
    }

    /// The radio model this release is for (e.g. `IC-705`). A release is
    /// refused unless this matches the build's own model (M1).
    pub fn model(&self) -> &[u8] {
        self.model.get(..usize::from(self.model_len)).unwrap_or(&[])
    }

    pub fn files(&self) -> &[Entry] {
        self.files.get(..usize::from(self.nfiles)).unwrap_or(&[])
    }

    /// Total bytes to download.
    pub fn total(&self) -> u64 {
        self.files().iter().map(|e| u64::from(e.size)).sum()
    }

    /// The entry for a card path, if this release has it.
    pub fn find(&self, path: &[u8]) -> Option<&Entry> {
        self.files().iter().find(|e| e.path() == path)
    }

    /// Does this release replace a core program file (APP.BIN or
    /// DSPPROG.BIN)? Such an install is done on trial (H1): the new build
    /// must start well, or the old one is put back by itself. A release of
    /// only maps or language packs is not.
    pub fn installs_core(&self) -> bool {
        self.files().iter().any(Entry::is_core)
    }
}

/// Check the signature, then read the manifest. `keys` are the trusted
/// release public keys (built into the firmware; at most [`MAX_KEYS`]
/// are looked at).
pub fn read(bytes: &[u8], keys: &[[u8; 32]]) -> Result<Manifest, MfError> {
    let mut m = Manifest::EMPTY;
    read_to(bytes, keys, &mut m)?;
    Ok(m)
}

/// As [`read`], into `slot` where it lies: a manifest is about 7 KB, and
/// the radio's update tasks have 24 KB of stack. `None` if it was refused.
pub(crate) fn read_slot(
    bytes: &[u8],
    keys: &[[u8; 32]],
    slot: &mut Option<Manifest>,
) -> Result<(), MfError> {
    if slot.is_none() {
        put(slot, &Manifest::EMPTY);
    }
    let r = match slot.as_mut() {
        Some(m) => read_to(bytes, keys, m),
        None => Err(MfError::Size), // not reached: just put there
    };
    if r.is_err() {
        *slot = None;
    }
    r
}

/// `m` copied into `slot`; a call of its own, so that its copy is never on
/// the stack under the signature check.
#[inline(never)]
pub(crate) fn put(slot: &mut Option<Manifest>, m: &Manifest) {
    *slot = Some(*m);
}

/// As [`read`], into `m`: only good if this says Ok.
pub(crate) fn read_to(bytes: &[u8], keys: &[[u8; 32]], m: &mut Manifest) -> Result<(), MfError> {
    if bytes.is_empty() || bytes.len() > MAX_LEN {
        return Err(MfError::Size);
    }
    let body_len = bytes
        .len()
        .checked_sub(SIG_LINE)
        .ok_or(MfError::NoSignature)?;
    let (body, sig_line) = bytes.split_at(body_len);
    if !body.ends_with(b"\nend\n") || !sig_line.starts_with(b"sig ") || !sig_line.ends_with(b"\n") {
        return Err(MfError::NoSignature);
    }
    let mut sig = [0u8; 64];
    if !hex(sig_line.get(4..132).unwrap_or(&[]), &mut sig) {
        return Err(MfError::NoSignature);
    }
    if !keys
        .iter()
        .take(MAX_KEYS)
        .any(|k| ed25519::verify(k, body, &sig))
    {
        return Err(MfError::Signature);
    }
    parse(body, m)
}

/// Lowercase hex of exactly `out.len()` bytes.
fn hex(s: &[u8], out: &mut [u8]) -> bool {
    if s.len() != out.len() * 2 {
        return false;
    }
    let nib = |c: u8| match c {
        b'0'..=b'9' => Some(c - b'0'),
        b'a'..=b'f' => Some(c - b'a' + 10),
        _ => None,
    };
    for (o, pair) in out.iter_mut().zip(s.chunks_exact(2)) {
        let (Some(&h), Some(&l)) = (pair.first(), pair.get(1)) else {
            return false;
        };
        let (Some(h), Some(l)) = (nib(h), nib(l)) else {
            return false;
        };
        *o = (h << 4) | l;
    }
    true
}

/// A decimal u32 without leading zeros (other than "0" itself).
fn num(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 10 || (s.len() > 1 && s.first() == Some(&b'0')) {
        return None;
    }
    let mut v: u32 = 0;
    for &c in s {
        if !c.is_ascii_digit() {
            return None;
        }
        v = v.checked_mul(10)?.checked_add(u32::from(c - b'0'))?;
    }
    Some(v)
}

/// `key value` with exactly one space; the value is returned.
fn field<'a>(line: &'a [u8], key: &[u8]) -> Option<&'a [u8]> {
    let rest = line.strip_prefix(key)?.strip_prefix(b" ")?;
    if rest.is_empty() || rest.contains(&b' ') {
        None
    } else {
        Some(rest)
    }
}

/// The notes text: 1..[`NOTES_MAX`] printable ASCII (the whole body is
/// checked for that already), no space at either end, none doubled.
fn notes_ok(t: &[u8]) -> bool {
    !t.is_empty()
        && t.len() <= NOTES_MAX
        && t.first() != Some(&b' ')
        && t.last() != Some(&b' ')
        && !t.windows(2).any(|w| w == b"  ")
}

fn name_ok(s: &[u8], max: usize) -> bool {
    !s.is_empty()
        && s.len() <= max
        && s.iter()
            .all(|&c| c.is_ascii_uppercase() || c.is_ascii_digit() || c == b'_' || c == b'-')
}

/// Card path check: 2 or 3 parts, `/` between, folders 8 characters at
/// most, the file 8.3 with a 3-letter extension, capitals, digits, `_`
/// and `-` only.
fn path_ok(p: &[u8]) -> bool {
    if p.len() > PATH_MAX {
        return false;
    }
    let mut parts = p.split(|&c| c == b'/');
    let mut n = 0;
    let mut last: &[u8] = &[];
    for part in parts.by_ref() {
        n += 1;
        if n > 3 {
            return false;
        }
        last = part;
    }
    if n < 2 {
        return false;
    }
    let dirs = p
        .get(..p.len().saturating_sub(last.len() + 1))
        .unwrap_or(&[]);
    if !dirs.split(|&c| c == b'/').all(|d| name_ok(d, 8)) {
        return false;
    }
    let mut f = last.split(|&c| c == b'.');
    match (f.next(), f.next(), f.next()) {
        (Some(b), Some(e), None) => name_ok(b, 8) && e.len() == 3 && name_ok(e, 3),
        _ => false,
    }
}

/// Base names an update must never write, wherever they are: the user's
/// settings, EEPROM backups, Wi-Fi and network passwords, logs, the DMR
/// ID list.
const NEVER_BASE: [&[u8]; 14] = [
    b"SETTINGS",
    b"SETBAK",
    b"WIFI",
    b"EEPROM",
    b"EECHECK",
    b"EEPR705",
    b"EEPR706",
    b"IDS",
    b"LOG",
    b"LOG1",
    b"LOG2",
    b"LOG3",
    b"HOTSPOT",
    b"WINLINK",
];

/// The card path of the loader, never updated online (H1): it is
/// installed from the card only, so a correctly-signed but broken
/// BOOT.BIN can never reach a radio where only a card reader could put it
/// right. A manifest that lists it is refused ([`MfError::BootOta`]).
pub const BOOT_PATH: &[u8] = b"IC-705/BOOT.BIN";

/// The core program files whose online install is done on trial (H1):
/// after the swap the new build must start well, or the old one is put
/// back by itself. The map and language files do not need it.
pub const APP_PATH: &[u8] = b"IC-705/APP.BIN";
pub const DSPPROG_PATH: &[u8] = b"IC-705/DSPPROG.BIN";

/// The files an update may replace. `*` is any 8.3 name with that
/// extension, in that folder only. BOOT.BIN is NOT here: it is card-only
/// (see [`BOOT_PATH`]).
const ALLOWED: [&[u8]; 9] = [
    b"IC-705/APP.BIN",
    b"IC-705/DSPPROG.BIN",
    b"IC-705/FPGATEST.BIN",
    b"IC-705/WORLD.MAP",
    b"IC-705/APPS/*.BIN",
    b"SHACKBOX/MAPS/*.MAP",
    b"SHACKBOX/LANG/*.TXT",
    b"SHACKBOX/LANG/*.FNT",
    b"SHACKBOX/MAPS/WORLD.MAP",
];

/// May an update write this (already 8.3-checked) path?
pub fn allowed(p: &[u8]) -> bool {
    if !path_ok(p) {
        return false;
    }
    let file = p.rsplit(|&c| c == b'/').next().unwrap_or(&[]);
    let mut f = file.split(|&c| c == b'.');
    let base = f.next().unwrap_or(&[]);
    let ext = f.next().unwrap_or(&[]);
    // Icom's packages (705E140.dat and the like) and anything we never write.
    // The names are the user's files elsewhere: in IC-705/APPS a .BIN is an
    // app of ours (LOG.BIN and WINLINK.BIN are two of them).
    let app = p.starts_with(b"IC-705/APPS/") && ext == b"BIN";
    if ext.eq_ignore_ascii_case(b"DAT") || (!app && NEVER_BASE.contains(&base)) {
        return false;
    }
    ALLOWED
        .iter()
        .any(|a| match a.iter().position(|&c| c == b'*') {
            None => *a == p,
            Some(star) => {
                let (pre, post) = (
                    a.get(..star).unwrap_or(&[]),
                    a.get(star + 1..).unwrap_or(&[]),
                );
                // Same folder only: no further '/' in what '*' stands for.
                p.len() > pre.len() + post.len()
                    && p.starts_with(pre)
                    && p.ends_with(post)
                    && !p
                        .get(pre.len()..p.len() - post.len())
                        .unwrap_or(b"/")
                        .contains(&b'/')
            }
        })
}

fn parse(body: &[u8], m: &mut Manifest) -> Result<(), MfError> {
    if !body
        .iter()
        .all(|&c| c == b'\n' || (0x20..0x7f).contains(&c))
    {
        return Err(MfError::Format(0));
    }
    // Nothing of an earlier manifest stays, one field at a time.
    m.seq = 0;
    m.min_seq = 0;
    m.channel = Channel::Release;
    m.label = [0; LABEL_MAX];
    m.label_len = 0;
    m.model = [0; MODEL_MAX];
    m.model_len = 0;
    m.nfiles = 0;
    for e in &mut m.files {
        *e = Entry::EMPTY;
    }
    // The body ends with "\n", so the last piece of the split is empty.
    let lines = body.strip_suffix(b"\n").unwrap_or(body);
    let mut total: u64 = 0;
    let mut ended = false;
    for (i, line) in lines.split(|&c| c == b'\n').enumerate() {
        let no = u16::try_from(i + 1).unwrap_or(u16::MAX);
        let bad = MfError::Format(no);
        if ended {
            return Err(bad);
        }
        match i {
            0 => {
                if line != MAGIC {
                    return Err(if line.starts_with(b"SBXUPD ") {
                        MfError::UnknownFormat
                    } else {
                        bad
                    });
                }
            }
            1 => m.seq = field(line, b"seq").and_then(num).ok_or(bad)?,
            2 => {
                let v = field(line, b"version").ok_or(bad)?;
                if v.len() > LABEL_MAX {
                    return Err(bad);
                }
                if let Some(d) = m.label.get_mut(..v.len()) {
                    d.copy_from_slice(v);
                }
                m.label_len = v.len() as u8;
            }
            3 => {
                m.channel = match field(line, b"channel").ok_or(bad)? {
                    b"release" => Channel::Release,
                    b"beta" => Channel::Beta,
                    _ => return Err(bad),
                }
            }
            4 => {
                let v = field(line, b"model").ok_or(bad)?;
                if !name_ok(v, MODEL_MAX) {
                    return Err(bad);
                }
                if let Some(d) = m.model.get_mut(..v.len()) {
                    d.copy_from_slice(v);
                }
                m.model_len = v.len() as u8;
            }
            5 => {
                m.min_seq = field(line, b"min-seq").and_then(num).ok_or(bad)?;
                if m.min_seq > m.seq {
                    return Err(bad);
                }
            }
            // The optional notes: only right after min-seq, so at most once.
            6 if line.starts_with(b"notes") && !line.starts_with(b"notes-") => {
                let t = line.strip_prefix(b"notes ").ok_or(bad)?;
                if !notes_ok(t) {
                    return Err(bad);
                }
            }
            _ if line == b"end" => ended = true,
            _ => {
                let rest = line.strip_prefix(b"file ").ok_or(bad)?;
                let mut it = rest.split(|&c| c == b' ');
                let (Some(p), Some(sz), Some(h), None) =
                    (it.next(), it.next(), it.next(), it.next())
                else {
                    return Err(bad);
                };
                if !path_ok(p) {
                    return Err(MfError::BadPath(no));
                }
                if p == BOOT_PATH {
                    return Err(MfError::BootOta(no));
                }
                if !allowed(p) {
                    return Err(MfError::Forbidden(no));
                }
                let size = num(sz).ok_or(bad)?;
                if size == 0 || size > MAX_FILE {
                    return Err(MfError::FileSize(no));
                }
                total += u64::from(size);
                if total > MAX_TOTAL {
                    return Err(MfError::FileSize(no));
                }
                let mut e = Entry::EMPTY;
                if !hex(h, &mut e.sha256) {
                    return Err(bad);
                }
                if let Some(d) = e.path.get_mut(..p.len()) {
                    d.copy_from_slice(p);
                }
                e.plen = p.len() as u8;
                e.size = size;
                let (t, tn) = e.temp_path();
                let clash = m.files().iter().any(|o| {
                    let (ot, on) = o.temp_path();
                    o.path() == p || (on == tn && ot == t)
                });
                if clash {
                    return Err(MfError::Duplicate(no));
                }
                let slot = m
                    .files
                    .get_mut(usize::from(m.nfiles))
                    .ok_or(MfError::FileCount)?;
                *slot = e;
                m.nfiles += 1;
            }
        }
    }
    if !ended {
        return Err(MfError::NoSignature);
    }
    if m.nfiles == 0 {
        return Err(MfError::FileCount);
    }
    Ok(())
}
