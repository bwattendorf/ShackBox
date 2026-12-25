//! `shackbox-sign`: the offline release tool for ShackBox's online update
//! (docs/UPDATE_MANIFEST.md, docs/RELEASE_KEY.md).
//!
//! - [`keygen`]: a new Ed25519 release key pair from the OS random source.
//! - [`build_manifest`]: the unsigned manifest for a release folder (file
//!   list, sizes, SHA-256), only paths the update may write.
//! - [`sign_manifest`]: appends the `sig` line.
//! - [`verify`]: the same check the firmware runs (`update::manifest::read`),
//!   then every listed file's size and SHA-256 in a folder.
//!
//! There is one manifest format and one reader: `crates/update`. This tool
//! never parses a manifest itself; it writes the text and hands it to that
//! reader. Ed25519 and SHA-512 come from `crates/update` (signing is behind
//! its `sign` feature, which the firmware never enables), SHA-256 from
//! `webptt::sha256`.
//!
//! The signing code is NOT constant time: use it only on an offline PC.
//! The secret key is never printed, logged or put in an error message.

use std::fmt;
use std::fs::{self, File, OpenOptions};
use std::io::{Read, Write};
use std::path::{Path, PathBuf};

use update::ed25519;
use update::manifest::{self, MfError, MAX_FILE, MAX_FILES, MAX_LEN};
use update::Manifest;
use webptt::sha256::Sha256;

/// First line of a secret key file.
pub const SECRET_HEADER: &str = "SHACKBOX-SIGN SECRET KEY 1";
/// First line of a public key file.
pub const PUBLIC_HEADER: &str = "SHACKBOX-SIGN PUBLIC KEY 1";

/// A tool error: what went wrong, in words. Never holds secret bytes.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Error(pub String);

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.0)
    }
}

impl std::error::Error for Error {}

fn err<T>(s: impl Into<String>) -> Result<T, Error> {
    Err(Error(s.into()))
}

fn io(what: &str, p: &Path, e: &std::io::Error) -> Error {
    Error(format!("{what} {}: {e}", p.display()))
}

/// A 32-byte Ed25519 secret (RFC 8032 seed). Its `Debug` prints nothing of
/// it, and it is overwritten when dropped (best effort: copies the
/// compiler made are not reached).
pub struct Secret([u8; 32]);

impl Secret {
    /// Wrap secret bytes (tests make throw-away keys this way).
    pub fn from_bytes(b: [u8; 32]) -> Self {
        Secret(b)
    }

    /// A new secret from the operating system's random source.
    pub fn random() -> Result<Self, Error> {
        let mut b = [0u8; 32];
        getrandom::getrandom(&mut b)
            .map_err(|e| Error(format!("no random numbers from the system: {e}")))?;
        Ok(Secret(b))
    }

    /// Its public key.
    pub fn public(&self) -> Result<[u8; 32], Error> {
        ed25519::public_key(&self.0).ok_or_else(|| Error("could not make the public key".into()))
    }

    fn sign(&self, msg: &[u8]) -> Result<[u8; 64], Error> {
        ed25519::sign(&self.0, msg).ok_or_else(|| Error("could not sign".into()))
    }
}

impl fmt::Debug for Secret {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str("Secret(***)")
    }
}

impl Drop for Secret {
    fn drop(&mut self) {
        for b in self.0.iter_mut() {
            // SAFETY: a valid, aligned &mut u8.
            unsafe { core::ptr::write_volatile(b, 0) };
        }
    }
}

/// Lowercase hex.
pub fn hex(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect()
}

/// Exactly 64 lowercase or uppercase hex digits to 32 bytes.
fn unhex32(s: &str) -> Option<[u8; 32]> {
    let s = s.as_bytes();
    if s.len() != 64 {
        return None;
    }
    let nib = |c: u8| (c as char).to_digit(16).and_then(|d| u8::try_from(d).ok());
    let mut o = [0u8; 32];
    for (d, pair) in o.iter_mut().zip(s.chunks_exact(2)) {
        let (Some(&h), Some(&l)) = (pair.first(), pair.get(1)) else {
            return None;
        };
        *d = (nib(h)? << 4) | nib(l)?;
    }
    Some(o)
}

/// The public key as the line for the firmware's trusted-key table (a C
/// initialiser of 32 bytes; up to 4 keys are given to `sbx_upd_init_in`).
pub fn firmware_line(pk: &[u8; 32]) -> String {
    let bytes: Vec<String> = pk.iter().map(|b| format!("0x{b:02x}")).collect();
    format!(
        "{{ {} }}, /* ShackBox release key {} */",
        bytes.join(", "),
        hex(pk.get(..8).unwrap_or(&[]))
    )
}

fn create_new(path: &Path, secret: bool) -> Result<File, Error> {
    let mut o = OpenOptions::new();
    o.write(true).create_new(true);
    #[cfg(unix)]
    if secret {
        use std::os::unix::fs::OpenOptionsExt;
        o.mode(0o600);
    }
    #[cfg(not(unix))]
    let _ = secret; // no Unix modes here: keep the file on the offline stick
    o.open(path).map_err(|e| {
        if e.kind() == std::io::ErrorKind::AlreadyExists {
            Error(format!(
                "{} already exists: refusing to overwrite it",
                path.display()
            ))
        } else {
            io("cannot create", path, &e)
        }
    })
}

fn write_all(f: &mut File, path: &Path, text: &[u8]) -> Result<(), Error> {
    f.write_all(text)
        .and_then(|()| f.sync_all())
        .map_err(|e| io("cannot write", path, &e))
}

/// Make a key pair: the secret file (mode 0600 on Unix) and the public
/// file. Refuses to overwrite either. Returns the public key.
///
/// Secret file: `SHACKBOX-SIGN SECRET KEY 1`, LF, the 32-byte RFC 8032
/// seed as 64 lowercase hex digits, LF. Public file: `SHACKBOX-SIGN
/// PUBLIC KEY 1`, LF, the 32-byte public key in hex, LF.
pub fn keygen(secret_path: &Path, public_path: &Path) -> Result<[u8; 32], Error> {
    if secret_path == public_path {
        return err("the secret and public files must be different files");
    }
    if public_path.exists() {
        return err(format!(
            "{} already exists: refusing to overwrite it",
            public_path.display()
        ));
    }
    let s = Secret::random()?;
    let pk = s.public()?;
    let mut f = create_new(secret_path, true)?;
    let mut text = format!("{SECRET_HEADER}\n{}\n", hex(&s.0)).into_bytes();
    let r = write_all(&mut f, secret_path, &text);
    for b in text.iter_mut() {
        // SAFETY: a valid, aligned &mut u8.
        unsafe { core::ptr::write_volatile(b, 0) };
    }
    drop(f);
    if let Err(e) = r {
        // Nobody has this new secret yet: do not leave half of it behind.
        let _ = fs::remove_file(secret_path);
        return Err(e);
    }
    let made = create_new(public_path, false).and_then(|mut p| {
        write_all(
            &mut p,
            public_path,
            format!("{PUBLIC_HEADER}\n{}\n", hex(&pk)).as_bytes(),
        )
    });
    if let Err(e) = made {
        let _ = fs::remove_file(secret_path);
        return Err(e);
    }
    Ok(pk)
}

fn read_key_file(path: &Path, header: &str, what: &str) -> Result<[u8; 32], Error> {
    let mut f =
        File::open(path).map_err(|e| io(&format!("cannot open the {what} key file"), path, &e))?;
    let mut buf = Vec::new();
    // Key files are 92 bytes; read at most a little more.
    Read::by_ref(&mut f)
        .take(256)
        .read_to_end(&mut buf)
        .map_err(|e| io(&format!("cannot read the {what} key file"), path, &e))?;
    let parsed = std::str::from_utf8(&buf).ok().and_then(|t| {
        let mut l = t.split('\n');
        match (l.next(), l.next(), l.next(), l.next()) {
            (Some(h), Some(k), Some(""), None) if h.trim_end_matches('\r') == header => {
                unhex32(k.trim_end_matches('\r'))
            }
            _ => None,
        }
    });
    for b in buf.iter_mut() {
        // SAFETY: a valid, aligned &mut u8.
        unsafe { core::ptr::write_volatile(b, 0) };
    }
    // The message never quotes the file: it may be a secret.
    parsed.ok_or_else(|| {
        Error(format!(
            "{} is not a shackbox-sign {what} key file",
            path.display()
        ))
    })
}

/// Read a secret key file. On Unix, warns (on stderr) when others may
/// read it.
pub fn read_secret(path: &Path) -> Result<Secret, Error> {
    #[cfg(unix)]
    if let Ok(m) = fs::metadata(path) {
        use std::os::unix::fs::PermissionsExt;
        if m.permissions().mode() & 0o077 != 0 {
            eprintln!(
                "warning: {} can be read by other users of this computer",
                path.display()
            );
        }
    }
    read_key_file(path, SECRET_HEADER, "secret").map(Secret)
}

/// Read a public key file.
pub fn read_public(path: &Path) -> Result<[u8; 32], Error> {
    read_key_file(path, PUBLIC_HEADER, "public")
}

/// Why `update::manifest::read` refused a manifest, in words.
pub fn mf_reason(e: MfError) -> String {
    match e {
        MfError::Size => format!("empty or longer than {MAX_LEN} bytes (signature line included)"),
        MfError::NoSignature => "no valid `end` line and `sig` line at the end".into(),
        MfError::Signature => {
            "the signature is not by a trusted key (wrong key, or the text was changed)".into()
        }
        MfError::UnknownFormat => "unknown format version (first line is not `SBXUPD 1`)".into(),
        MfError::Format(n) => format!("line {n} is not what the format says at that place"),
        MfError::BadPath(n) => {
            format!("line {n}: not a card path (8.3 names, capitals, digits, _ and -)")
        }
        MfError::Forbidden(n) => format!("line {n}: a file an update may never write"),
        MfError::BootOta(n) => {
            format!("line {n}: IC-705/BOOT.BIN is not updated online; install it from the card")
        }
        MfError::Duplicate(n) => {
            format!("line {n}: the same file twice, or two whose temporary names clash")
        }
        MfError::FileCount => format!("no files, or more than {MAX_FILES}"),
        MfError::FileSize(n) => {
            format!("line {n}: size 0, over {MAX_FILE} bytes, or too much in all")
        }
    }
}

/// The release fields of a manifest.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Release {
    pub seq: u32,
    pub version: String,
    /// `release` or `beta`.
    pub channel: String,
    /// The radio model (e.g. `IC-705`): a release for one model cannot be
    /// offered to another (M1).
    pub model: String,
    pub min_seq: u32,
    /// The optional `notes` line (docs/UPDATE_MANIFEST.md): one line of
    /// what the release changes, shown on the radio's update page.
    pub notes: Option<String>,
}

/// Size and SHA-256 of a file, streamed; refuses one over [`MAX_FILE`].
pub fn hash_file(path: &Path) -> Result<(u32, [u8; 32]), Error> {
    let mut f = File::open(path).map_err(|e| io("cannot open", path, &e))?;
    let mut h = Sha256::new();
    let mut buf = vec![0u8; 64 * 1024];
    let mut n: u64 = 0;
    loop {
        let k = f.read(&mut buf).map_err(|e| io("cannot read", path, &e))?;
        if k == 0 {
            break;
        }
        n += k as u64;
        if n > u64::from(MAX_FILE) {
            return err(format!("{}: larger than {MAX_FILE} bytes", path.display()));
        }
        h.update(buf.get(..k).unwrap_or(&[]));
    }
    let size = u32::try_from(n).map_err(|_| Error(format!("{}: too large", path.display())))?;
    Ok((size, h.finish()))
}

/// Every regular file under `dir`, as card paths (`/` between folders),
/// sorted. Symbolic links are refused.
pub fn walk(dir: &Path) -> Result<Vec<String>, Error> {
    fn go(base: &Path, rel: &str, out: &mut Vec<String>) -> Result<(), Error> {
        let here = if rel.is_empty() {
            base.to_path_buf()
        } else {
            base.join(rel)
        };
        let rd = fs::read_dir(&here).map_err(|e| io("cannot list", &here, &e))?;
        for ent in rd {
            let ent = ent.map_err(|e| io("cannot list", &here, &e))?;
            let name = ent.file_name();
            let Some(name) = name.to_str() else {
                return err(format!("{}: a file name that is not text", here.display()));
            };
            let r = if rel.is_empty() {
                name.to_string()
            } else {
                format!("{rel}/{name}")
            };
            let t = ent
                .file_type()
                .map_err(|e| io("cannot read", &ent.path(), &e))?;
            if t.is_symlink() {
                return err(format!(
                    "{r}: a symbolic link (not allowed in a release folder)"
                ));
            } else if t.is_dir() {
                go(base, &r, out)?;
            } else if t.is_file() {
                out.push(r);
            } else {
                return err(format!("{r}: not a regular file"));
            }
        }
        Ok(())
    }
    let mut out = Vec::new();
    go(dir, "", &mut out)?;
    out.sort();
    Ok(out)
}

fn on_disk(dir: &Path, card_path: &str) -> PathBuf {
    card_path
        .split('/')
        .fold(dir.to_path_buf(), |p, part| p.join(part))
}

/// The unsigned manifest (ending with the `end` line) for `files` (card
/// paths under `dir`; all files under `dir` when `None`).
///
/// Every path must be one the update may write (`update::manifest::allowed`):
/// otherwise nothing is written and every refused path is named. The text
/// is then run through the firmware's own reader (signed with a throw-away
/// random key that is dropped at once), so a manifest this returns is one
/// the radio would accept once signed.
pub fn build_manifest(
    dir: &Path,
    rel: &Release,
    files: Option<&[String]>,
) -> Result<String, Error> {
    let list = match files {
        Some(f) => {
            let mut v = f.to_vec();
            v.sort();
            v
        }
        None => walk(dir)?,
    };
    if list.is_empty() {
        return err(format!("no files in {}", dir.display()));
    }
    let refused: Vec<&String> = list
        .iter()
        .filter(|p| !manifest::allowed(p.as_bytes()))
        .collect();
    if !refused.is_empty() {
        let names: Vec<&str> = refused.iter().map(|s| s.as_str()).collect();
        return err(format!(
            "not files an update may write (never .DAT, settings, EEPROM backups, WIFI.TXT, logs or user files; \
             see docs/UPDATE_MANIFEST.md), nothing written: {}",
            names.join(", ")
        ));
    }
    let mut body = format!(
        "SBXUPD 1\nseq {}\nversion {}\nchannel {}\nmodel {}\nmin-seq {}\n",
        rel.seq, rel.version, rel.channel, rel.model, rel.min_seq
    );
    if let Some(n) = &rel.notes {
        body += &format!("notes {n}\n");
    }
    for p in &list {
        let (size, h) = hash_file(&on_disk(dir, p))?;
        body += &format!("file {p} {size} {}\n", hex(&h));
    }
    body += "end\n";
    // The firmware's reader on the exact text.
    let probe = Secret::random()?;
    let pk = probe.public()?;
    let signed = with_sig(&body, &probe.sign(body.as_bytes())?);
    manifest::read(signed.as_bytes(), &[pk])
        .map_err(|e| Error(format!("the manifest would be refused: {}", mf_reason(e))))?;
    Ok(body)
}

fn with_sig(body: &str, sig: &[u8; 64]) -> String {
    format!("{body}sig {}\n", hex(sig))
}

/// Sign an unsigned manifest: returns it with the `sig` line appended.
/// Refuses one already signed, one not ending in the `end` line, and one
/// the firmware's reader would refuse.
pub fn sign_manifest(secret: &Secret, text: &[u8]) -> Result<Vec<u8>, Error> {
    let Ok(body) = std::str::from_utf8(text) else {
        return err("the manifest is not plain text");
    };
    if body
        .split('\n')
        .any(|l| l.starts_with("sig ") || l == "sig")
    {
        return err(
            "the manifest is already signed (it has a `sig` line); sign the unsigned manifest",
        );
    }
    if !body.ends_with("\nend\n") {
        return err("the manifest does not end with the `end` line (LF line ends only)");
    }
    let pk = secret.public()?;
    let signed = with_sig(body, &secret.sign(body.as_bytes())?);
    manifest::read(signed.as_bytes(), &[pk])
        .map_err(|e| Error(format!("refused, not signed: {}", mf_reason(e))))?;
    Ok(signed.into_bytes())
}

/// One problem found by [`verify`].
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Problem {
    /// The manifest itself was refused by the firmware's reader.
    Manifest(MfError),
    /// A listed file is not in the folder (or cannot be read).
    Missing(String),
    /// A listed file has another size: (path, listed, found).
    Size(String, u32, u64),
    /// A listed file's SHA-256 differs.
    Hash(String),
}

impl fmt::Display for Problem {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Problem::Manifest(e) => write!(f, "manifest refused: {}", mf_reason(*e)),
            Problem::Missing(p) => write!(f, "{p}: missing or unreadable"),
            Problem::Size(p, want, got) => write!(f, "{p}: size {got}, the manifest says {want}"),
            Problem::Hash(p) => write!(f, "{p}: SHA-256 differs from the manifest"),
        }
    }
}

/// The firmware's check (`update::manifest::read` with `keys`), then each
/// listed file in `dir` for its size and SHA-256. Ok only if all pass.
pub fn verify(keys: &[[u8; 32]], dir: &Path, signed: &[u8]) -> Result<Manifest, Vec<Problem>> {
    let m = manifest::read(signed, keys).map_err(|e| vec![Problem::Manifest(e)])?;
    let mut bad = Vec::new();
    for e in m.files() {
        let p = String::from_utf8_lossy(e.path()).into_owned();
        let disk = on_disk(dir, &p);
        let Ok(meta) = fs::metadata(&disk) else {
            bad.push(Problem::Missing(p));
            continue;
        };
        if !meta.is_file() {
            bad.push(Problem::Missing(p));
        } else if meta.len() != u64::from(e.size) {
            bad.push(Problem::Size(p, e.size, meta.len()));
        } else {
            match hash_file(&disk) {
                Ok((n, h)) if u64::from(n) == u64::from(e.size) && h == e.sha256 => {}
                Ok((n, _)) if u64::from(n) != u64::from(e.size) => {
                    bad.push(Problem::Size(p, e.size, u64::from(n)))
                }
                Ok(_) => bad.push(Problem::Hash(p)),
                Err(_) => bad.push(Problem::Missing(p)),
            }
        }
    }
    if bad.is_empty() {
        Ok(m)
    } else {
        Err(bad)
    }
}

/// Write `data` to `path`, never over an existing file.
pub fn write_new(path: &Path, data: &[u8]) -> Result<(), Error> {
    let mut f = create_new(path, false)?;
    write_all(&mut f, path, data)
}

/// Replace `path` with `data` through a temporary file and a rename, so a
/// cut leaves the old or the new file, never half of one.
pub fn replace(path: &Path, data: &[u8]) -> Result<(), Error> {
    let mut tmp = path.as_os_str().to_owned();
    tmp.push(".signing");
    let tmp = PathBuf::from(tmp);
    let _ = fs::remove_file(&tmp);
    write_new(&tmp, data)?;
    fs::rename(&tmp, path).map_err(|e| {
        let _ = fs::remove_file(&tmp);
        io("cannot replace", path, &e)
    })
}
